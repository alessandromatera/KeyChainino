#!/usr/bin/env python3
"""kc_game.py — game files on the KC API (src/kcabi.h, studio/api/kc.h).

  kc_game.py check GAME.kcg ...          the header read and checked as the system checks it
                                         (src/kcapi.cpp, valid()), and the fix-ups; prints the
                                         game's name, kind, flash and RAM; exits 1 if the system
                                         would refuse it
  kc_game.py fixups LINKED.bin UP.bin DOWN.bin OUT.kcg
                                         a .kcg from three links of one game (studio/api/Makefile):
                                         at KC_LINK_BASE, 4 KB above and 56 KB below. The words that
                                         moved by 4 KB between the first two are its fix-ups; they
                                         must move the first into the third exactly, or the game
                                         holds an address they can't move (stops, saying where)
  kc_game.py image SYSTEM.bin GAME.kcg [GAME.kcg ...] OUT.bin
                                         one flash image from address 0: the system built with the
                                         KC API (make KC_API=1: kcusb.bin, bootloader and games)
                                         and the game files in its library, one after another from
                                         KC_LIB_BASE, each moved there by its fix-ups: for the
                                         simulator and the ROM path (B + USB)
  kc_game.py uf2 SYSTEM.uf2 GAME.kcg [GAME.kcg ...] OUT.uf2
                                         the same for the KC-USB drive (Down + USB, drag it on):
                                         the system's blocks (make KC_API=1: kcusb.uf2) and the game
                                         files' after them, one transfer. The drive takes any block
                                         of the games' area and checks the sum over the system only
                                         (boot/uf2.cpp), so the game files go in with it

As a module (tools/kc_link.py): read_kcg(), place(), problems(), name_of().

The numbers (the library, the pool, the magics) are read from src/kcabi.h, so this stays in step
with it. One-shot: reads, writes, exits.
"""
import os
import re
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
ABI = os.path.join(HERE, "..", "src", "kcabi.h")


def abi():
    text = open(ABI).read()
    d = {}
    for name, value in re.findall(r"#define (KC_\w+) (?:KC_N\()?(0x[0-9A-Fa-f]+|\d+)\)?\s", text):
        d[name] = int(value, 0)
    d["KC_GAME_RAM"] = d["KC_POOL_BYTES"] - d["KC_RUN_BYTES"]
    return d


A = abi()
FIELDS = ["magic", "api_kind_format", "base", "end", "name", "icon", "intro", "win", "lose", "score",
          "setup", "loop", "leave", "dataLoad", "dataStart", "dataEnd", "bssEnd", "initStart", "initEnd"]
KINDS = {0: "GAME", 1: "TOOL", 2: "GAME_FOR_TWO"}
UP, DOWN = 0x61000, 0x52000  # studio/api/Makefile's two more links


def header(data):
    if len(data) < 4 * len(FIELDS):
        return None
    words = struct.unpack_from("<%dI" % len(FIELDS), data, 0)
    h = dict(zip(FIELDS, words))
    h["api"] = h["api_kind_format"] & 0xFFFF
    h["kind"] = (h["api_kind_format"] >> 16) & 0xFF
    h["format"] = h["api_kind_format"] >> 24
    if h["format"] == 2 and len(data) >= 4 * len(FIELDS) + 12:  # a stock game: its GameDef, record slot, state, item
        h["def"] = struct.unpack_from("<I", data, 4 * len(FIELDS))[0]
        h["slot"], h["flags"], h["stateTag"] = struct.unpack_from("<BBH", data, 4 * len(FIELDS) + 4)
        h["item"] = data[4 * len(FIELDS) + 8]
        if len(data) >= 4 * len(FIELDS) + 24:
            h["ramLoad"], h["ramStart"], h["ramEnd"] = struct.unpack_from("<3I", data, 4 * len(FIELDS) + 12)
    return h


def read_kcg(data):
    """A .kcg's game bytes (its header's end - base) and its fix-ups (a list of offsets; None for a
    file made before them, which can lie only where it was linked)."""
    h = header(data)
    if h is None or h["magic"] != A["KC_GAME_MAGIC"] or not 0 < h["end"] - h["base"] <= len(data):
        return bytes(data), None
    n = h["end"] - h["base"]
    game, rest = bytes(data[:n]), data[n:]
    magic = struct.unpack_from("<I", rest, 0)[0] if len(rest) >= 8 else 0
    if magic not in (A["KC_FIXUP_MAGIC"], A["KC_FIXUP_MAGIC32"]):
        return game, None
    wide = magic == A["KC_FIXUP_MAGIC32"]  # KCFY: 32-bit offsets, for a file over 64 KB
    count = struct.unpack_from("<I", rest, 4)[0]
    if len(rest) < 8 + (4 if wide else 2) * count:
        raise ValueError("its fix-ups are cut short")
    fix = list(struct.unpack_from("<%d%s" % (count, "I" if wide else "H"), rest, 8))
    if any((o & ~1) + 4 > n for o in fix) or fix != sorted(set(fix)):
        raise ValueError("its fix-ups point outside it")
    return game, fix


