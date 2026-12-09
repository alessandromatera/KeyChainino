#!/usr/bin/env python3
"""pictures_drop.py — the Pictures firmware's .uf2 with drawings inside, for the drive (pictures/pictures.h, "The drop").

  pictures_drop.py IN.uf2 OUT.uf2 [--draw FILE ...] [--choice ID,ID,...] [--volume 0|1|2] [--id HEX]

IN.uf2 is the Pictures firmware's (make PICTURES=1: build/pictures/kcusb.uf2, or build/pictures/); OUT.uf2 is
it with the drop's two blocks after it, at PIC_DROP_ADDR. Each --draw FILE is one drawing, 12 lines of 12
characters ('#' lit, '.' dark), the first given shown first (at most 24). --choice: the built-ins shown (their ids
in pictures/art/uids.json); left out, the board keeps its own. --volume: 0 off, 1 low (the default), 2 high. --id:
the drop's id (not 0); left out, a random one, so every file is taken once by the board it goes on. The drawing
board makes the same file in the browser (step 10b.3). One-shot: writes, exits.
"""
import argparse
import json
import os
import secrets
import struct
import sys

HERE = os.path.dirname(os.path.abspath(__file__))
UIDS = os.path.join(HERE, "..", "pictures", "art", "uids.json")

UF2_MAGIC0, UF2_MAGIC1, UF2_MAGIC_END, UF2_FLAG_FAMILY = 0x0A324655, 0x9E5D5157, 0x0AB16F30, 0x2000
PIC_DROP_ADDR = 0x20000
PIC_DROP_MAGIC = 0x4450434B  # "KCPD"
PIC_FORMAT = 1
PIC_DRAWS_MAX = 24
PIC_DROP_CHOICE = 0x01


def fnv1a(b):
    h = 2166136261
    for v in b:
        h = ((h ^ v) * 16777619) & 0xFFFFFFFF
    return h


def read_drawing(path):
    rows = [r.strip() for r in open(path).read().strip().splitlines()]
    if len(rows) != 12 or any(len(r) != 12 or set(r) - set("#.") for r in rows):
        sys.exit(f"{path}: a drawing is 12 lines of 12 characters, '#' or '.'")
    b = bytearray(18)
    for y, r in enumerate(rows):
        for x, c in enumerate(r):
            if c == "#":
                i = y * 12 + x
                b[i >> 3] |= 1 << (i & 7)
    return bytes(b)


def drop(draws, choice, volume, ident):
    b = bytearray(512)
    struct.pack_into("<IBBBBI", b, 0, PIC_DROP_MAGIC, PIC_FORMAT, len(draws), volume,
                     PIC_DROP_CHOICE if choice is not None else 0, ident)
    if choice is not None:
        b[12:44] = choice
    for i, d in enumerate(draws):
        b[44 + 18 * i:62 + 18 * i] = d
    struct.pack_into("<I", b, 508, fnv1a(b[:508]))
    return bytes(b)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("inp")
    ap.add_argument("out")
    ap.add_argument("--draw", action="append", default=[])
    ap.add_argument("--choice")
    ap.add_argument("--volume", type=int, default=1, choices=[0, 1, 2])
    ap.add_argument("--id")
    a = ap.parse_args()

    if len(a.draw) > PIC_DRAWS_MAX:
        sys.exit(f"at most {PIC_DRAWS_MAX} drawings")
    draws = [read_drawing(p) for p in a.draw]
    choice = None
    if a.choice is not None:
        uids = json.load(open(UIDS))
        choice = bytearray(32)
        for name in filter(None, a.choice.split(",")):
            if name not in uids:
                sys.exit(f"--choice: no picture {name} (pictures/art/uids.json)")
            choice[uids[name] >> 3] |= 1 << (uids[name] & 7)
    ident = int(a.id, 16) if a.id else 0
    while not ident:
        ident = secrets.randbits(32)
    if not 0 < ident <= 0xFFFFFFFF:
        sys.exit("--id: 1..FFFFFFFF")
    block = drop(draws, choice, a.volume, ident)

    data = open(a.inp, "rb").read()
    if not data or len(data) % 512:
        sys.exit(f"{a.inp}: not a UF2 file")
    blocks = [bytearray(data[i:i + 512]) for i in range(0, len(data), 512)]
    m0, m1, flags, _, _, _, n, family = struct.unpack_from("<8I", blocks[0], 0)
    if m0 != UF2_MAGIC0 or m1 != UF2_MAGIC1 or not flags & UF2_FLAG_FAMILY or n != len(blocks):
        sys.exit(f"{a.inp}: not a UF2 file of the board (kc_image.py uf2)")
    addrs = [struct.unpack_from("<I", b, 12)[0] for b in blocks]
    if max(addrs) >= PIC_DROP_ADDR:
        sys.exit(f"{a.inp}: already reaches {PIC_DROP_ADDR:#x} (a drop in it already, or not the Pictures firmware)")
    total = len(blocks) + 2
    out = bytearray()
    for i, b in enumerate(blocks):
        struct.pack_into("<2I", b, 20, i, total)
        out += b
    for j in range(2):
        out += struct.pack("<8I", UF2_MAGIC0, UF2_MAGIC1, UF2_FLAG_FAMILY, PIC_DROP_ADDR + 256 * j, 256,
                           len(blocks) + j, total, family)
        out += block[256 * j:256 * (j + 1)] + b"\x00" * (476 - 256) + struct.pack("<I", UF2_MAGIC_END)
    open(a.out, "wb").write(out)
    print(f"{a.out}: the Pictures firmware ({len(blocks)} blocks) and a drop of {len(draws)} drawing(s), "
          f"id {ident:08X}, at {PIC_DROP_ADDR:#x}")


if __name__ == "__main__":
    main()
