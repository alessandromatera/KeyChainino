#!/usr/bin/env python3
"""update_board_test.py — the firmware update over the USB link (UPDATE, src/usblink.h; updater/) tested on a
real board plugged into this computer, one-shot (2026-11-25).

    python3 tools/update_board_test.py [STOCK.uf2 OTHER.uf2]     (from firmware/; the page must not hold the port)

STOCK is the image the board ends with (build/kcusb.uf2 by default), OTHER another image for the same board
(build/noradio/kcusb.uf2: make RADIO=0). The board must already run firmware with UPDATE (proto 2): the first
time, drop STOCK on its drive.

What it does: to the same image; to OTHER and back, timed; the refusals before anything is written (another
board's family, a length not whole pages); a sum that isn't the image's ("err header": nothing written, the
old games start); the page silent after "ok" ("err timeout", the old games start); the page stopping half way
("err timeout", no commit: the bootloader opens the drive) and the port closed half way (the board leaves at
once: the drive), each put right by copying STOCK onto the drive, as an owner would drag it; and through it
all, the saves untouched byte for byte, the clock kept, no watchdog reset.

The saves are only read (backed up to build/update-board-test/ first all the same). Nothing is left running.
"""
import copy
import os
import subprocess
import sys
import time

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from kc_link import PORT_BACK_S, Link, find_port, image_of, wait_port, write_backup  # noqa: E402
from link_board_test import settings, wall_now  # noqa: E402
import mac_drive  # noqa: E402

HERE = os.path.dirname(os.path.abspath(__file__))
DRIVE = "/Volumes/KC-USB"
results = []


def check(name, ok, detail=""):
    results.append((name, ok))
    print(("PASS " if ok else "FAIL ") + name + ("  (%s)" % detail if detail else ""))


def back_image(timeout=PORT_BACK_S):
    """The board's port back after its restart: (seconds, INFO's image), or (None, what is there instead)."""
    wait_port(False, 3)
    t = wait_port(True, timeout)
    if t is None:
        return None, "drive" if os.path.isdir(DRIVE) else "nothing"
    time.sleep(0.3)
    L = Link()
    im = L.info()["image"]
    L.ask("BYE")
    L.close()
    return t, im


def drive_mounted(timeout=10):
    t0 = time.time()
    while time.time() - t0 < timeout:
        if os.path.isdir(DRIVE) and os.path.exists(os.path.join(DRIVE, "INFO_UF2.TXT")):
            return time.time() - t0
        time.sleep(0.1)
    print("     (no drive mounted: %s)" % mac_drive.why_not_mounted())
    return None


def drop_on_drive(uf2):
    """As an owner drags the file: copied onto the drive (macOS then fails to write its extended attributes,
    the drive having restarted into the new games: harmless)."""
    subprocess.run(["cp", "-X", uf2, DRIVE + "/"], capture_output=True)


def update(img, **kw):
    L = Link()
    r, secs = L.update(img, **kw)
    L.close()
    return r, secs


