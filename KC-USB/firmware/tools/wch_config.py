#!/usr/bin/env python3
"""Read and change a CH592's user configuration over WCH's ROM USB bootloader.

It writes chosen bits only, and reads them back.

    python3 tools/wch_config.py            # read and decode (same as `info`)
    python3 tools/wch_config.py set reset=0             # show what would change
    python3 tools/wch_config.py set reset=0 --write     # write it, read it back
    python3 tools/wch_config.py set reset=0 debug=0 --write --restart
    python3 tools/wch_config.py words            # show what `words` would change
    python3 tools/wch_config.py words --write    # RESERVED + WPROTECT -> 0xFFFFFFFF
    python3 tools/wch_config.py stay [LIMIT [WAIT]]   # how long the bootloader stays, untouched
    python3 tools/wch_config.py refuse-check     # our patched jump refuses WRITE_CONFIG, touching nothing

`stay`: waits up to WAIT seconds (600)
for the bootloader to show up (hold B, plug in), then watches the USB device list,
never opening the device or sending it anything, and prints how long it stayed
(up to LIMIT seconds, 120 by default). One-shot: it exits either way.

`refuse-check` (added 2026-11-24, patch 6 in src/kcrom.h): only
behind our patched jump (settings words zero and a UID: such a session stays while
USB is in). Sends WRITE_CONFIG with a board's settings (FFFFFFFF FFFFFFFF 4FFF0F45),
expects 0xFE, then reads the settings again. Still zero: refused before anything
changed. Read back as sent: a jump older than patch 6, which has just ERASED the
start of the code flash: rewrite the image in the same session, before unplugging.
Then `wch_flash.py IMAGE --verify-only` says whether the flash is intact.

`words` (added 2026-11-20): sets the first two config words, RESERVED and
WPROTECT, to 0xFFFFFFFF, the value most chips come with; USER_CFG is kept as read.
One of our first chips came with 0xF3F9BDA9 in both: its code flash refused every
write (program answers 0xFE, verify mismatch) and WPROTECT bit 1 = 0 names PB11
(USB D+), not PB22 (B), as the download pin.

The chip must be in its bootloader: no cell, hold B (PB22), plug in USB.
A written value takes effect at the chip's next reset (`--restart`, a flash
with wch_flash.py, or a power cycle).

Bits it may change (USER_CFG, datasheet V1.9 2.3.1, Table 2-3):
    reset=0|1   CFG_RESET_EN, bit 3. KC-USB needs 0: PB23 is matrix line L2.
    debug=0|1   CFG_DEBUG_EN, bit 4. 1 takes PB14/PB15 (TIO/TCK) for the
                2-wire debug interface (the piezo on the KC-USB).
    romread=0|1 CFG_ROM_READ, bit 7 (added 2026-11-20). Our first chips came with
                1 (0x4FFF0FC5, 0x4FFF0FD5) and bootloader 2.30 then refused every
                code-flash write (program answers 0xFE; not bit 4: one
                board had bit 4 at 0). With 0 (0x4FFF0F45, the KC-USB's
                setting) it flashes.
Never touched by `set`: CFG_BOOT_EN (bit 6; 0 would remove the bootloader, and with
debug off nothing could reprogram the chip again),
the reserved bits, VALID_SIG, and the WPROTECT word (download pin PB22).

WCH's ISP protocol:
USB 4348:55e0 or 1a86:55e0, bulk OUT 0x02 / IN 0x82, 64-byte packets.
Request: cmd, length (u16 LE), payload. Reply: cmd, status, length (u16 LE), payload.
"""

import ctypes
import ctypes.util
import struct
import sys

IDS = [(0x4348, 0x55E0), (0x1A86, 0x55E0)]
EP_OUT, EP_IN = 0x02, 0x82
TIMEOUT_MS = 1000

IDENTIFY, ISP_END, READ_CONFIG, WRITE_CONFIG = 0xA1, 0xA2, 0xA7, 0xA8
CFG_MASK_RDPR_USER_DATA_WPR = 0x07  # the three config words: RESERVED, WPROTECT, USER_CFG
CFG_MASK_ALL = 0x1F                 # + bootloader version + chip UID

