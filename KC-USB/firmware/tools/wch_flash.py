#!/usr/bin/env python3
"""Flash a CH592 over WCH's ROM USB bootloader, also one entered by the firmware's jump.

    python3 tools/wch_flash.py build/kcusb.bin --uid 1706ca506c544dab
    python3 tools/wch_flash.py build/kcusb.bin --jumped      # after the test firmware's J
    python3 tools/wch_flash.py build/kcusb.bin --jumped --wait 180   # make flash: then hold B, plug in

--wait SECONDS looks for the bootloader every 0.2 s for that long and starts the
moment it appears: a bootloader entered by the stock firmware's B + USB quits
within seconds if nothing talks to it. It replaces the shell
loop; it exits when done or when the time is up (no service left running).

One-shot (identify, erase, program, verify, restart), the same steps and packets
as web/src/wch-isp.mjs. Every program packet's answer is checked (a chip
answers 0xFE while USER_CFG bit 7 is on).

Tests of the bootloader's behaviour (added 2026-11-24):
  --window N        N program and verify packets in flight at once. Left out:
                    8 behind our patched jump (settings words zero, the UID
                    read: src/kcrom.h holds each request until its reply is
                    read; 2026-11-24: 8 and 32 written and verified),
                    else 1, one request and one reply: WCH's 2.30 as it is
                    (B at power-up with no cell, or firmware older than
                    2026-11-24) loses replies then (7 of 4005 at 8, the upload
                    stopped). A thread sends ahead while this one reads the
                    replies, as wch-isp.mjs's window.
  --verify-only     no erase, no program: compare the flash with the image.
  --cut-at ADDRESS  program only below ADDRESS (hex), then stop as a pulled cable
                    would (no end of program, no verify, no restart): the image
                    is left half written, its commit in, its end word not.
  --no-restart      leave the chip in the bootloader when done.

A bootloader entered by the firmware's jump (the factory test firmware's J,
the stock firmware's USB + B) answers zeros for the settings words (and, with
the jump before 2026-11-24's patches, src/kcrom.h, for the UID too). With a
zero UID it makes its key from it, and the board can't be named, so --jumped
must be given and --uid can't be checked; with the UID read, neither is needed.
Settings are
never written here (wch_config.py does that; a jumped bootloader refuses them
after erasing the start of the code flash: never send it WRITE_CONFIG).
Written 2026-11-20 for the first boards' bring-up.
"""

import struct
import sys
import threading
import time

import wch_config as w

SECTOR, CHUNK, FLASH = 1024, 56, 448 * 1024
ERASE, PROGRAM, VERIFY, KEY = 0xA4, 0xA5, 0xA6, 0xA3
PROGRAM_MS, VERIFY_MS = 2000, 1000


def transfer(isp, cmd, payload, timeout_ms):
    isp.send(cmd, payload, timeout_ms)
    return isp.receive(cmd, timeout_ms)


class FlashError(Exception):
    pass


def chunks(isp, cmd, data, packet, window, timeout_ms, end=None):
    """Every CHUNK of data below `end` (default: all), in order from 0, up to
    `window` in flight; each answer checked in turn. Returns the address of
    the first one answered with an error, or None."""
    end = len(data) if end is None else end
    starts = range(0, end, CHUNK)
    if window <= 1:
        for at in starts:
            _, p = transfer(isp, cmd, packet(at, data[at:at + CHUNK]), timeout_ms)
            if p[0]:
                return at
        return None

    room = threading.Semaphore(window)
    stop = threading.Event()
    failed = []

    def sender():
        try:
            for at in starts:
                room.acquire()
                if stop.is_set():
                    return
                isp.send(cmd, packet(at, data[at:at + CHUNK]), timeout_ms * window)
        except IOError as e:
            failed.append(e)

    t = threading.Thread(target=sender, daemon=True)
    t.start()
    try:
        for at in starts:
            try:
                _, p = isp.receive(cmd, timeout_ms * window)
            except IOError as e:
                raise IOError(f'{e}: no answer for 0x{at:05X} with {window} in flight'
                              + (f' (and sending stopped: {failed[0]})' if failed else '')) from None
            room.release()
            if p[0]:
                return at
        return None
    finally:
        stop.set()
        room.release()
        t.join(timeout=timeout_ms * window / 1000 + 1)


