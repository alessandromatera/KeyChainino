#!/usr/bin/env python3
"""kc_link.py — the stock firmware's USB link (src/usblink.h) from this Mac's terminal, one-shot.

    python3 tools/kc_link.py INFO GAMES "ITEM 8" ...     each argument one command, the replies printed
    python3 tools/kc_link.py --backup FILE.kcsaves         the save area into a backup (the page's format)
    python3 tools/kc_link.py --restore FILE.kcsaves        a backup put back (ERASE, WRITE, RESTART), then
                                                           read back and compared byte for byte
    python3 tools/kc_link.py --update FILE                 the firmware over the link (UPDATE, proto 2; proto 3 sends the whole image):
                                                           a .uf2 (images/stock/), the games' .bin from
                                                           0x4000 or a whole .bin from 0 (its games); then
                                                           the board's INFO checked against the new image;
                                                           a .uf2 with a game file in its library
                                                           (the stock .uf2 carries the stock games) then installs the game files too, one RESTART.
                                                           Your own games on the board stay where they are: the file's games go in
                                                           around them, and one whose place is taken stays out, and is named
    python3 tools/kc_link.py --game FILE                   a game file on the KC API into the board's
                                                           library (LIB, LIB ERASE / LIB WRITE with its
                                                           first 64 bytes last, RESTART): a .kcg
                                                           (studio/api/Makefile; it goes in the first free
                                                           place, moved by its fix-ups) or the game of a
                                                           .uf2 (images/kcapi/; only where the .uf2 put it).
                                                           A game of the same name already there is
                                                           replaced, keeping its record and save; with no
                                                           room for the new one nothing is changed. The
                                                           board must run the system with the KC API (api=)
    python3 tools/kc_link.py --remove NAME                 the game file NAME taken out of the library, with
                                                           its record and save (LIB REMOVE, RESTART)
    python3 tools/kc_link.py LIB                           (any command) the library as the board lists it
    python3 tools/kc_link.py DRIVE                         the drive opened; then waits for it to mount (10 s),
                                                           or says why not (a locked Mac mounts no disk: mac_drive.py)

The port is found by itself (/dev/cu.usbmodem* on macOS, /dev/ttyACM* on Linux); --port PATH picks one.
The page (KC Studio (https://studio.keychainino.com/)) holding the port makes it busy: Disconnect there first. Nothing is left running.
Library use: Link, find_port(), read_backup(), write_backup(), erased_chunk(), image_of() (link_board_test.py),
update_board().
"""
import base64
import errno
import glob
import json
import os
import select
import struct
import sys
import termios
import time

SAVES_BYTES = 16384  # the stock firmware's save area; INFO's saves= says each board's (28672 with the KC API)
SAVES_LINE = 64
ERASED = 0xF3F9BDA9  # what an erased flash word reads on the CH592 (src/hw.h HW_FLASH_ERASED), not 0xFFFFFFFF


def find_port():
    p = sorted(glob.glob("/dev/cu.usbmodem*")) + sorted(glob.glob("/dev/ttyACM*"))
    return p[0] if p else None


# How long a restarted board's port may take to come back: 1.8-1.9 s on the Mac, 7-11 s in a Linux VM (VMware's USB
# pass-through hands the device back to the VM only after the host has seen it again; 2026-11-27, Kali on ARM64)
PORT_BACK_S = 30


def wait_port(present, timeout=5.0, port=None):
    """Until the board's port is there (present) or gone; the seconds it took, or None. port: that path (with
    two boards plugged in, the other's would always be there); none: any board's."""
    t0 = time.time()
    while time.time() - t0 < timeout:
        if (os.path.exists(port) if port else bool(find_port())) == present:
            return time.time() - t0
        time.sleep(0.01)
    return None


APP_BASE, APP_END, HEADER_OFF, PAGE, APP_MAGIC = 0x4000, 0x70000, 0x100, 256, 0x3150414B  # src/kcboot.h