CH59X_TYPE, CH592_ID = 0x22, 0x92

BITS = {'reset': 3, 'debug': 4, 'romread': 7}
USER_FIXED_MASK = ~((1 << 3) | (1 << 4) | (1 << 7)) & 0xFFFFFFFF  # every bit this tool never changes


def load_libusb():
    for name in ('/opt/homebrew/lib/libusb-1.0.0.dylib', '/usr/local/lib/libusb-1.0.0.dylib',
                 ctypes.util.find_library('usb-1.0')):
        if name:
            try:
                return ctypes.CDLL(name)
            except OSError:
                pass
    sys.exit('libusb-1.0 not found (brew install libusb)')


class NoBootloader(Exception):
    pass


class Isp:
    def __init__(self, quiet=False):
        self.lib = lib = load_libusb()
        lib.libusb_open_device_with_vid_pid.restype = ctypes.c_void_p
        lib.libusb_open_device_with_vid_pid.argtypes = [ctypes.c_void_p, ctypes.c_uint16, ctypes.c_uint16]
        for f in ('libusb_claim_interface', 'libusb_release_interface', 'libusb_set_configuration'):
            getattr(lib, f).argtypes = [ctypes.c_void_p, ctypes.c_int]
        lib.libusb_bulk_transfer.argtypes = [ctypes.c_void_p, ctypes.c_ubyte, ctypes.c_void_p,
                                             ctypes.c_int, ctypes.POINTER(ctypes.c_int), ctypes.c_uint]
        lib.libusb_close.argtypes = [ctypes.c_void_p]
        lib.libusb_exit.argtypes = [ctypes.c_void_p]
        self.ctx = ctypes.c_void_p()
        if lib.libusb_init(ctypes.byref(self.ctx)):
            sys.exit('libusb_init failed')
        self.h = None
        for vid, pid in IDS:
            self.h = lib.libusb_open_device_with_vid_pid(self.ctx, vid, pid)
            if self.h:
                break
        if not self.h:
            lib.libusb_exit(self.ctx)
            if quiet:
                raise NoBootloader()
            sys.exit('No WCH bootloader on USB (4348:55e0 / 1a86:55e0). '
                     'Cell out, hold B (PB22), plug in USB, then run this again.')
        lib.libusb_set_configuration(self.h, 1)  # may fail when already configured: harmless
        if lib.libusb_claim_interface(self.h, 0):
            self.close()
            if quiet:
                raise NoBootloader()
            sys.exit('could not claim the bootloader\'s USB interface (is another flasher running?)')
        # A reply an earlier session left unread: our patched jump (src/kcrom.h, 2026-11-24)
        # holds every request back until the waiting reply is read, so read it off first.
        n = ctypes.c_int()
        rbuf = ctypes.create_string_buffer(64)
        lib.libusb_bulk_transfer(self.h, EP_IN, rbuf, 64, ctypes.byref(n), 30)

    def close(self):
        if getattr(self, 'gone', False):
            return  # the chip left the bus: releasing it can hang (macOS); the process exit frees it
        if self.h:
            self.lib.libusb_release_interface(self.h, 0)
            self.lib.libusb_close(self.h)
            self.h = None
        self.lib.libusb_exit(self.ctx)

    def transfer(self, cmd, payload=b''):
        self.send(cmd, payload, TIMEOUT_MS)
        return self.receive(cmd, TIMEOUT_MS)

    # The two halves of transfer(), for wch_flash.py's packets in flight (a
    # thread sending ahead while another reads the replies; libusb's
    # synchronous calls may run in two threads, one endpoint each).
    def send(self, cmd, payload, timeout_ms):
        req = bytes([cmd]) + struct.pack('<H', len(payload)) + payload
        n = ctypes.c_int()
        buf = ctypes.create_string_buffer(req, len(req))
        if self.lib.libusb_bulk_transfer(self.h, EP_OUT, buf, len(req), ctypes.byref(n), timeout_ms) or n.value != len(req):
            raise IOError(f'USB write failed (cmd {cmd:02x})')

    def receive(self, cmd, timeout_ms):
        n = ctypes.c_int()
        rbuf = ctypes.create_string_buffer(64)
        if self.lib.libusb_bulk_transfer(self.h, EP_IN, rbuf, 64, ctypes.byref(n), timeout_ms):
            raise IOError(f'USB read failed (cmd {cmd:02x})')
        resp = rbuf.raw[:n.value]
        if len(resp) < 4 or resp[0] != cmd:
            raise IOError(f'bad reply to {cmd:02x}: {resp.hex()}')
        length = struct.unpack_from('<H', resp, 2)[0]
        if len(resp) - 4 != length:
            raise IOError(f'reply length mismatch to {cmd:02x}: {resp.hex()}')
        return resp[1], resp[4:]

    def identify(self):
        _, p = self.transfer(IDENTIFY, bytes([0, 0]) + b'MCU ISP & WCH.CN')
        return p[0], p[1]

    def read_config(self, mask):
        _, p = self.transfer(READ_CONFIG, bytes([mask, 0]))
        return p[2:]  # p[0:2] echo the mask

    def write_config(self, data):
        _, p = self.transfer(WRITE_CONFIG, bytes([CFG_MASK_RDPR_USER_DATA_WPR, 0]) + data)
        # The handler's answer is the payload's first byte (0 = done, 0xFE = refused); the reply's own
        # status byte is always 0 (until 2026-11-24 this returned that one: the read-back decided anyway).
        return (p[0] if p else -1), p

    def restart(self):
        # The bootloader answers, then the chip resets and leaves the bus. Sent
        # without reading the answer it was ignored (a jumped bootloader stayed,
        # 2026-11-20); what hung the tool on macOS was releasing the interface of
        # the device that had gone, so close() leaves it alone after this.
        try:
            self.transfer(ISP_END, bytes([1]))
        except IOError:
            pass
        self.gone = True


