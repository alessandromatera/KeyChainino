#!/usr/bin/env python3
"""link_board_test.py — the stock firmware's USB link (src/usblink.h) tested on a real board, plugged into this
computer, one-shot (2026-11-25). Every command and its errors, line ends, a 64-byte reply, the speed, write-once
flash, the save log, the clock from this computer, the restart after a session that wrote, opening and closing.

The board's saves are backed up first (firmware/build/link-board-test/), changed by the test, then put back and
compared byte for byte: the board ends as it began (its clock is set from this computer). If the run stops half
way, put them back with: python3 tools/kc_link.py --restore <the backup it names>.

    python3 tools/link_board_test.py [--port PATH]   (from firmware/; the page, KC Studio (https://studio.keychainino.com/), must not
                                                      hold the port; with two boards plugged in, --port picks one)

Not here, for a person at the board: the connected picture and its flicker, B ending a session, "busy" in a
game, an unplug, sleep on USB (B held), and the page in Chrome or Edge (KC Studio (https://studio.keychainino.com/)).
"""
import calendar
import os
import struct
import sys
import time
import zlib

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from kc_link import ERASED, PORT_BACK_S, SAVES_BYTES, Link, find_port, wait_port, write_backup  # noqa: E402

R = 128  # bytes a record (src/save.cpp)
results = []


def check(name, ok, detail=""):
    results.append((name, ok))
    print(("PASS " if ok else "FAIL ") + name + ("  (%s)" % detail if detail else ""))


def ms(t0):
    return (time.time() - t0) * 1000