class Image:
    """What UPDATE sends: the games from 0x4000 as the drive would hold them, and their header's figures."""

    def __init__(self, games, name):
        if len(games) < 2 * PAGE or struct.unpack_from("<I", games, HEADER_OFF)[0] != APP_MAGIC:
            raise SystemExit("kc_link: %s has no KC-USB games header at 0x4100" % name)
        _, self.family, base, self.length, self.sum = struct.unpack_from("<5I", games, HEADER_OFF)
        if base != APP_BASE or self.length % PAGE or self.length > len(games) + PAGE:
            raise SystemExit("kc_link: %s: a header for %#x, %d bytes: not an image for the drive" % (name, base, self.length))
        self.bytes = (games + b"\xff" * PAGE)[:self.length]
        # everything the file holds after the system (the stock game files), page by page, blank pages at the end dropped
        self.all = games[:APP_END - APP_BASE]
        while len(self.all) > self.length and self.all[-PAGE:] == b"\xff" * PAGE:
            self.all = self.all[:-PAGE]
        self.all = self.all + b"\xff" * (-len(self.all) % PAGE)
        if len(self.all) < self.length:
            self.all = self.bytes
        self.name = name


def image_of(path):
    data = open(path, "rb").read()
    if path.endswith(".uf2"):
        sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
        import kc_image
        games, _ = kc_image.from_uf2(data)
    elif len(data) > APP_BASE + HEADER_OFF and struct.unpack_from("<I", data, APP_BASE + HEADER_OFF)[0] == APP_MAGIC:
        games = data[APP_BASE:]  # a whole image from 0: the bootloader in front
    else:
        games = data
    return Image(games, os.path.basename(path))


sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import kc_boards  # noqa: E402  (the UF2 family's board name)
import kc_game  # noqa: E402  (src/kcabi.h's numbers, read_kcg, place)
import mac_drive  # noqa: E402  (is the drive mounted, and if not, why: a locked Mac mounts no disk)

KC = kc_game.A


class Game:
    """A game file to install: its bytes as linked (or as placed, from a .uf2), its fix-ups (None: it can lie
    only at base), its name."""

    def __init__(self, data, fix, path):
        self.bytes, self.fix, self.path = data + b"\xff" * (-len(data) % 4), fix, path
        self.base = kc_game.header(data)["base"]
        self.stock = kc_game.header(data)["format"] == 2  # one of the firmware's own games
        self.name = kc_game.name_of(data)


def game_of(path):
    """A .kcg's game file, or the first game file in the library of a .uf2 (images/kcapi/: placed already,
    so it goes only where it lies). None if the file holds none."""
    data = open(path, "rb").read()
    if path.endswith(".uf2"):
        import kc_image
        image, _ = kc_image.from_uf2(data)
        lib = image[KC["KC_LIB_BASE"] - APP_BASE:]
        at = next((o for o in range(0, len(lib) - 4, KC["KC_LIB_ALIGN"])
                   if struct.unpack_from("<I", lib, o)[0] == KC["KC_GAME_MAGIC"]), None)
        if at is None:
            return None
        data = lib[at:]
    try:
        g, fix = kc_game.read_kcg(data)
    except ValueError as e:
        raise SystemExit("kc_link: %s: %s" % (path, e))
    if kc_game.header(g) is None or kc_game.header(g)["magic"] != KC["KC_GAME_MAGIC"]:
        return None
    bad = kc_game.problems(g) if fix is None else kc_game.problems(kc_game.place(g, fix, KC["KC_LIB_BASE"]), KC["KC_LIB_BASE"])
    if bad:
        raise SystemExit("kc_link: %s: %s" % (path, "; ".join(bad)))
    return Game(g, fix, path)