def decode(user, wprot):
    def b(n):
        return (user >> n) & 1
    rows = [
        ('CFG_RESET_EN (bit 3)', b(3), 'on: PB23 is RST#' if b(3) else 'off: PB23 is GPIO'),
        ('CFG_DEBUG_EN (bit 4)', b(4), 'on: PB14/PB15 are TIO/TCK' if b(4) else 'off: PB14/PB15 are GPIO'),
        ('CFG_BOOT_EN  (bit 6)', b(6), 'on' if b(6) else 'OFF: no ROM bootloader'),
        ('CFG_ROM_READ (bit 7)', b(7), 'readable' if b(7) else 'read-protected'),
        ('reserved 2:0', user & 7, 'ok' if user & 7 == 0b101 else 'UNEXPECTED (datasheet 101b)'),
        ('reserved 27:8', f'{(user >> 8) & 0xFFFFF:05X}', 'ok' if (user >> 8) & 0xFFFFF == 0xFFF0F else 'UNEXPECTED (datasheet FFF0Fh)'),
        ('VALID_SIG 31:28', (user >> 28) & 0xF, 'ok' if (user >> 28) == 4 else 'UNEXPECTED (0100b)'),
        ('download pin (WPROTECT bit 1)', (wprot >> 1) & 1, 'PB22' if (wprot >> 1) & 1 else 'PB11'),
    ]
    for name, val, note in rows:
        print(f'  {name:31s} {val!s:6s} {note}')


def show(isp):
    chip_id, dev_type = isp.identify()
    print(f'chip id 0x{chip_id:02X}, device type 0x{dev_type:02X}'
          + ('  (CH592)' if (chip_id, dev_type) == (CH592_ID, CH59X_TYPE) else ''))
    raw = isp.read_config(CFG_MASK_ALL)
    print(f'config read: {raw.hex()}')
    if len(raw) >= 18:
        print(f'bootloader version {raw[13]}.{raw[14]}, UID {raw[16:].hex()}')
    resv, wprot, user = struct.unpack_from('<III', raw, 0)
    print(f'USER_CFG 0x{user:08X}, WPROTECT 0x{wprot:08X}, RESERVED 0x{resv:08X}'
          + ('' if resv == wprot == 0xFFFFFFFF else '   (usual: both 0xFFFFFFFF; `words` sets them)'))
    decode(user, wprot)
    return chip_id, dev_type


