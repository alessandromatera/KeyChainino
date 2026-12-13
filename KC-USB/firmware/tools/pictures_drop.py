#!/usr/bin/env python3
"""pictures_drop.py — the Pictures firmware's .uf2 with drawings inside, for the drive (pictures/pictures.h, "The drop").

  pictures_drop.py IN.uf2 OUT.uf2 [--draw FILE | --text WORDS ...] [--choice ID,ID,...] [--volume 0|1|2] [--id HEX]

IN.uf2 is the Pictures firmware's (make PICTURES=1: build/pictures/kcusb.uf2, or build/pictures/); OUT.uf2 is
it with the drop's two blocks after it, at PIC_DROP_ADDR. Each --draw FILE is one drawing, 12 lines of 12
characters ('#' lit, '.' dark), the first given shown first (at most 24). Each --text WORDS is a text card among
them, in the order given: up to 18 characters, ASCII 0x21..0x7E and spaces (and \u2665 for the heart), scrolling
round and round on the board (pictures/marquee.h). --choice: the built-ins shown (their ids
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
PIC_TEXT_MAX = 18
PIC_DROP_TEXTS = 476  # PicDrop texts: bit i = draws[i] is a text card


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


def read_text(words):
    codes = [0x7F if c == "\u2665" else ord(c) for c in words]
    if not codes or len(codes) > PIC_TEXT_MAX or codes[0] <= 0x20 or any(c < 0x20 or c > 0x7F for c in codes):
        sys.exit(f"--text {words!r}: 1 to {PIC_TEXT_MAX} characters of the font, the first not a space")
    return bytes(codes) + bytes(PIC_TEXT_MAX - len(codes)), True


def drop(draws, choice, volume, ident):
    """draws: [(18 bytes, is a text card)], the first shown first"""
    b = bytearray(512)
    struct.pack_into("<IBBBBI", b, 0, PIC_DROP_MAGIC, PIC_FORMAT, len(draws), volume,
                     PIC_DROP_CHOICE if choice is not None else 0, ident)
    if choice is not None:
        b[12:44] = choice
    for i, (d, card) in enumerate(draws):
        b[44 + 18 * i:62 + 18 * i] = d
        if card:
            b[PIC_DROP_TEXTS + (i >> 3)] |= 1 << (i & 7)
    struct.pack_into("<I", b, 508, fnv1a(b[:508]))
    return bytes(b)


def main():
    ap = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("inp")
    ap.add_argument("out")
    ap.add_argument("--draw", dest="items", action="append", default=[], type=lambda p: ("draw", p))
    ap.add_argument("--text", dest="items", action="append", type=lambda t: ("text", t))
    ap.add_argument("--choice")
    ap.add_argument("--volume", type=int, default=1, choices=[0, 1, 2])
    ap.add_argument("--id")
    a = ap.parse_args()

    if len(a.items) > PIC_DRAWS_MAX:
        sys.exit(f"at most {PIC_DRAWS_MAX} drawings and text cards")
    draws = [(read_drawing(v), False) if k == "draw" else read_text(v) for k, v in a.items]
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
