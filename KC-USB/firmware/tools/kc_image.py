#!/usr/bin/env python3
"""kc_image.py — the games' images for our bootloader (the layout and the
header are in src/kcboot.h, which this follows word for word).

A BOOT=1 build (the default since 2026-11-24) links the bootloader's binary in
front of the games (section .kcboot at 0, tools/boot_ld.py), so its ELF and
.bin are the whole flash from address 0: the image for the ROM path
(wch_flash.py, the factory and uploader pages, the simulator).

  kc_image.py header RAW.bin HEADER.bin END.bin
      RAW.bin: objcopy -O binary of the linked ELF (bootloader + games from 0,
      the header still unsealed). Writes the 32-byte header with the length
      (the games padded to 256 bytes), the sum and the commit word filled in,
      and the 4-byte end word (the image's last word, section .kc_end, ~sum
      like the commit); the Makefile puts both back into the ELF (objcopy
      --update-section), and the .bin made from that is the sealed full
      image, committed, as the drive leaves the flash after an upload.
  kc_image.py uf2 FULL.bin OUT.uf2
      The games (from 0x4000) as UF2 blocks of 256 bytes, for the family the
      header names, the commit word erased (the drive writes it, last, once
      every block has checked out): the file dropped on the KC-USB drive.
  kc_image.py check FILE
      A full image from 0, the games from 0x4000 or a .uf2: the header, and
      whether the sum, the end word and the commit check out.
  kc_image.py updater KCUPD.bin
      The firmware update's updater (updater/updater.h), as the games will
      copy it to RAM: its header (magic, entry, sizes, USB buffers) where
      they read it, all of it below KCUPD_RAM_MAX. The Makefile runs it
      after the updater's link.

The end word is why a ROM-path upload (written in order from 0, the commit
already in) cut short never starts: src/kcboot.h.
"""
import os
import struct
import sys

APP_BASE = 0x4000
APP_END = 0x70000
BOOT_SIZE = 0x4000
HEADER_OFF = 0x100  # from APP_BASE
PAGE = 256
MAGIC = 0x3150414B  # "KAP1"
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
from kc_boards import BOARDS as FAMILIES  # noqa: E402  (UF2 family -> the board's name)
SUM_WORD = HEADER_OFF // 4 + 4
COMMIT_WORD = HEADER_OFF // 4 + 5
UF2_MAGIC0, UF2_MAGIC1, UF2_MAGIC_END = 0x0A324655, 0x9E5D5157, 0x0AB16F30
UF2_FLAG_FAMILY = 0x00002000


def die(msg):
    sys.exit(f"kc_image.py: {msg}")


def pad(data, to):
    return data + b"\xff" * (-len(data) % to)


def image_sum(image):
    """kcImageSum() of src/kcboot.h: sum of word * (2i + 1), from the length in
    words; the header's sum and commit words and the last word (the end
    word) count as 0."""
    n = len(image) // 4
    words = struct.unpack("<%dI" % n, image[: n * 4])
    s = n
    for i, w in enumerate(words):
        if i != SUM_WORD and i != COMMIT_WORD and i != n - 1:
            s = (s + w * (2 * i + 1)) & 0xFFFFFFFF
    return s


def end_word(image):
    return struct.unpack_from("<I", image, len(image) - 4)[0]


def header_of(image):
    if len(image) < HEADER_OFF + 32:
        die("too short to hold the header at 0x4100")
    return list(struct.unpack_from("<8I", image, HEADER_OFF))


def check_header(h, image_len=None):
    magic, family, base, length = h[:4]
    if magic != MAGIC:
        die(f"no image header at 0x4100 (magic {magic:#010x}): not a BOOT=1 build?")
    if family not in FAMILIES:
        die(f"unknown family {family:#010x}")
    if base != APP_BASE:
        die(f"linked at {base:#x}, not {APP_BASE:#x}")
    if image_len is not None and length != image_len:
        die(f"the header says {length} bytes, the image is {image_len}")
    if length % PAGE or length > APP_END - APP_BASE:
        die(f"length {length} doesn't fit the games' area")