def refuse_check(isp):
    """WRITE_CONFIG to our patched jump: refused (0xFE), the settings still zero."""
    raw = isp.read_config(CFG_MASK_ALL)
    words, uid = raw[:12], raw[16:24]
    if len(raw) < 24 or any(words) or not any(uid):
        sys.exit('not our patched jump (settings words not zero, or no UID): WRITE_CONFIG not sent')
    status, _ = isp.write_config(struct.pack('<III', 0xFFFFFFFF, 0xFFFFFFFF, 0x4FFF0F45))
    after = isp.read_config(CFG_MASK_RDPR_USER_DATA_WPR)
    print(f'WRITE_CONFIG answered 0x{status:02X}; the settings read back {after.hex()}')
    if any(after):
        print('THE SENT WORDS CAME BACK: a jump without patch 6, which erased the start of the code flash.\n'
              'Rewrite the image now, before unplugging: python3 tools/wch_flash.py build/kcusb.bin')
        return 1
    if status != 0xFE:
        print('settings still zero, but the answer is not the refusal (0xFE): check by hand')
        return 1
    print('refused, settings unchanged: patch 6 (check the flash: wch_flash.py IMAGE --verify-only)')
    return 0


def bootloader_present(lib):
    """Whether a WCH bootloader is in the USB device list (nothing opened). A fresh
    libusb context each time, as find_bootloader()'s loop in wch_flash.py, which has
    always seen the bootloader appear (one long-lived context may not list it)."""
    ctx = ctypes.c_void_p()
    if lib.libusb_init(ctypes.byref(ctx)):
        sys.exit('libusb_init failed')
    devs = ctypes.POINTER(ctypes.c_void_p)()
    n = lib.libusb_get_device_list(ctx, ctypes.byref(devs))
    found = False
    for i in range(max(n, 0)):
        desc = (ctypes.c_uint8 * 18)()
        if lib.libusb_get_device_descriptor(devs[i], desc) == 0:
            if struct.unpack_from('<HH', bytes(desc), 8) in IDS:
                found = True
    if n > 0:
        lib.libusb_free_device_list(devs, 1)
    lib.libusb_exit(ctx)
    return found


def stay(limit, wait=600.0):
    """Times how long the bootloader stays on USB with nothing talking to it."""
    import time
    lib = load_libusb()
    lib.libusb_get_device_list.argtypes = [ctypes.c_void_p, ctypes.POINTER(ctypes.POINTER(ctypes.c_void_p))]
    lib.libusb_get_device_list.restype = ctypes.c_ssize_t
    lib.libusb_get_device_descriptor.argtypes = [ctypes.c_void_p, ctypes.c_void_p]
    lib.libusb_free_device_list.argtypes = [ctypes.POINTER(ctypes.c_void_p), ctypes.c_int]
    lib.libusb_exit.argtypes = [ctypes.c_void_p]
    print(f'waiting up to {wait:.0f} s for the bootloader: hold B and plug in USB (then touch nothing)', flush=True)
    end = time.time() + wait
    while not bootloader_present(lib):
        if time.time() > end:
            sys.exit(f'no bootloader within {wait:.0f} s')
        time.sleep(0.1)
    t0 = time.time()
    print('bootloader on USB; watching it (nothing is sent to it)', flush=True)
    while bootloader_present(lib):
        if time.time() - t0 > limit:
            print(f'still there after {limit:.0f} s')
            return
        time.sleep(0.1)
    print(f'gone after {time.time() - t0:.1f} s')