def games_of(path):
    """Every game file in the library of a .uf2 (the stock .uf2 carries the stock games), placed as they lie, in the
    flash's order; a .kcg: the one game; none: []."""
    if not path.endswith(".uf2"):
        g = game_of(path)
        return [g] if g else []
    return games_in(image_of(path), path)


def games_in(img, path):
    """The game files an Image carries, placed as they lie."""
    lib = img.all.ljust(APP_END - APP_BASE, b"\xff")[KC["KC_LIB_BASE"] - APP_BASE:]
    out, o = [], 0
    while o + 76 <= len(lib):
        if struct.unpack_from("<I", lib, o)[0] != KC["KC_GAME_MAGIC"]:
            o += KC["KC_LIB_ALIGN"]
            continue
        h = kc_game.header(lib[o:])
        n = h["end"] - h["base"]
        g, fix = kc_game.read_kcg(lib[o:o + n])
        out.append(Game(g, fix, path))
        o += -(-n // KC["KC_LIB_ALIGN"]) * KC["KC_LIB_ALIGN"]
    return out


def library_of(lines):
    """LIB's lines -> [(address, length, kind, record, name)]."""
    out = []
    for l in lines:
        if l.startswith("l "):
            a, n, k, r, name = l[2:].split(" ", 4)
            out.append((int(a, 16), int(n, 16), int(k), int(r), name))
    return out


def free_place(games, length):
    """The first 4 KB boundary of the library with room for length bytes (kc-game.mjs freePlace), or None."""
    align = KC["KC_LIB_ALIGN"]
    at = KC["KC_LIB_BASE"]
    for a, n, *_ in sorted(games):
        if at + length <= a:
            return at
        at = max(at, a + -(-n // align) * align)
    return at if at + length <= KC["KC_LIB_END"] else None


class NoPlace(SystemExit):
    """A game that can't go into the library as it is (nothing has been changed for it)."""


def spot(games, g, own=(), push_out=False):
    """Where g goes in a library that holds games (Link.library()), worked out before anything is touched: (address, [the
    addresses of the games to take out first]). A game takes the place of the one with its name. push_out: a file
    without fix-ups has one place only, and what lies there goes, but never a game in own (names). NoPlace if it can't."""
    align = KC["KC_LIB_ALIGN"]
    if g.stock and g.name in own:
        raise NoPlace("kc_link: %s stays out: your own %s has its name" % (g.name, g.name))
    out, others = [x[0] for x in games if x[4] == g.name], [x for x in games if x[4] != g.name]
    if g.fix is not None:
        at = free_place(others, len(g.bytes))
        if at is None:
            raise NoPlace("kc_link: no room for %s (%d bytes) in the library: nothing was changed for it" % (g.name, len(g.bytes)))
        return at, out
    at = g.base  # placed already (a .uf2's): only where it lies
    lies = [x for x in others if x[0] < at + len(g.bytes) and at < x[0] + -(-x[1] // align) * align]
    stay = [x[4] for x in lies if not push_out or x[4] in own]
    if stay:
        raise NoPlace("kc_link: %s can lie only at %#x, where %s is: take it out first (--remove %s), or "
                      "install its .kcg" % (g.name, at, stay[0], stay[0]))
    return at, out + [x[0] for x in lies]


def around_own(img, held, games, own):
    """What an update of the whole image may send to a board that holds games, some of them the owner's (own: names): the
    stream is written over all in its way, so it stops before the first of the owner's.
    -> (the bytes, [the image's games in them], [the names it stops for])"""
    end = APP_BASE + len(img.all)
    news = {g.name for g in held if not g.stock}  # a new version of one of the owner's
    mine = [x for x in games if x[4] in own and x[0] < end]
    around = [x for x in mine if x[4] not in news]
    while True:
        cut = min([end] + [x[0] for x in around])
        cut = min([cut] + [g.base for g in held if g.base < cut < g.base + len(g.bytes)])
        sent = [g for g in held if g.base < cut and not (g.stock and g.name in own)]
        lost = [x for x in mine if x not in around and x[0] < cut and x[4] not in {g.name for g in sent}]
        if not lost:
            break
        around += lost
    if not sent:
        return img.bytes, [], [x[4] for x in around]
    b = bytearray(img.all[:cut - APP_BASE])
    for g in held:
        if g.base < cut and g not in sent:
            b[g.base - APP_BASE:g.base - APP_BASE + len(g.bytes)] = b"\xff" * len(g.bytes)
    return bytes(b), sent, [x[4] for x in around]


def erased_chunk(b):
    """Bytes that are all erased words: nothing to write there after an ERASE."""
    return all(w == ERASED for w in struct.unpack("<%dI" % (len(b) // 4), b))


class Link:
    def __init__(self, path=None):
        self.path = path or find_port()
        if not self.path:
            raise SystemExit("kc_link: no board port (plugged in? the page connected? Disconnect it there)")
        self.fd = os.open(self.path, os.O_RDWR | os.O_NOCTTY | os.O_NONBLOCK)
        a = termios.tcgetattr(self.fd)
        a[0] = 0
        a[1] = 0
        a[2] |= termios.CLOCAL | termios.CREAD
        a[3] = 0
        termios.tcsetattr(self.fd, termios.TCSANOW, a)
        self.buf = b""

    def close(self):
        try:
            os.close(self.fd)
        except OSError:
            pass

    def send(self, data):
        os.write(self.fd, data)

    def lines(self, timeout=3.0, until_reply=True):
        """Lines received until one starting ok/err (until_reply), or the timeout."""
        out = []
        end = time.time() + timeout
        while time.time() < end:
            while b"\n" in self.buf:
                line, self.buf = self.buf.split(b"\n", 1)
                s = line.decode(errors="replace").rstrip("\r")
                out.append(s)
                if until_reply and (s.startswith("ok") or s.startswith("err")):
                    return out
            r, _, _ = select.select([self.fd], [], [], 0.02)
            if r:
                try:
                    chunk = os.read(self.fd, 65536)
                except OSError:
                    out.append("(port gone)")
                    return out
                if not chunk:
                    out.append("(port closed)")
                    return out
                self.buf += chunk
        if until_reply:
            out.append("(no reply in %.1f s)" % timeout)
        return out

    def command(self, cmd, timeout=5.0):
        """All the lines of the reply; the last is the ok/err line."""
        self.send(cmd.encode() + b"\n")
        return self.lines(timeout)

    def ask(self, cmd, timeout=5.0):
        return self.command(cmd, timeout)[-1]

    def info(self):
        r = self.ask("INFO")
        if not (r.startswith("ok fw=kcusb") or r.startswith("ok fw=pictures")):  # the stock firmware's link, or Pictures' (its own)
            raise SystemExit("kc_link: not the stock firmware's link (nor Pictures'): %r" % r)
        return dict(p.split("=", 1) for p in r[3:].split() if "=" in p)

    def saves(self):
        lines = self.command("SAVES", 30)
        total = int(lines[-1].split("=")[1]) if lines and lines[-1].startswith("ok n=") else -1
        b = bytearray(max(total, 0))
        n = 0
        for l in lines:
            if l.startswith("s "):
                off = int(l[2:6], 16)
                d = bytes.fromhex(l[7:])
                b[off:off + len(d)] = d
                n += len(d)
        if total <= 0 or n != total:
            raise SystemExit("kc_link: SAVES gave %d bytes, %r" % (n, lines[-1] if lines else None))
        return bytes(b)

    def restore(self, b, progress=None):
        """ERASE, the backup's chunks that aren't all erased words, RESTART: the port then goes (the board
        starts again). Returns (chunks written, seconds for ERASE, seconds for the writes)."""
        room = int(self.info().get("saves", SAVES_BYTES))
        if len(b) % SAVES_LINE or not len(b):
            raise SystemExit("kc_link: not a backup's size: %d bytes" % len(b))
        chunks = [o for o in range(0, len(b), SAVES_LINE) if not erased_chunk(b[o:o + SAVES_LINE])]
        if chunks and chunks[-1] >= room:
            raise SystemExit("kc_link: the backup holds %d bytes of saves past this board's %d (the library's records:"
                             " its firmware has no KC API)" % (len(b) - room, room))
        t0 = time.time()
        r = self.ask("ERASE", 20)
        if r != "ok":
            raise SystemExit("kc_link: ERASE: %r" % r)
        t1 = time.time()
        for k, o in enumerate(chunks):
            r = self.ask("WRITE %X %s" % (o, b[o:o + SAVES_LINE].hex().upper()))
            if r != "ok":
                raise SystemExit("kc_link: WRITE %X: %r" % (o, r))
            if progress:
                progress(k + 1, len(chunks))
        t2 = time.time()
        r = self.ask("RESTART")
        if r != "ok":
            raise SystemExit("kc_link: RESTART: %r" % r)
        return len(chunks), t1 - t0, t2 - t1


    def library(self):
        """LIB -> [(address, length, kind, record, name)]; None from a firmware without the library."""
        lines = self.command("LIB")
        if not lines or lines[-1] == "err command":
            return None
        if not lines[-1].startswith("ok n="):
            raise SystemExit("kc_link: LIB: %r" % lines[-1])
        return library_of(lines)

    def own(self):
        """The names of the owner's own games on the board: those GAMES marks as not the firmware's (flag 0x10)."""
        lines = self.command("GAMES")
        if not lines or not lines[-1].startswith("ok"):
            raise SystemExit("kc_link: GAMES: %r" % (lines[-1] if lines else None))
        return {l.split(" ", 5)[5] for l in lines if l.startswith("g ") and int(l.split(" ")[3], 16) & 0x10}

    def take_out(self, at):
        r = self.ask("LIB REMOVE %X KEEP" % at, 20)
        if r != "ok":
            raise SystemExit("kc_link: LIB REMOVE %X KEEP: %r" % (at, r))

    def install_game(self, g, progress=None, restart=True, push_out=False, own=()):
        """A game file into the library, where spot() says (NoPlace: nothing changed): the games in its way and the one of
        the same name taken out first, keeping their records and saves (LIB REMOVE KEEP); LIB ERASE, the bytes past the
        first 64, then the first 64 (the header's magic: until then it is no game); RESTART: the port goes
        and the board starts again, its menu reading the library. Returns (address, chunks, seconds, replaced)."""
        t0 = time.time()
        games = self.library()
        if games is None:
            raise SystemExit("kc_link: this board's firmware has no library (LIB): update it first (images/kcapi/)")
        at, out = spot(games, g, own, push_out)
        for x in out:
            self.take_out(x)
        b = kc_game.place(g.bytes, g.fix, at)
        r = self.ask("LIB ERASE %X %X" % (at, len(b)), 20)
        if r != "ok":
            raise SystemExit("kc_link: LIB ERASE: %r" % r)
        offs = list(range(SAVES_LINE, len(b), SAVES_LINE)) + [0]
        for k, o in enumerate(offs):
            r = self.ask("LIB WRITE %X %s" % (at + o, b[o:o + SAVES_LINE].hex().upper()))
            if r != "ok":
                raise SystemExit("kc_link: LIB WRITE %X: %r" % (at + o, r))
            if progress:
                progress(k + 1, len(offs))
        secs = time.time() - t0
        if restart:
            r = self.ask("RESTART")
            if r != "ok":
                raise SystemExit("kc_link: RESTART: %r" % r)
        return at, len(offs), secs, any(x[4] == g.name for x in games)

    def update(self, img, progress=None, send=None, stream=None):
        """UPDATE, then the image's bytes (send: only that many, for the tests), then the board's answer.
        stream (a board of proto 3): the system and the pages after it too, the game files (around_own()'s).
        Returns (answer, seconds from the first byte to the answer)."""
        stream = stream or img.bytes
        r = self.ask("UPDATE %X %X %X" % (len(stream), img.sum, img.family))
        if r != "ok":
            return r, 0.0
        data = stream[:len(stream) if send is None else send]
        t0 = time.time()
        at = 0
        while at < len(data):
            _, w, _ = select.select([], [self.fd], [], 5.0)
            if not w:
                return "(the board took nothing for 5 s at byte %d)" % at, time.time() - t0
            try:
                at += os.write(self.fd, data[at:at + 4096])
            except OSError as e:
                if e.errno in (errno.EAGAIN, errno.EWOULDBLOCK):
                    continue
                return "(port gone at byte %d: %s)" % (at, e.strerror), time.time() - t0
            if progress:
                progress(at, len(data))
        out = self.lines(15)
        return out[-1], time.time() - t0


def write_backup(path, info, b):
    json.dump({"kind": "kc-usb-saves", "format": 1, "saved": time.strftime("%Y-%m-%dT%H:%M:%S%z"),
               "board": {k: info.get(k) for k in ("uid", "family", "ver", "image")},
               "saves": base64.b64encode(b).decode()}, open(path, "w"), indent=1)


def read_backup(path):
    j = json.load(open(path))
    if j.get("kind") != "kc-usb-saves" or j.get("format") != 1:
        raise SystemExit("kc_link: %s is not a KC-USB backup" % path)
    b = base64.b64decode(j["saves"])
    if len(b) < SAVES_BYTES or len(b) % SAVES_LINE:
        raise SystemExit("kc_link: %s holds %d bytes of saves" % (path, len(b)))
    return b, j


def back_and_list(port):
    gone, back = wait_port(False, 3, port), wait_port(True, PORT_BACK_S, port)
    if back is None:
        raise SystemExit("kc_link: the board's port didn't come back")
    time.sleep(0.3)
    L = Link(port)
    games = L.library()
    L.ask("BYE")
    L.close()
    return (gone or 0) + back, games


def install(port, g):
    """--game, and --update's second step: the game into the library, then the board's LIB shows it."""
    L = Link(port)
    info = L.info()
    if "api" not in info:
        L.close()
        raise SystemExit("kc_link: this board's firmware has no KC API (no api= in INFO): put a system built with "
                         "it first (images/kcapi/, --update or the drive)")
    print("board %s: the game %s from %s, %d bytes, into the library" % (info["uid"], g.name, os.path.basename(g.path),
                                                                        len(g.bytes)))
    at, n, secs, replaced = L.install_game(g, own=L.own())
    L.close()
    print("  %sLIB ERASE + %d LIB WRITEs at %#x in %.2f s, RESTART" % ("LIB REMOVE KEEP (the old one), " if replaced else "",
                                                                     n, at, secs))
    t, games = back_and_list(port)
    mine = [x for x in games or [] if x[4] == g.name and x[0] == at]
    print("back after %.1f s: %s" % (t, ("%s at %#x, its record %d" % (g.name, at, mine[0][3])) if mine else "not in LIB"))
    for x in games or []:
        print("  l %05X %05X %d %d %s" % x)
    return 0 if mine else 1


def install_many(port, games, old=(), push_out=True):
    """--update's second step: the file's games that didn't go with the system, one RESTART at the end. The owner's own stay;
    a game with no place is named and left out (push_out: spot()). old: addresses of older versions of games that did, taken out first."""
    L = Link(port)
    info = L.info()
    if "api" not in info:
        L.close()
        raise SystemExit("kc_link: this board's firmware has no KC API (no api= in INFO)")
    t0 = time.time()
    own, placed, left = L.own(), [], []
    for at in old:
        L.take_out(at)
    for g in games:
        try:
            placed.append((g.name, L.install_game(g, restart=False, push_out=push_out, own=own)[0]))
        except NoPlace as e:
            left.append(str(e).replace("kc_link: ", ""))
        sys.stdout.write("\r  game files %d of %d (%s)      " % (len(placed) + len(left), len(games), g.name))
        sys.stdout.flush()
    print()
    for l in left:
        print("  left out: " + l)
    L.ask("RESTART")
    L.close()
    t, lib = back_and_list(port)
    have = {(x[4], x[0]) for x in lib or []}
    missing = [p for p in placed if p not in have]
    print("%d game files written in %.1f s; back after %.1f s: %s" % (len(placed), time.time() - t0, t,
                                                                      "all in LIB" if not missing else "missing: %s" % missing))
    return 0 if not missing else 1


def remove(port, name):
    L = Link(port)
    games = L.library()
    if games is None:
        raise SystemExit("kc_link: this board's firmware has no library (LIB)")
    hit = [x for x in games if x[4] == name.upper()]
    if not hit:
        raise SystemExit("kc_link: no %s in the library: %s" % (name, ", ".join(x[4] for x in games) or "empty"))
    r = L.ask("LIB REMOVE %X" % hit[0][0], 20)
    if r != "ok":
        raise SystemExit("kc_link: LIB REMOVE: %r" % r)
    L.ask("RESTART")
    L.close()
    t, games = back_and_list(port)
    print("%s taken out (and its record); back after %.1f s: %s" % (hit[0][4], t, ", ".join(x[4] for x in games or []) or "the library is empty"))
    return 0


def main():
    args = sys.argv[1:]
    port = None
    if args[:1] == ["--port"]:
        port, args = args[1], args[2:]
    port = port or find_port()  # one path from here on: its own port is the one waited for after a restart
    if not args:
        print(__doc__)
        return 1
    if args[0] == "--backup":
        L = Link(port)
        info = L.info()
        b = L.saves()
        L.ask("BYE")
        L.close()
        write_backup(args[1], info, b)
        print("backup of %s (image %s): %s" % (info["uid"], info["image"], args[1]))
        return 0
    if args[0] == "--restore":
        b, j = read_backup(args[1])
        L = Link(port)
        info = L.info()
        if j.get("board", {}).get("uid") not in (None, info["uid"]):
            print("note: the backup is from board %s, this is %s" % (j["board"]["uid"], info["uid"]))
        n, te, tw = L.restore(b)
        L.close()
        print("ERASE %.2f s, %d WRITEs %.2f s, RESTART" % (te, n, tw))
        gone, back = wait_port(False, port=port), wait_port(True, PORT_BACK_S, port)
        if back is None:
            raise SystemExit("kc_link: the board didn't come back")
        time.sleep(0.3)
        L = Link(port)
        now = L.saves()
        L.ask("BYE")
        L.close()
        diff = sum(1 for x, y in zip(now, b) if x != y)
        print("back after %.1f s; %s" % ((gone or 0) + back, "identical to the backup" if not diff else "%d bytes differ" % diff))
        return 0 if not diff else 1
    if args[0] == "--game":
        g = game_of(args[1])
        if g is None:
            raise SystemExit("kc_link: %s holds no game file" % args[1])
        return install(port, g)
    if args[0] == "--remove":
        return remove(port, args[1])
    if args[0] == "--update":
        return update_board(port, args[1])
    L = Link(port)
    had = len(mac_drive.mounted())  # another board's drive may be mounted already
    for c in args:
        t0 = time.time()
        out = L.command(c, 20 if c.split()[0] in ("SAVES", "ERASE") else 5)
        print("> %s  (%.0f ms)" % (c[:70], (time.time() - t0) * 1000))
        for l in (out if len(out) <= 8 else out[:3] + ["... %d lines ..." % (len(out) - 4)] + out[-1:]):
            print("  " + l[:160])
        if c == "DRIVE" and out and out[-1] == "ok":  # the port goes; the drive should mount in ~2 s
            L.close()
            t, m = mac_drive.wait_mounted(10, had + 1)
            print("  drive mounted in %.1f s: %s" % (t, ", ".join(m)) if t is not None else
                  "  no drive mounted in 10 s: " + mac_drive.why_not_mounted())
            return 0 if t is not None else 1
    L.close()
    return 0


def update_board(port, path):
    """--update: the firmware file at path onto the board over the link, its INFO checked after, then its game files
    in LIB. Returns 0 when the board runs it, 1 if not."""
    img = image_of(path)
    L = Link(port)
    info = L.info()
    if int(info.get("proto", "1")) < 2:
        raise SystemExit("kc_link: this board's firmware (proto %s) has no UPDATE: drop the .uf2 on its drive "
                         "once (DRIVE, or Down + USB)" % info.get("proto"))
    # family=: the board's UF2 family (firmware from 2026-12-05; an older one has the board judge, "err family")
    if "family" in info and int(info["family"], 16) != img.family:
        raise SystemExit("kc_link: %s is for the %s, the board is the %s" % (
            img.name, kc_boards.name(img.family), kc_boards.name(int(info["family"], 16))))
    print("board %s image %s -> %s (%d KB, sum %08X)" % (info["uid"], info["image"],
                                                         img.name, img.length // 1024, img.sum))
    last = [0]

    def bar(at, n):
        if at - last[0] >= n // 20 or at == n:
            last[0] = at
            sys.stdout.write("\r  sent %3d %%" % (100 * at // n))
            sys.stdout.flush()
    gs, stream, sent, around = games_in(img, path), None, [], []
    # a board that can't list its library (Pictures) may hold games of the owner's: its system first, alone
    lib = L.library() if len(gs) > 1 and int(info.get("proto", "1")) >= 3 else None
    if lib is not None:
        stream, sent, around = around_own(img, gs, lib, L.own())
        print("proto 3: the system and %d of its %d game files in one stream (%d KB)" % (len(sent), len(gs), len(stream) // 1024))
        if around:
            print("your own %s: left where it lies, the other games go in around" % ", ".join(around))
    r, secs = L.update(img, bar, stream=stream)
    print()
    L.close()
    print("answer %r after %.2f s" % (r, secs))
    if r != "ok":
        print("(after an error past the first 512 bytes the board opens its drive: drop the .uf2 there)")
    gone, back = wait_port(False, 3, port), wait_port(True, PORT_BACK_S, port)
    if back is None:
        raise SystemExit("kc_link: the board's port didn't come back (the drive? %s)" %
                         ("mounted" if mac_drive.mounted() else mac_drive.why_not_mounted()))
    time.sleep(0.3)
    L = Link(port)
    now = L.info()
    L.ask("BYE")
    L.close()
    ok = r == "ok" and now["image"] == "%08X" % img.sum
    print("back after %.1f s: image %s %s" % ((gone or 0) + back, now["image"],
                                               "= the new one" if ok else "(the new one is %08X)" % img.sum))
    if not ok or not gs:
        return 0 if ok else 1
    rest, old = [g for g in gs if g not in sent], []
    if sent:
        L = Link(port)
        lib = L.library() or []
        L.ask("BYE")
        L.close()
        at = {g.name: g.base for g in sent}
        missing = [n for n in at if (n, at[n]) not in {(x[4], x[0]) for x in lib}]
        print("%d game files in LIB%s" % (len(lib), "" if not missing else "; missing: %s" % ", ".join(missing)))
        if missing:
            return 1
        old = [x[0] for x in lib if x[0] != at.get(x[4], x[0])]
    return install_many(port, rest, old, push_out=len(gs) > 1) if rest or old else 0


if __name__ == "__main__":
    sys.exit(main())