def program(isp, image, uid, chip_id, window=1, cut_at=None, verify_only=False):
    """Erase, program, verify. uid: the 8 bytes the bootloader gave (zeros when jumped).
    Returns (bytes, sectors, seconds). Raises FlashError with the step.
    cut_at: program only below that address, then stop (a test: see the top).
    verify_only: no erase, no program."""
    data = image + bytes((-len(image)) % SECTOR)
    if len(data) > FLASH:
        raise FlashError(f'{len(data)} bytes: more than the code flash')
    s = sum(uid) & 0xFF
    key = bytes([s] * 7 + [(s + chip_id) & 0xFF])

    def send_key():
        _, p = isp.transfer(KEY, bytes(0x1E))
        if p[0] != sum(key) & 0xFF:
            raise FlashError(f'key checksum 0x{p[0]:02X}, ours 0x{sum(key) & 0xFF:02X}')

    def packet(at, part):
        return struct.pack('<I', at) + b'\x00' + bytes(b ^ key[i % 8] for i, b in enumerate(part))

    sectors = min(max(len(data) // SECTOR + 1, 8), FLASH // SECTOR)
    t0 = time.time()
    if not verify_only:
        send_key()
        _, p = transfer(isp, ERASE, struct.pack('<I', sectors), 8000)
        if p[0]:
            raise FlashError(f'erase refused ({p.hex()})')
        time.sleep(0.3)
        bad = chunks(isp, PROGRAM, data, packet, window, PROGRAM_MS, cut_at)
        if bad is not None:
            raise FlashError(f'program refused at 0x{bad:05X}')
        if cut_at is not None:
            return min(cut_at, len(data)), sectors, time.time() - t0
        _, p = transfer(isp, PROGRAM, packet(len(data), b''), PROGRAM_MS)
        if p[0]:
            raise FlashError(f'end of program refused ({p.hex()})')
        time.sleep(0.3)
    send_key()
    bad = chunks(isp, VERIFY, data, packet, window, VERIFY_MS)
    if bad is not None:
        raise FlashError(f'verify failed near 0x{bad:05X}')
    return len(image), sectors, time.time() - t0


def find_bootloader(seconds):
    """The bootloader, looked for every 0.2 s for up to `seconds`; exits when it never shows."""
    end = time.time() + seconds
    print(f'waiting up to {seconds:.0f} s for the bootloader: hold B and plug in USB', flush=True)
    while True:
        try:
            return w.Isp(quiet=True)
        except w.NoBootloader:
            if time.time() >= end:
                sys.exit(f'no WCH bootloader within {seconds:.0f} s: nothing written')
            time.sleep(0.2)


def main(argv):
    def value(flag):
        return argv[argv.index(flag) + 1] if flag in argv else None

    valued = [value(f) for f in ('--uid', '--wait', '--window', '--cut-at') if f in argv]
    args = [a for a in argv if not a.startswith('--') and a not in valued]
    jumped_ok = '--jumped' in argv
    uid_want = value('--uid').lower() if '--uid' in argv else None
    window = int(value('--window')) if '--window' in argv else None  # None: picked after READ_CONFIG
    cut_at = int(value('--cut-at'), 16) if '--cut-at' in argv else None
    verify_only = '--verify-only' in argv
    if len(args) != 1 or (window is not None and window < 1) or (cut_at is not None and verify_only):
        sys.exit(__doc__)
    image = open(args[0], 'rb').read()
    data = image + bytes((-len(image)) % SECTOR)
    if len(data) > FLASH:
        sys.exit(f'{len(data)} bytes: more than the code flash')

    isp = find_bootloader(float(value('--wait'))) if '--wait' in argv else w.Isp()
    try:
        session(isp, argv, image, jumped_ok, uid_want, window, cut_at, verify_only)
    except IOError as e:  # identify or the settings: a bootloader on the bus that doesn't answer
        sys.exit(f'stopped: {e} (unplug, hold B, plug in again)')
    finally:
        isp.close()


def session(isp, argv, image, jumped_ok, uid_want, window, cut_at, verify_only):
    """Identify, check, then program (or verify, or cut); exits with a message on a refusal."""
    chip_id, dev_type = isp.identify()
    if (chip_id, dev_type) != (w.CH592_ID, w.CH59X_TYPE):
        sys.exit(f'chip 0x{chip_id:02X} type 0x{dev_type:02X}: not a CH592, nothing written')
    raw = isp.read_config(w.CFG_MASK_ALL)
    uid = raw[16:24]
    # Entered by a jump, the bootloader can't read its settings words (zeros; src/kcrom.h).
    # Our patched jump (2026-11-24) reads the UID; the jump before that patch gave zeros there too.
    jumped = not any(raw[:12])
    named = any(uid)
    print(f'CH592, UID {uid.hex()}, config {raw[:12].hex()}'
          + (('  (entered by a jump)' if named else '  (entered by an old jump: no UID)') if jumped else ''))
    if not named and not jumped_ok:
        sys.exit('a jumped bootloader (zero UID): add --jumped if this is the board you mean')
    if uid_want and named and uid.hex() != uid_want:
        sys.exit(f'UID {uid.hex()} is not {uid_want}: nothing written')
    if window is None:
        window = 8 if (jumped and named) else 1  # many in flight only behind our patched jump
    if not jumped and (struct.unpack_from('<I', raw, 8)[0] >> 7) & 1:
        print('warning: USER_CFG bit 7 is on: the writes will be refused (wch_config.py set romread=0)')

    try:
        n, sectors, secs = program(isp, image, uid, chip_id, window, cut_at, verify_only)
    except (FlashError, IOError) as e:
        sys.exit(f'stopped: {e}')
    flight = f', {window} packets in flight' if window > 1 else ''
    if verify_only:
        print(f'{n} bytes: the flash holds the image (verified in {secs:.1f} s{flight})')
    elif cut_at is not None:
        print(f'cut at 0x{cut_at:05X}: {n} bytes sent in {secs:.1f} s, then stopped as a pulled cable would; '
              'the chip is still in WCH\'s bootloader until it gives up or the cell and cable come out')
        return
    else:
        print(f'{n} bytes ({sectors} sectors erased): written and verified in {secs:.1f} s{flight}')
    if '--no-restart' in argv:
        print('left in the bootloader (--no-restart)')
        return
    isp.restart()
    print('restarted into it')


if __name__ == '__main__':
    main(sys.argv[1:])