def games_of(data):
    """The games' part of a full image from 0 (the bootloader in front)."""
    if len(data) <= BOOT_SIZE + HEADER_OFF + 32:
        die(f"{len(data)} bytes: not a full image (bootloader + games from 0)")
    if struct.unpack_from("<I", data, BOOT_SIZE + HEADER_OFF)[0] != MAGIC:
        die("no image header at 0x4100: not a BOOT=1 build?")
    if data[:4] == b"\xff" * 4:
        die("nothing at address 0: no bootloader in front of the games")
    return data[BOOT_SIZE:]


def with_header(image, h):
    return image[:HEADER_OFF] + struct.pack("<8I", *h) + image[HEADER_OFF + 32 :]


def seal_header(raw):
    """-> (the header's 32 bytes, the end word's 4)."""
    games = games_of(raw)
    if len(games) % PAGE or end_word(games) != 0xFFFFFFFF:
        die("the games don't end with room for the end word (section .kc_end, tools/boot_ld.py)")
    image = games
    if len(image) > APP_END - APP_BASE:
        die(f"{len(image)} bytes: over the games' 432 KB")
    h = header_of(image)
    h[3] = len(image)
    h[4] = 0
    h[5] = 0xFFFFFFFF
    h[4] = image_sum(with_header(image, h))
    h[5] = (~h[4]) & 0xFFFFFFFF
    check_header(h, len(image))
    return struct.pack("<8I", *h), struct.pack("<I", h[5])


def sealed(full):
    """The games as the drive will hold them: padded, checked, committed."""
    image = pad(games_of(full), PAGE)
    h = header_of(image)
    check_header(h, len(image))
    if h[4] != image_sum(image):
        die("the sum doesn't match the image: not sealed (kc_image.py header)?")
    if h[5] != (~h[4]) & 0xFFFFFFFF:
        die("the commit word isn't written: not sealed (kc_image.py header)?")
    if end_word(image) != h[5]:
        die("the end word isn't written: not sealed (kc_image.py header)?")
    return image, h


def to_uf2(full):
    image, h = sealed(full)
    h[5] = 0xFFFFFFFF  # the drive writes the commit itself
    image = with_header(image, h)
    family = h[1]
    n = len(image) // PAGE
    out = bytearray()
    for i in range(n):
        chunk = image[i * PAGE : (i + 1) * PAGE]
        out += struct.pack("<8I", UF2_MAGIC0, UF2_MAGIC1, UF2_FLAG_FAMILY, APP_BASE + i * PAGE, PAGE, i, n, family)
        out += chunk + b"\x00" * (476 - PAGE) + struct.pack("<I", UF2_MAGIC_END)
    return bytes(out)


def from_uf2(data):
    """The image a .uf2 writes into the games' area, and its family."""
    blocks = {}
    family = None
    for off in range(0, len(data) - 511, 512):
        b = data[off : off + 512]
        m0, m1, flags, addr, size, no, n, fam = struct.unpack_from("<8I", b)
        if m0 != UF2_MAGIC0 or m1 != UF2_MAGIC1 or struct.unpack_from("<I", b, 508)[0] != UF2_MAGIC_END:
            continue
        if not flags & UF2_FLAG_FAMILY:
            die("a block without a family")
        family = fam if family is None else family
        if fam != family or size != PAGE or addr % PAGE or not APP_BASE <= addr < APP_END:
            die(f"block {no}: family {fam:#x}, {size} bytes at {addr:#x}: the drive would refuse it")
        blocks[addr] = b[32 : 32 + PAGE]
    if not blocks:
        die("no UF2 blocks")
    top = max(blocks) + PAGE
    image = bytearray(b"\xff" * (top - APP_BASE))
    for addr, chunk in blocks.items():
        image[addr - APP_BASE : addr - APP_BASE + PAGE] = chunk
    return bytes(image), family


