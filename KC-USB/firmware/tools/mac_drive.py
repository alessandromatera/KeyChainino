#!/usr/bin/env python3
"""mac_drive.py — our bootloader's drive as this computer sees it: mounted, on the bus but not mounted, or
not there; and why it isn't mounted when macOS's screen is locked (2026-11-28).

    python3 tools/mac_drive.py            # what is there now, one line, then it exits
    python3 tools/mac_drive.py --wait 10  # until a drive is mounted (10 s at most)

**While the Mac's screen is locked, macOS mounts no new disk.** loginwindow answers each mount "no"
(its log: "CopySLMountApprovalCallback | DiskArb - Allow = NO") and ejects the disk; our drive keeps
its medium after an eject, so the Mac finds it again a second later, refuses again, and so on until the
screen is unlocked, when it mounts within a second. Seen as "a drive with no disk" (ioreg: the drive on the
bus, its storage driver attached, no volume) on 2026-11-25, -26, -27 and twice on 2026-11-28: every time
the screen was locked. Nothing wrong with the board.

Library use (kc_link.py, update_board_test.py): screen_locked(), drives_on_bus(),
mounted(), wait_mounted(), why_not_mounted(). Standard library only; on Linux the macOS checks say no.
"""
import glob
import os
import plistlib
import subprocess
import sys
import time

PRODUCT = "KC-USB drive"  # the drive's product string (boot/usbmsc.cpp)
VOLUMES = "/Volumes/KC-USB*"  # macOS names a second one "KC-USB 1"

def _ioreg(*args):
    try:
        return subprocess.run(["ioreg", *args], capture_output=True, timeout=5).stdout
    except (OSError, subprocess.SubprocessError):
        return b""

def screen_locked():
    """macOS: is the console's screen locked (IOConsoleUsers' CGSSessionScreenIsLocked)?"""
    if sys.platform != "darwin":
        return False
    out = _ioreg("-n", "Root", "-d1", "-a")
    try:
        users = plistlib.loads(out).get("IOConsoleUsers", []) if out else []
    except Exception:  # noqa: BLE001  (a format this doesn't know: say unlocked)
        return False
    return any(u.get("CGSSessionScreenIsLocked") for u in users)

def drives_on_bus():
    """How many of our drives this Mac's USB has, mounted or not."""
    if sys.platform != "darwin":
        return 0
    return _ioreg("-p", "IOUSB", "-l", "-w0").decode(errors="replace").count('"USB Product Name" = "%s"' % PRODUCT)

def mounted():
    """The drives' mount points that hold the drive's INFO_UF2.TXT."""
    return [v for v in sorted(glob.glob(VOLUMES)) if os.path.exists(os.path.join(v, "INFO_UF2.TXT"))]

def why_not_mounted():
    """One line: why no drive is mounted (or "" if one is)."""
    if mounted():
        return ""
    n = drives_on_bus()
    if n and screen_locked():
        return ("the drive is on USB but this Mac's screen is locked: macOS mounts no new disk until it is "
                "unlocked (then within a second; nothing wrong with the board)")
    if n:
        return "the drive is on USB but not mounted (a permission dialog up on the Mac?)"
    if screen_locked():
        return "no drive on USB (and this Mac's screen is locked: it would not mount one anyway)"
    return "no drive on USB"

def wait_mounted(timeout=10.0, count=1):
    """Until count drives are mounted: (seconds, mount points), or (None, the ones there are)."""
    t0 = time.time()
    while True:
        m = mounted()
        if len(m) >= count:
            return time.time() - t0, m
        if time.time() - t0 >= timeout:
            return None, m
        time.sleep(0.1)

def main():
    a = sys.argv[1:]
    wait = float(a[1]) if a[:1] == ["--wait"] and len(a) > 1 else 0
    t, m = wait_mounted(wait)
    if t is not None:
        print("mounted: %s%s" % (", ".join(m), " (after %.1f s)" % t if wait else ""))
        return 0
    print(why_not_mounted())
    return 1

if __name__ == "__main__":
    sys.exit(main())