def main(argv):
    args = [a for a in argv if not a.startswith('--')]
    flags = {a for a in argv if a.startswith('--')}
    unknown = flags - {'--write', '--restart'}
    if unknown:
        sys.exit(f'unknown option(s): {" ".join(sorted(unknown))}')
    cmd = args[0] if args else 'info'
    if cmd == 'stay':
        return stay(float(args[1]) if len(args) > 1 else 120.0, float(args[2]) if len(args) > 2 else 600.0)
    if cmd == 'refuse-check':
        isp = Isp()
        try:
            show(isp)
            return refuse_check(isp)
        finally:
            isp.close()
    want = {}
    if cmd == 'set':
        for a in args[1:]:
            k, _, v = a.partition('=')
            if k not in BITS or v not in ('0', '1'):
                sys.exit(f'bad setting {a!r}: only reset=0|1, debug=0|1, romread=0|1')
            want[k] = int(v)
        if not want:
            sys.exit('set what? reset=0|1, debug=0|1, romread=0|1')
    elif cmd == 'words':
        if len(args) > 1:
            sys.exit('words takes no settings')
    elif cmd != 'info' or len(args) > 1:
        sys.exit(__doc__)

    isp = Isp()
    try:
        chip_id, dev_type = show(isp)
        if cmd == 'info':
            if '--restart' in flags:
                isp.restart()
                print('restarted')
            return
        if dev_type != CH59X_TYPE:
            sys.exit(f'device type 0x{dev_type:02X} is not a CH59x: not writing')

        old = isp.read_config(CFG_MASK_RDPR_USER_DATA_WPR)
        if len(old) != 12:
            sys.exit(f'expected 12 config bytes, got {len(old)}: not writing')
        user = struct.unpack_from('<I', old, 8)[0]
        if not (user >> 6) & 1 or (user >> 28) != 4:
            sys.exit('USER_CFG looks wrong already (bootloader off or bad signature): not touching it')
        if cmd == 'words':
            new = b'\xff' * 8 + old[8:]
            print(f'\nRESERVED + WPROTECT -> 0xFFFFFFFF, USER_CFG kept 0x{user:08X}   (bytes {old.hex()} -> {new.hex()})')
            if new == old:
                print('already set: nothing to write')
                return
            if '--write' not in flags:
                print('dry run: add --write to write it')
                return
            status, _ = isp.write_config(new)
            back = isp.read_config(CFG_MASK_RDPR_USER_DATA_WPR)
            print(f'written (status 0x{status:02X}); read back {back.hex()}')
            if back != new:
                sys.exit('READ-BACK DIFFERS: check with `info` before doing anything else')
            print('read back matches; takes effect at the next reset (unplug, replug)')
            decode(user, 0xFFFFFFFF)
            if '--restart' in flags:
                isp.restart()
                print('restarted')
            return
        new_user = user
        for k, v in want.items():
            new_user = (new_user & ~(1 << BITS[k])) | (v << BITS[k])
        assert new_user & USER_FIXED_MASK == user & USER_FIXED_MASK
        assert (new_user >> 6) & 1 == 1
        new = old[:8] + struct.pack('<I', new_user)
        print(f'\nUSER_CFG 0x{user:08X} -> 0x{new_user:08X}   (bytes {old.hex()} -> {new.hex()})')
        if new == old:
            print('already set: nothing to write')
        elif '--write' not in flags:
            print('dry run: add --write to write it')
            return
        else:
            status, _ = isp.write_config(new)
            back = isp.read_config(CFG_MASK_RDPR_USER_DATA_WPR)
            print(f'written (status 0x{status:02X}); read back {back.hex()}')
            if back != new:
                sys.exit('READ-BACK DIFFERS: check with `info` before doing anything else')
            print('read back matches')
            decode(new_user, struct.unpack_from('<I', back, 4)[0])
        if '--restart' in flags:
            isp.restart()
            print('restarted: the new configuration is in force')
        else:
            print('takes effect at the next reset (a flash with wch_flash.py resets it)')
    finally:
        isp.close()


if __name__ == '__main__':
    main(sys.argv[1:])