def check(path):
    data = open(path, "rb").read()
    if path.endswith(".uf2"):
        image, _ = from_uf2(data)
        kind = "uf2"
    elif len(data) > BOOT_SIZE + HEADER_OFF and struct.unpack_from("<I", data, BOOT_SIZE + HEADER_OFF)[0] == MAGIC:
        image, kind = data[BOOT_SIZE:], "full image from 0"
    else:
        image, kind = data, "games from 0x4000"
    image = pad(image, PAGE)
    h = header_of(image)
    check_header(h)
    image = image[: h[3]]
    ok = h[4] == image_sum(image)
    end_ok = len(image) == h[3] and end_word(image) == (~h[4]) & 0xFFFFFFFF
    committed = h[5] == (~h[4]) & 0xFFFFFFFF
    print(f"{path}: {kind}, {FAMILIES[h[1]]}, {h[3]} bytes, sum {h[4]:#010x} {'ok' if ok else 'WRONG'}, "
          f"end word {'ok' if end_ok else 'WRONG'}, "
          f"commit {'written' if committed else 'erased' if h[5] == 0xFFFFFFFF else f'{h[5]:#010x} WRONG'}")
    if not ok or not end_ok:
        sys.exit(1)


UPD_BASE = 0x20000000
UPD_RAM_MAX = 0x20003000
UPD_STACK_TOP = 0x200067C0
UPD_MAGIC = 0x3150554B  # "KUP1"


def check_updater(path):
    data = open(path, "rb").read()
    if len(data) < 64 or len(data) % 4:
        die(f"{path}: {len(data)} bytes: not the updater")
    magic, entry, image_end, ram_end, ep0, ep2 = struct.unpack_from("<6I", data)
    if magic != UPD_MAGIC:
        die(f"{path}: no updater header (magic {magic:#010x})")
    if image_end - UPD_BASE != len(data):
        die(f"{path}: the header says {image_end - UPD_BASE} bytes to copy, the file is {len(data)}")
    if not UPD_BASE + 32 <= entry < image_end:
        die(f"{path}: entry {entry:#x} outside the image")
    if not image_end <= ep0 and ep0 + 12 <= ram_end and image_end <= ep2 and ep2 + 64 <= ram_end:
        die(f"{path}: the USB buffers ({ep0:#x}, {ep2:#x}) must lie past the copied bytes, before {ram_end:#x}")
    if ep0 % 4 or ep2 % 4 or not (ep0 + 12 <= ep2 or ep2 + 64 <= ep0):
        die(f"{path}: the USB buffers ({ep0:#x}, {ep2:#x}) misaligned or overlapping")
    if ram_end > UPD_RAM_MAX:
        die(f"{path}: it uses RAM to {ram_end:#x}, past KCUPD_RAM_MAX {UPD_RAM_MAX:#x}")
    print(f"{path}: updater, {len(data)} bytes copied, RAM to {ram_end:#x}, entry {entry:#x}, "
          f"USB buffers {ep0:#x} {ep2:#x}, stack from {UPD_STACK_TOP:#x}")


def main():
    a = sys.argv[1:]
    if a[:1] == ["header"] and len(a) == 4:
        header, end = seal_header(open(a[1], "rb").read())
        open(a[2], "wb").write(header)
        open(a[3], "wb").write(end)
    elif a[:1] == ["uf2"] and len(a) == 3:
        open(a[2], "wb").write(to_uf2(open(a[1], "rb").read()))
    elif a[:1] == ["check"] and len(a) == 2:
        check(a[1])
    elif a[:1] == ["updater"] and len(a) == 2:
        check_updater(a[1])
    else:
        sys.exit(__doc__)


if __name__ == "__main__":
    main()