def changed(a, b):
    return [i for i in range(SAVES_BYTES // R) if a[i * R:(i + 1) * R] != b[i * R:(i + 1) * R]]


def erased_rec(b, i):
    return all(w == ERASED for w in struct.unpack_from("<32I", b, i * R))


def settings(b):
    """The newest valid settings record: (seq, watchdog resets)."""
    best = None
    for i in range(32):
        r = b[i * R:(i + 1) * R]
        if struct.unpack_from("<HB", r) == (0x4B43, 2) and struct.unpack_from("<I", r, 124)[0] == zlib.crc32(r[:124]):
            seq = struct.unpack_from("<I", r, 4)[0]
            if best is None or seq > best[0]:
                best = (seq, r[108])
    return best


def wall_now():
    """This computer's local time as the board's clock counts it (src/wall.h: seconds since 2000-01-01, no zone)."""
    return calendar.timegm(time.localtime()[:6]) - calendar.timegm((2000, 1, 1, 0, 0, 0))


def raw(L, data, wait=0.4):
    L.send(data)
    return L.lines(wait, until_reply=False)


PORT = sys.argv[2] if sys.argv[1:2] == ["--port"] else find_port()


def main():
    if not PORT:
        raise SystemExit("no board port: plug it in, and Disconnect the page if it is connected")
    L = Link(PORT)
    info = L.info()
    before = L.saves()
    d = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "build", "link-board-test")
    os.makedirs(d, exist_ok=True)
    backup = os.path.abspath(os.path.join(d, "before-%s-%s.kcsaves" % (info["uid"], time.strftime("%Y%m%d-%H%M%S"))))
    write_backup(backup, info, before)
    print("board %s, image %s; its saves backed up to %s\n" % (info["uid"], info["image"], backup))
    st0 = settings(before)

    # the plain reads
    t0 = time.time(); r = L.command("GAMES"); g = [l for l in r if l.startswith("g ")]
    check("GAMES: a line a card", r[-1] == "ok n=%d" % len(g) and len(g) > 20, "%d cards, %.0f ms" % (len(g), ms(t0)))
    item = {i: L.ask("ITEM %d" % i) for i in range(16)}
    check("ITEM 0..15 read", all(v.startswith("ok") for v in item.values()))
    t0 = time.time(); r = L.ask("TIME"); check("TIME read", r.startswith("ok t="), "%s, %.0f ms" % (r, ms(t0)))

    # errors; the save area's end is the board's own (INFO saves=: 16 KB, 28 KB with the KC API)
    end = int(info.get("saves", SAVES_BYTES))
    for cmd, want in [("info", "err command"), ("INFO 1", "err command"), ("NOPE", "err command"), ("X" * 300, "err length"),
                      ("ITEM 16", "err argument"), ("ITEM 8 0A41", "err argument"), ("ITEM 8 " + "41" * 33, "err argument"),
                      ("ITEM 2 " + "00" * 71, "err argument"), ("ITEM 9 0102030405060708", "err argument"),
                      ("ITEM 8 4G", "err argument"), ("TIME 3155760000", "err argument"), ("TIME 12x", "err argument"),
                      ("WRITE 2 00000000", "err argument"), ("WRITE %X 0000000000" % (end - 4), "err argument"),
                      ("WRITE %X 00000000" % end, "err argument"), ("WRITE 0", "err argument")]:
        r = L.ask(cmd)
        check("%-26r -> %s" % (cmd[:24], want), r == want, r if r != want else "")
    written = next(o for o in range(0, SAVES_BYTES, 4) if struct.unpack_from("<I", before, o)[0] != ERASED)
    r = L.ask("WRITE %X 00000000" % written)
    check("WRITE onto written flash: refused", r == "err not_erased", "0x%x: %s" % (written, r))

    # line ends, junk
    r = raw(L, b"INFO\r"); check("CR alone ends a line", len(r) == 1 and r[0].startswith("ok fw"))
    r = raw(L, b"INFO\r\n"); check("CR LF is one line", len(r) == 1 and r[0].startswith("ok fw"))
    r = raw(L, b"\n\n\nINFO\n"); check("empty lines are skipped", len(r) == 1 and r[0].startswith("ok fw"))
    r = raw(L, b"y" * 400 + b"\nINFO\n")
    check("400 bytes with no line end: err length, then on", r[:1] == ["err length"] and len(r) == 2 and r[1].startswith("ok fw"))

    # a reply of exactly 64 bytes: the Mac hands it on only after a zero-length packet
    text = b"ABCDEFGHIJKLMNOPQRSTUVWXYZ1234"  # "ok " + 60 hex + LF = 64 bytes
    L.ask("ITEM 8 " + text.hex().upper())
    t0 = time.time(); r = L.ask("ITEM 8", 2.0)
    check("a 64-byte reply arrives at once", r == "ok " + text.hex().upper() and ms(t0) < 200, "%.0f ms" % ms(t0))

    # the save log (src/save.cpp): each badge write one record, a page's second record without an erase
    s1 = L.saves()
    t0 = time.time(); L.ask("ITEM 8 " + b"KC ONE".hex()); t1 = ms(t0); s2 = L.saves()
    t0 = time.time(); L.ask("ITEM 8 " + b"KC TWO".hex()); t2 = ms(t0); s3 = L.saves()
    c12, c23 = changed(s1, s2), changed(s2, s3)
    # one record; or, at a page's first record, two: the page is erased first, so its second record reads erased
    one = lambda c, s: len(c) == 1 or (len(c) == 2 and c[0] % 2 == 0 and c[1] == c[0] + 1 and erased_rec(s, c[1]))
    check("a badge write is one record (at a page's start, its page erased first)", one(c12, s2) and one(c23, s3),
          "records %s, then %s; %.0f and %.0f ms" % (c12, c23, t1, t2))
    odd = [i for i in c12 + c23 if i % 2]
    if odd:
        i = odd[0]
        before_i = s1 if i in c12 else s2
        check("a page's second record goes in without erasing its first", s3[(i - 1) * R:i * R] == before_i[(i - 1) * R:i * R]
              and not erased_rec(s3, i - 1), "record %d written, record %d untouched" % (i, i - 1))
    check("the badge reads back", L.ask("ITEM 8") == "ok " + b"KC TWO".hex().upper())

    # a DRAW picture, every level
    pic = bytes(((2 * k) % 8) | (((2 * k + 1) % 8) << 4) for k in range(72))
    t0 = time.time(); r = L.ask("ITEM 5 " + pic.hex().upper())
    check("a DRAW picture, written and read back", r == "ok" and L.ask("ITEM 5") == "ok " + pic.hex().upper(), "%.0f ms" % ms(t0))

    # write-once flash, in an item's log that was never used
    free = [i for i in range(15, 10, -1) if all(erased_rec(s3, 64 + i * 4 + k) for k in range(4))]
    if free:
        w = (64 + free[0] * 4) * R
        check("WRITE onto an erased word", L.ask("WRITE %X 12345678" % w) == "ok")
        check("the same word again: refused", L.ask("WRITE %X 12345678" % w) == "err not_erased")
        r = L.ask("WRITE %X %08X" % (w + 4, struct.unpack(">I", struct.pack("<I", ERASED))[0]))
        s4 = L.saves()
        check("writing the erased word leaves it erased", r == "ok" and struct.unpack_from("<I", s4, w + 4)[0] == ERASED
              and s4[w:w + 4] == bytes.fromhex("12345678"))
        check("... and it can still be written once", L.ask("WRITE %X CAFEF00D" % (w + 4)) == "ok")
        r = L.ask("WRITE %X %s" % (w + 8, "FF" * 56))
        check("FF is data: written, it reads FF", r == "ok" and L.saves()[w + 8:w + 64] == b"\xff" * 56)

    # the clock from this computer, on the second
    while time.time() % 1 > 0.05:
        time.sleep(0.005)
    r = L.ask("TIME %d" % wall_now())
    time.sleep(2)
    t = int(L.ask("TIME").split("=")[1])
    check("TIME set from this computer, read 2 s later", r == "ok" and abs(t - wall_now()) <= 1, "board %d, computer %d" % (t, wall_now()))

    # speed
    t0 = time.time(); L.saves(); check("SAVES", True, "%.0f ms for 34.8 KB of text" % ms(t0))
    t0 = time.time(); bad = sum(not L.ask("INFO").startswith("ok fw") for _ in range(300))
    check("300 INFOs, none lost", bad == 0, "%.1f ms each" % (ms(t0) / 300))

    # BYE: this session wrote the save area, so the board starts again (usblink.h)
    check("BYE", L.ask("BYE") == "ok")
    L.close()
    gone, back = wait_port(False, 2, PORT), wait_port(True, PORT_BACK_S, PORT)
    check("a session that wrote ends in a restart: the port goes and comes back", gone is not None and back is not None,
          "gone after %.0f ms, back %.1f s later" % ((gone or 0) * 1000, back or 0))
    time.sleep(0.3)

    # the port opened and closed (DTR up, down) ten times
    ok = 0
    t0 = time.time()
    for _ in range(10):
        M = Link(PORT)
        ok += M.ask("INFO").startswith("ok fw")
        M.close()
        time.sleep(0.2)
    check("ten opens and closes, each answered", ok == 10, "%.0f ms a cycle" % (ms(t0) / 10))

    # the saves put back as they were
    M = Link(PORT)
    n, te, tw = M.restore(before)
    M.close()
    gone, back = wait_port(False, 2, PORT), wait_port(True, PORT_BACK_S, PORT)
    time.sleep(0.3)
    M = Link(PORT)
    after = M.saves()
    t = int(M.ask("TIME").split("=")[1])
    M.ask("BYE")
    M.close()
    diff = sum(1 for x, y in zip(after, before) if x != y)
    check("the backup restored: identical", diff == 0, "ERASE %.2f s, %d WRITEs %.2f s, back %.1f s after RESTART" % (te, n, tw, (gone or 0) + (back or 0)))
    check("the clock kept through the restarts", abs(t - wall_now()) <= 1, "board %d, computer %d" % (t, wall_now()))
    check("no watchdog reset", settings(after) == st0, "settings %s" % (settings(after),))

    print("\n%d of %d passed" % (sum(ok for _, ok in results), len(results)))
    return 0 if all(ok for _, ok in results) else 1


if __name__ == "__main__":
    sys.exit(main())
