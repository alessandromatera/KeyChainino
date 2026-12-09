#!/usr/bin/env python3
"""boot_ld.py — the linker scripts of the bootloader layout
(src/kcboot.h), made from src/ch592.ld (the games from 0, BOOT=0, link with
that one as it is).

  boot_ld.py boot IN OUT   the bootloader: the flash's first 16 KB, and a
                           section .drive in RAM, loaded from flash, that
                           the bootloader copies itself when its drive opens
                           (the drive's code: USB, mass storage, the disk,
                           the writer, the pictures and the drive's loop,
                           each function marked DRIVE, boot/ram.h, or
                           USBDEV_FAST/USBDEV_CODE, src/usbdev.h: by
                           attribute, as LTO loses the object files' names;
                           code runs about eight times faster from RAM, and
                           every start-up of the games pays nothing)
  boot_ld.py app-kc IN OUT the same with the KC API (make KC_API=1,
                           src/kcabi.h): the table's address at 0x4120
                           (section .kc_api), the game pool at the start of
                           the RAM (section .bss.kc_pool), and the games
                           ending below the library of game files (0x50000)
  boot_ld.py app IN OUT    the games: from 0x4000, the rest of the 448 KB,
                           with the image header (section .kc_header) at
                           0x4100, right after the vector table; and in
                           front of them, at 0x0000, the bootloader's own
                           binary (section .kcboot, src/kcboot_blob.S),
                           padded with 0xFF to 16 KB, so the games' ELF,
                           .bin and .hex hold the whole flash from 0 (the
                           image the ROM path writes: it erases from 0)

Each change is checked: if src/ch592.ld ever loses a line this inserts
before, this stops instead of writing a script that links somewhere else.
"""
import sys

FLASH_LINE = "FLASH (rx) : ORIGIN = 0x00000000, LENGTH = 448K"
LAYOUT = {
    "boot": "FLASH (rx) : ORIGIN = 0x00000000, LENGTH = 16K",
    "app": "BOOT (rx) : ORIGIN = 0x00000000, LENGTH = 16K\n"
           "  FLASH (rx) : ORIGIN = 0x00004000, LENGTH = 432K",
}
LAYOUT["app-kc"] = LAYOUT["app"]
BEFORE_INIT = "  .init :\n"
BLOB = """  .kcboot :
  {
   KEEP(*(.kcboot))
   ASSERT(. > 0x400, "no bootloader in .kcboot (src/kcboot_blob.S)");
   . = 0x4000;
  } >BOOT =0xFF
  ASSERT(LOADADDR(.kcboot) == 0 && SIZEOF(.kcboot) == 0x4000,
         "the bootloader must fill 0x0000-0x3FFF in front of the games")
"""
BEFORE_BSS = "  .bss :\n"
# The games end on a 256-byte boundary, padded with 0xFF in the ELF itself: the
# header's length and sum cover the padded image, and on the chip a byte left
# unwritten reads as erased CodeFlash, which isn't 0xFF.
# The image's last word is the end word (src/kcboot.h), section .kc_end:
# 0xFFFFFFFF here, filled in after the link (tools/kc_image.py header), so the
# pad stops 4 bytes short of the boundary (from the absolute address: inside
# a section a bare `.` counts from the section's start, and ld then put the
# end word far off). The one BYTE
# gives the pad section contents (without it the section would be NOBITS,
# left out of the .bin).
PAD = """  .kc_pad :
  {
   BYTE(0xFF)
   . = ALIGN(ABSOLUTE(.) + 4, 256) - 4;
  } >FLASH AT>FLASH =0xFF
  .kc_end :
  {
   LONG(0xFFFFFFFF)
  } >FLASH AT>FLASH
  ASSERT(LOADADDR(.kc_end) % 256 == 252 && SIZEOF(.kc_end) == 4,
         "the end word (src/kcboot.h) must be the last word of a 256-byte page")
"""
AFTER_INIT = "  .highcode :\n"
HEADER = """  .kc_header ORIGIN(FLASH) + 0x100 :
  {
   KEEP(*(.kc_header))
  } >FLASH
  ASSERT(SIZEOF(.kc_header) == 32 && LOADADDR(.kc_header) == ORIGIN(FLASH) + 0x100,
         "the games' image header (src/kcboot.h) must be 32 bytes at 0x4100")
"""

# The KC API: its numbers read from src/kcabi.h (as tools/kc_game.py reads them), so the system's
# layout and a game file's (studio/api/kc_game.ld.in) can't part.
def kc_numbers():
    import os
    import re
    text = open(os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "src", "kcabi.h")).read()
    return {k: int(v, 0) for k, v in re.findall(r"#define (KC_\w+) KC_N\((0x[0-9A-Fa-f]+|\d+)\)", text)}


