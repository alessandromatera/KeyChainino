#!/usr/bin/env python3
"""elf_merge.py — the system's ELF with the stock games in it.

  elf_merge.py SYSTEM.elf STOCK_DIR OUT.elf

The stock image is the system and the stock games (STOCK_DIR/stock.list: the .kcg files, each placed from
KC_LIB_BASE in the menu's order, as tools/kc_game.py image does). OUT.elf carries every segment of the system's ELF
and one more for each game (its bytes where they lie, fix-ups applied), and the symbols of both: the game's from its
own ELF (STOCK_DIR/<NAME>.elf, linked at KC_LINK_BASE) moved to where the game lies, never over a system symbol of the
same name. For the simulator and its tools, which find `GAME_SNAKE`, `_ZN6engine4poolE` and the rest in one symbol
table, and for nm. Not a program to link or debug with: no sections but the symbols'. One-shot.
"""
import os
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import kc_game  # noqa: E402

A = kc_game.A


def read_elf(path):
    d = open(path, "rb").read()
    if d[:4] != b"\x7fELF" or d[4] != 1 or d[5] != 1:
        sys.exit(f"{path}: not a 32-bit little-endian ELF")
    entry = struct.unpack_from("<I", d, 24)[0]
    phoff, shoff = struct.unpack_from("<II", d, 28)
    phentsize, phnum, shentsize, shnum = struct.unpack_from("<HHHH", d, 42)
    segs = []
    for i in range(phnum):
        t, off, va, pa, fs, ms, fl, al = struct.unpack_from("<8I", d, phoff + i * phentsize)
        if t == 1:
            segs.append(dict(va=va, pa=pa, fs=fs, ms=ms, fl=fl, al=al, data=d[off:off + fs]))
    syms = []
    for i in range(shnum):
        o = shoff + i * shentsize
        typ = struct.unpack_from("<I", d, o + 4)[0]
        if typ != 2:
            continue
        off, size, link = struct.unpack_from("<III", d, o + 16)
        stroff = struct.unpack_from("<I", d, shoff + link * shentsize + 16)[0]
        for s in range(off + 16, off + size, 16):  # (entry 0 is the null symbol)
            no, val, sz, info, other, shn = struct.unpack_from("<IIIBBH", d, s)
            e = stroff + no
            name = d[e:d.index(b"\0", e)].decode("ascii", "replace")
            if name:
                syms.append((name, val, sz, info))
    return entry, segs, syms


def main():
    if len(sys.argv) != 4:
        sys.exit(__doc__)
    system, stock_dir, out = sys.argv[1:]
    entry, segs, syms = read_elf(system)
    seen = {s[0] for s in syms}
    # each line's name, beside the list (stock_games.py; a list from before 2026-11-26 holds absolute paths)
    paths = [os.path.join(stock_dir, os.path.basename(p.strip())) for p in open(os.path.join(stock_dir, "stock.list")) if p.strip()]
    for (at, game), path in zip(kc_game.library(paths), paths):
        segs.append(dict(va=at, pa=at, fs=len(game), ms=len(game), fl=5, al=4, data=game))
        elf = path[:-4] + ".elf"
        _, _, gsyms = read_elf(elf)
        d = at - A["KC_LINK_BASE"]
        for name, val, sz, info in gsyms:
            if name in seen or name.startswith(("__kcthunk_", "kc_ld_", "$")):
                continue
            if A["KC_LINK_BASE"] <= val < A["KC_LINK_BASE"] + A["KC_GAME_MAX"]:
                val += d  # code and constants move; the pool's, the shared and the keep area's addresses don't
            seen.add(name)
            syms.append((name, val, sz, info))
    strtab = b"\0"
    symtab = b"\0" * 16
    for name, val, sz, info in syms:
        symtab += struct.pack("<IIIBBH", len(strtab), val, sz, info, 0, 0xFFF1)
        strtab += name.encode() + b"\0"
    shstr = b"\0.symtab\0.strtab\0.shstrtab\0"
    phnum = len(segs)
    off = 52 + 32 * phnum
    body = bytearray()
    ph = bytearray()
    for s in segs:
        ph += struct.pack("<8I", 1, off + len(body), s["va"], s["pa"], len(s["data"]), s["ms"], s["fl"], s["al"])
        body += s["data"]
        body += b"\0" * (-len(body) % 4)
    sym_off = off + len(body)
    body += symtab
    str_off = off + len(body)
    body += strtab
    shs_off = off + len(body)
    body += shstr
    body += b"\0" * (-len(body) % 4)
    sh_off = off + len(body)
    sh = struct.pack("<10I", *([0] * 10))
    sh += struct.pack("<10I", 1, 2, 0, 0, sym_off, len(symtab), 2, 1, 4, 16)
    sh += struct.pack("<10I", 9, 3, 0, 0, str_off, len(strtab), 0, 0, 1, 0)
    sh += struct.pack("<10I", 17, 3, 0, 0, shs_off, len(shstr), 0, 0, 1, 0)
    ehdr = (b"\x7fELF" + bytes([1, 1, 1, 0]) + b"\0" * 8 +
            struct.pack("<HHIIIIIHHHHHH", 2, 243, 1, entry, 52, sh_off, 0, 52, 32, phnum, 40, 4, 3))
    open(out, "wb").write(ehdr + bytes(ph) + bytes(body) + sh)
    print(f"{out}: the system's {len(segs) - len(paths)} segment(s), {len(paths)} game(s), {len(syms)} symbols")


if __name__ == "__main__":
    main()