def write_kcg(game, fix):
    wide = len(game) > 0xFFFF or any(o > 0xFFFF for o in fix)  # KCFY: 32-bit offsets
    tail = (struct.pack("<II", A["KC_FIXUP_MAGIC32" if wide else "KC_FIXUP_MAGIC"], len(fix))
            + struct.pack("<%d%s" % (len(fix), "I" if wide else "H"), *fix))
    return bytes(game) + tail + b"\0" * (-len(tail) % 4)


def place(game, fix, at):
    """The game's bytes moved to address at (a multiple of KC_LIB_ALIGN): each fix-up word plus the
    distance. Without fix-ups only where it was linked."""
    base = header(game)["base"]
    d = at - base
    if d % A["KC_LIB_ALIGN"]:
        raise ValueError("%#x is not on a %#x boundary" % (at, A["KC_LIB_ALIGN"]))
    if d and fix is None:
        raise ValueError("made without fix-ups: it can lie only at %#x" % base)
    out = bytearray(game)
    for f in fix or []:  # an offset's bit 0: the word moves the other way (a call from the game into the fixed RAM)
        o = f & ~1
        struct.pack_into("<I", out, o, (struct.unpack_from("<I", out, o)[0] + (-d if f & 1 else d)) & 0xFFFFFFFF)
    return bytes(out)


def name_of(game):
    h = header(game)
    return game[h["name"] - h["base"]:].split(b"\0")[0].decode("ascii", "replace")


def problems(data, at=None):
    """What the system's valid() would refuse in the game's bytes lying at at (default: where its
    header says), as text (empty: it takes it)."""
    h = header(data)
    if h is None:
        return ["shorter than a header"]
    a = A
    if h["magic"] != a["KC_GAME_MAGIC"]:
        return ["no KC_GAME_MAGIC: not a game file"]
    base = h["base"] if at is None else at
    pool, ram = a["KC_POOL_BASE"], a["KC_GAME_RAM"]
    end = h["end"]

    def in_file(p):
        return base <= p < end

    out = []
    if h["format"] not in (1, 2):
        out.append(f"header format {h['format']}, not 1 or 2")
    stock = h["format"] == 2
    if not 1 <= h["api"] <= a["KC_API_VERSION"]:
        out.append(f"built for KC API version {h['api']}; this system has {a['KC_API_VERSION']}")
    if h["kind"] not in KINDS:
        out.append(f"kind {h['kind']}")
    if h["base"] != base:
        out.append(f"its header says {h['base']:#x}, it lies at {base:#x}")
    linked = at is None  # as linked (at KC_LINK_BASE, which a big game runs past the library from): only the size counts
    if base % a["KC_LIB_ALIGN"] or (not linked and not a["KC_LIB_BASE"] <= base < a["KC_LIB_END"]):
        out.append(f"at {base:#x}: not on a {a['KC_LIB_ALIGN']:#x} boundary of the library")
    if not base < end <= min(base + a["KC_GAME_MAX"], a["KC_LIB_END"] if not linked else 1 << 32):
        out.append(f"ends at {end:#x}: over {a['KC_GAME_MAX']} bytes, or past the library")
    if len(data) < end - base:
        out.append(f"the file is {len(data)} bytes, its header says {end - base}")
    if stock:  # a stock game: its own GameDef, no starting values, its variables in the pool and the keep area
        if "def" not in h or not in_file(h["def"]):
            out.append("its GameDef is outside the file")
        if h["dataLoad"] != end:
            out.append("a stock game has no starting values (dataLoad must be its end)")
        if "ramLoad" in h and h["ramEnd"] != h["ramStart"]:
            n = h["ramEnd"] - h["ramStart"]
            if not 0 < n <= a["KC_CODE_BYTES"] or h["ramStart"] != a["KC_CODE_BASE"]:
                out.append(f"its RAM code ({n} bytes at {h['ramStart']:#x}) is not in the code area ({a['KC_CODE_BYTES']} bytes)")
            if not base <= h["ramLoad"] or h["ramLoad"] + n > end:
                out.append("its RAM code lies outside the file")
        if h["dataLoad"] == end and "def" in h and in_file(h["def"]) and in_file(h["name"]):
            # the header's name must be the GameDef's (its third word): the menu shows the one, the library lists the other
            gn = struct.unpack_from("<I", data, h["def"] - base + 8)[0]
            if not in_file(gn) or data[gn - base:].split(b"\0")[0] != data[h["name"] - base:].split(b"\0")[0]:
                out.append("the header's name is not the GameDef's")
    else:
      if h["dataStart"] != pool or not h["dataStart"] <= h["dataEnd"] <= h["bssEnd"] <= pool + ram:
        out.append(f"variables {h['dataStart']:#x}..{h['bssEnd']:#x}: not inside the pool's {ram} bytes")
      if not base <= h["dataLoad"] <= end or h["dataLoad"] + (h["dataEnd"] - h["dataStart"]) > end:
        out.append("starting values outside the file")
      if h["initEnd"] < h["initStart"] or (h["initStart"] != h["initEnd"] and not in_file(h["initStart"])):
        out.append("constructors outside the file")
      for f in ("setup", "loop"):
        if not in_file(h[f]):
            out.append(f"{f}() at {h[f]:#x}: outside the file")
      if h["leave"] and not in_file(h["leave"]):
        out.append("leave() outside the file")
      if not pool <= h["score"] <= pool + ram - 2:
        out.append("score outside the pool")
      for f in ("icon", "intro", "win", "lose"):
        if h[f] and not in_file(h[f]):
            out.append(f"{f} outside the file")
    if in_file(h["name"]):
        s = data[h["name"] - base:h["name"] - base + 17].split(b"\0")[0]
        if not 1 <= len(s) <= 16 or not re.fullmatch(rb"[A-Z0-9 ]+", s):
            out.append(f"name {s!r}: 1 to 16 capitals, digits and spaces")
    else:
        out.append("no name in the file")
    return out