KC_API = """  .kc_api ORIGIN(FLASH) + 0x120 :
  {
   KEEP(*(.kc_api))
  } >FLASH
  ASSERT(SIZEOF(.kc_api) == 4 && LOADADDR(.kc_api) == %(KC_API_PTR)#x,
         "the KC API's table address (src/kcabi.h, KC_API_PTR) must be the word right after the header")
  .kc_pool (NOLOAD) :
  {
   KEEP(*(.bss.kc_pool))
  } >RAM
  ASSERT(ADDR(.kc_pool) == %(KC_POOL_BASE)#x && SIZEOF(.kc_pool) == %(KC_POOL_BYTES)d,
         "the game pool (src/kcabi.h, KC_POOL_BASE, KC_POOL_BYTES) must open the RAM")
  .kc_shared (NOLOAD) :
  {
   kc_shared_start = .;
   KEEP(*(.bss.kc_shared.fb))
   . = kc_shared_start + %(KC_SHARED_SCORE)d;
   KEEP(*(.bss.kc_shared.score))
   . = kc_shared_start + %(KC_SHARED_KEEPAWAKE)d;
   KEEP(*(.bss.kc_shared.keepawake))
   . = kc_shared_start + %(KC_SHARED_ONLEAVE)d;
   KEEP(*(.bss.kc_shared.onleave))
   . = kc_shared_start + %(KC_SHARED_TWODRAW)d;
   KEEP(*(.bss.kc_shared.twodraw))
   . = kc_shared_start + %(KC_SHARED_BYTES)d;
  } >RAM
  ASSERT(ADDR(.kc_shared) == %(KC_SHARED_BASE)#x && SIZEOF(.kc_shared) == %(KC_SHARED_BYTES)d,
         "the stock games' shared variables (src/kcabi.h, KC_SHARED_*) must follow the pool")
  .kc_keep (NOLOAD) :
  {
   kc_keep_start = .;
   KEEP(*(.bss.kc_keep))
   . = kc_keep_start + %(KC_KEEP_BYTES)d;
  } >RAM
  ASSERT(ADDR(.kc_keep) == %(KC_KEEP_BASE)#x && SIZEOF(.kc_keep) == %(KC_KEEP_BYTES)d,
         "the stock games' keep area (src/kcabi.h, KC_KEEP_*) must follow the shared variables")
  .kc_code (NOLOAD) :
  {
   . = . + %(KC_CODE_BYTES)d;
  } >RAM
  ASSERT(ADDR(.kc_code) == %(KC_CODE_BASE)#x,
         "the stock games' code area (src/kcabi.h, KC_CODE_*) must follow the keep area")
"""
KC_SLOT = """  ASSERT(LOADADDR(.kc_end) + 4 <= %(KC_LIB_BASE)#x,
         "the games must end below the library (src/kcabi.h, KC_LIB_BASE)")
"""

BEFORE_TEXT = "  .text :\n"
DRIVE = """  .drive :
  {
   . = ALIGN(4);
   PROVIDE(_drive_vma_start = .);
   *(.drive)
   . = ALIGN(4);
   PROVIDE(_drive_vma_end = .);
  } >RAM AT>FLASH
  PROVIDE(_drive_lma = LOADADDR(.drive));
  ASSERT(LOADADDR(.drive) % 4 == 0, "the bootloader copies .drive a word at a time")
"""


def main():
    if len(sys.argv) != 4 or sys.argv[1] not in LAYOUT:
        sys.exit(__doc__)
    kind, src, dst = sys.argv[1:]
    text = open(src).read()
    if text.count(FLASH_LINE) != 1:
        sys.exit(f"boot_ld.py: {src} has no single '{FLASH_LINE}'")
    text = text.replace(FLASH_LINE, LAYOUT[kind])
    if kind == "boot":
        if text.count(BEFORE_TEXT) != 1:
            sys.exit(f"boot_ld.py: {src} has no single '{BEFORE_TEXT.strip()}'")
        text = text.replace(BEFORE_TEXT, DRIVE + BEFORE_TEXT)
    if kind in ("app", "app-kc"):
        if text.count(AFTER_INIT) != 1:
            sys.exit(f"boot_ld.py: {src} has no single '{AFTER_INIT.strip()}' after .init")
        kc = kc_numbers() if kind == "app-kc" else {}
        text = text.replace(AFTER_INIT, HEADER + (KC_API % kc if kc else "") + AFTER_INIT)
        if text.count(BEFORE_INIT) != 1:
            sys.exit(f"boot_ld.py: {src} has no single '{BEFORE_INIT.strip()}'")
        text = text.replace(BEFORE_INIT, BLOB + BEFORE_INIT)
        if text.count(BEFORE_BSS) != 1:
            sys.exit(f"boot_ld.py: {src} has no single '{BEFORE_BSS.strip()}'")
        text = text.replace(BEFORE_BSS, PAD + (KC_SLOT % kc if kc else "") + BEFORE_BSS)
    open(dst, "w").write(text)


if __name__ == "__main__":
    main()