def main():
    a = sys.argv[1:]
    stock_path = a[0] if len(a) > 0 else os.path.join(HERE, "..", "build", "kcusb.uf2")
    other_path = a[1] if len(a) > 1 else os.path.join(HERE, "..", "build", "noradio", "kcusb.uf2")
    stock, other = image_of(stock_path), image_of(other_path)
    if not find_port():
        raise SystemExit("no board port: plug it in, and Disconnect the page if it is connected")
    L = Link()
    info = L.info()
    if int(info["proto"]) < 2:
        raise SystemExit("this board's firmware has no UPDATE (proto %s): drop %s on its drive first" % (info["proto"], stock_path))
    saves0 = L.saves()
    # the board's clock against this computer's now: a set clock drifts (up to about a minute a day), so what is
    # checked at the end is that this offset held through the restarts, not that the clock is right
    off0 = int(L.ask("TIME").split("=")[1]) - wall_now() if info.get("clock") == "1" else None
    L.ask("BYE")
    L.close()
    d = os.path.join(HERE, "..", "build", "update-board-test")
    os.makedirs(d, exist_ok=True)
    backup = os.path.abspath(os.path.join(d, "before-%s-%s.kcsaves" % (info["uid"], time.strftime("%Y%m%d-%H%M%S"))))
    write_backup(backup, info, saves0)
    print("board %s family %s, image %s; saves backed up to %s" % (info["uid"], info.get("family", "?"), info["image"], backup))
    print("stock %s %08X (%d KB), other %s %08X (%d KB)\n" % (stock_path, stock.sum, stock.length // 1024, other_path,
                                                              other.sum, other.length // 1024))
    st0 = settings(saves0)

    # the same image, then to the other and back
    r, s = update(stock)
    t, im = back_image()
    check("to the same image", r == "ok" and im == "%08X" % stock.sum, "%.2f s, back %.1f s later" % (s, t or 0))
    r, s = update(other)
    t, im = back_image()
    check("to the other image", r == "ok" and im == "%08X" % other.sum,
          "%d KB in %.2f s (%.0f KB/s), back %.1f s later" % (other.length // 1024, s, other.length / 1024 / s, t or 0))
    r, s = update(stock)
    t, im = back_image()
    check("and back to the stock image", r == "ok" and im == "%08X" % stock.sum,
          "%d KB in %.2f s (%.0f KB/s), back %.1f s later" % (stock.length // 1024, s, stock.length / 1024 / s, t or 0))

    # the whole image in one stream (proto 3): the system and the stock game files, a few seconds; the library the same after
    if int(info["proto"]) >= 3 and len(stock.all) > stock.length:
        L = Link()
        lib0 = sorted(L.library() or [])
        L.ask("BYE")
        L.close()
        r, s = update(stock, stream=stock.all)
        t, im = back_image()
        L = Link()
        lib1 = sorted(L.library() or [])
        L.ask("BYE")
        L.close()
        check("the whole image in one stream: the system and its game files", r == "ok" and im == "%08X" % stock.sum and lib1 == lib0 and s < 12,
              "%d KB in %.2f s (%.0f KB/s), back %.1f s later, %d game files before and after" % (len(stock.all) // 1024, s, len(stock.all) / 1024 / s, t or 0, len(lib1)))

    # refused before anything: the board stays in its session, nothing restarts
    L = Link()
    rs = [L.ask("UPDATE %X %X %X" % (stock.length, stock.sum, ~stock.family & 0xFFFFFFFF)),  # another board's family
          L.ask("UPDATE %X %X %X" % (stock.length + 1, stock.sum, stock.family)),
          L.ask("UPDATE %X %X" % (stock.length, stock.sum))]
    check("refused at once: another board's family, a length not whole pages, a missing number",
          rs == ["err family", "err argument", "err argument"], str(rs))
    check("... and the board still answers", L.ask("INFO").startswith("ok fw=kcusb"))
    L.ask("BYE")
    L.close()
    time.sleep(0.3)

    # a sum that isn't the image's: the header page doesn't match, nothing written
    w = copy.copy(other)
    w.sum = other.sum ^ 1
    r, s = update(w)
    t, im = back_image()
    check("another sum announced: err header, the old games start", r == "err header" and im == "%08X" % stock.sum,
          "%s after %.2f s, image %s" % (r, s, im))

    # silent after the ok: nothing written
    r, s = update(other, send=0)
    t, im = back_image()
    check("the page silent after the ok: err timeout (5 s), the old games start",
          r == "err timeout" and 4.5 < s < 7 and im == "%08X" % stock.sum, "%s after %.1f s, image %s" % (r, s, im))

    # half way, then silent: no commit, the drive
    r, s = update(other, send=other.length // 2)
    m = drive_mounted()
    check("the page stops half way: err timeout (3 s), then the drive (no commit)", r == "err timeout" and m is not None,
          "%s %.1f s after the first byte, the drive mounted %.1f s later" % (r, s, m or 0))
    if m is not None:
        drop_on_drive(stock_path)
        t, im = back_image(15)
        check("... the .uf2 dropped on the drive: the stock image again", im == "%08X" % stock.sum, "image %s" % im)

    # half way, then the port closed (the tab shut): the board leaves at once
    L = Link()
    if L.ask("UPDATE %X %X %X" % (other.length, other.sum, other.family)) == "ok":
        L.send(other.bytes[:other.length // 3])
        time.sleep(0.5)
        t0 = time.time()
        L.close()
        gone = wait_port(False, 3)
        m = drive_mounted()
        check("the port closed half way: the board leaves at once, the drive opens", gone is not None and gone < 1 and m is not None,
              "port gone %.0f ms after the close, the drive %.1f s later" % ((gone or 0) * 1000, m or 0))
        if m is not None:
            drop_on_drive(stock_path)
            t, im = back_image(15)
            check("... the .uf2 dropped on the drive: the stock image again", im == "%08X" % stock.sum, "image %s" % im)
    else:
        check("the port closed half way: UPDATE accepted", False)
        L.close()

    # through it all
    L = Link()
    saves1 = L.saves()
    tm = int(L.ask("TIME").split("=")[1]) if info.get("clock") == "1" else None
    im = L.info()["image"]
    L.ask("BYE")
    L.close()
    check("the saves untouched by every update, byte for byte", saves1 == saves0,
          "%d bytes differ" % sum(x != y for x, y in zip(saves0, saves1)))
    if tm is not None and off0 is not None:
        off1 = tm - wall_now()
        check("the clock kept through the restarts", abs(off1 - off0) <= 2,
              "board %+d s from this computer at the start, %+d s at the end" % (off0, off1))
    check("no watchdog reset", settings(saves1) == st0, "settings %s" % (settings(saves1),))
    check("the board ends on the stock image", im == "%08X" % stock.sum, im)

    print("\n%d of %d passed" % (sum(ok for _, ok in results), len(results)))
    return 0 if all(ok for _, ok in results) else 1


if __name__ == "__main__":
    sys.exit(main())