def text_at(data, base, p):
    if not p:
        return None
    return data[p - base:].split(b"\0")[0].decode("ascii", "replace")


def check(path):
    data = open(path, "rb").read()
    try:
        game, fix = read_kcg(data)
    except ValueError as e:
        print(f"{path}: {e}")
        return 1
    bad = problems(game)
    if not bad and fix is not None:
        # moved to the library's first and last places, it must still be a game there
        for at in (A["KC_LIB_BASE"], A["KC_LIB_END"] - -(-len(game) // A["KC_LIB_ALIGN"]) * A["KC_LIB_ALIGN"]):
            moved = place(game, fix, at)
            bad += [f"moved to {at:#x}: {b}" for b in problems(moved, at)]
    if bad:
        for b in bad:
            print(f"{path}: {b}")
        return 1
    h = header(game)
    base = h["base"]
    ram = h["bssEnd"] - h["dataStart"] if h["format"] == 1 else 0
    extras = [k for k in ("icon", "intro", "win", "lose", "leave") if h[k]] + (["stock slot %d" % h["slot"]] if h["format"] == 2 else [])
    print(f"{os.path.basename(path)}: {KINDS[h['kind']]} \"{text_at(game, base, h['name'])}\", "
          f"{h['end'] - base} bytes of flash (of {A['KC_GAME_MAX']}), {ram} of RAM (of {A['KC_GAME_RAM']}), "
          + (f"{len(fix)} fix-ups" if fix is not None else "no fix-ups (it lies only at %#x)" % base)
          + (f", with {' '.join(extras)}" if extras else ""))
    return 0


def fixups(linked_path, up_path, down_path, out_path):
    a, b, c = (open(p, "rb").read() for p in (linked_path, up_path, down_path))
    h = header(a)
    if h is None or h["magic"] != A["KC_GAME_MAGIC"] or h["base"] != A["KC_LINK_BASE"]:
        sys.exit(f"{linked_path}: no game header at {A['KC_LINK_BASE']:#x}")
    n = h["end"] - h["base"]
    if len(a) < n or len(b) != len(a) or len(c) != len(a):
        sys.exit(f"{linked_path}: the three links differ in length: the game's layout hangs on its address")
    a, b, c = a[:n], b[:n], c[:n]
    d_up = UP - A["KC_LINK_BASE"]
    fix = []
    p = 0
    while p < n:
        if a[p] == b[p]:
            p += 1
            continue
        # the low byte of a word moved by 4 KB never changes, its second always does: the word starts
        # one byte before the first that differs
        o = p - 1
        word = lambda d: struct.unpack_from("<I", d, o)[0]
        delta = (word(b) - word(a)) & 0xFFFFFFFF
        if o < 0 or o % 2 or o + 4 > n or delta not in (d_up, (-d_up) & 0xFFFFFFFF):
            sys.exit(f"{linked_path}: offset {p:#x} changes with the address but not as an address of the game "
                     f"(a reference relative to the code? build with -mcmodel=medlow)")
        fix.append(o if delta == d_up else o | 1)  # moved the other way: a call into the fixed RAM, relative to the code
        p = o + 4
    moved = place(a, fix, DOWN)
    if moved != c:
        i = next(i for i in range(n) if moved[i] != c[i])
        sys.exit(f"{linked_path}: the fix-ups don't move it to {DOWN:#x} as the linker does (first at {i:#x})")
    open(out_path, "wb").write(write_kcg(a, fix))
    return 0


def library(game_paths):
    """The game files one after another from KC_LIB_BASE, each moved to its place: [(address, bytes)]."""
    at, out = A["KC_LIB_BASE"], []
    for path in game_paths:
        game, fix = read_kcg(open(path, "rb").read())
        if fix is None:
            at = max(at, header(game)["base"])  # an old file: only where it was linked
        g = place(game, fix, at)
        bad = problems(g, at)
        if bad:
            sys.exit(f"{path}: " + "; ".join(bad))
        out.append((at, g))
        at += -(-len(g) // A["KC_LIB_ALIGN"]) * A["KC_LIB_ALIGN"]
    return out


def image(system_path, game_paths, out_path):
    system = open(system_path, "rb").read()
    base = A["KC_LIB_BASE"]
    if len(system) > base:
        sys.exit(f"{system_path}: {len(system)} bytes, past the library at {base:#x}")
    if len(system) < 0x4200 or struct.unpack_from("<I", system, 0x4120)[0] < 0x4000:
        sys.exit(f"{system_path}: no KC API table address at 0x4120 (build it with make KC_API=1)")
    out = bytearray(system)
    for at, g in library(game_paths):
        out += b"\xff" * (at - len(out))
        out += g + b"\xff" * (-len(g) % 256)
    open(out_path, "wb").write(out)
    print(f"{out_path}: the system ({len(system)} bytes) and {len(game_paths)} game file(s) from {base:#x}")
    return 0


UF2_MAGIC0, UF2_MAGIC1, UF2_MAGIC_END, UF2_FLAG_FAMILY = 0x0A324655, 0x9E5D5157, 0x0AB16F30, 0x2000


def uf2(system_path, game_paths, out_path):
    system = open(system_path, "rb").read()
    if len(system) % 512 or not system:
        sys.exit(f"{system_path}: not a UF2 file")
    blocks = [system[i:i + 512] for i in range(0, len(system), 512)]
    m0, m1, flags, addr, size, _, n, family = struct.unpack_from("<8I", blocks[0], 0)
    if m0 != UF2_MAGIC0 or m1 != UF2_MAGIC1 or not flags & UF2_FLAG_FAMILY or n != len(blocks):
        sys.exit(f"{system_path}: not a UF2 file of the games (kc_image.py uf2)")
    if max(struct.unpack_from("<I", b, 12)[0] for b in blocks) >= A["KC_LIB_BASE"]:
        sys.exit(f"{system_path}: the system reaches the library")
    pages = []
    for at, g in library(game_paths):
        g = g + b"\xff" * (-len(g) % 256)
        pages += [(at + i, g[i:i + 256]) for i in range(0, len(g), 256)]
    total = len(blocks) + len(pages)
    out = bytearray()
    for i, b in enumerate(blocks):  # the system's blocks, renumbered out of the new total
        b = bytearray(b)
        struct.pack_into("<2I", b, 20, i, total)
        out += b
    for j, (addr, chunk) in enumerate(pages):
        out += struct.pack("<8I", UF2_MAGIC0, UF2_MAGIC1, UF2_FLAG_FAMILY, addr, 256, len(blocks) + j, total, family)
        out += chunk + b"\x00" * (476 - 256) + struct.pack("<I", UF2_MAGIC_END)
    open(out_path, "wb").write(out)
    print(f"{out_path}: the system ({len(blocks)} blocks) and {len(game_paths)} game file(s) ({len(pages)}) "
          f"from {A['KC_LIB_BASE']:#x}")
    return 0


def main():
    args = sys.argv[1:]
    if args[:1] == ["check"] and len(args) >= 2:
        sys.exit(max(check(p) for p in args[1:]))
    if args[:1] == ["fixups"] and len(args) == 5:
        sys.exit(fixups(*args[1:]))
    if args[:1] == ["image"] and len(args) >= 4:
        sys.exit(image(args[1], args[2:-1], args[-1]))
    if args[:1] == ["uf2"] and len(args) >= 4:
        sys.exit(uf2(args[1], args[2:-1], args[-1]))
    sys.exit(__doc__)


if __name__ == "__main__":
    main()
