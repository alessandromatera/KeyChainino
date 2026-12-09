/*
 * updater.ld — the updater (updater.h) in RAM: one image from KCUPD_BASE
 * (its header first, then its entry, code, constants and data: what the
 * games copy), its zeroed state after it, then its USB buffers (not zeroed),
 * all below KCUPD_RAM_MAX; its stack from KCUPD_STACK_TOP down. No start-up
 * code (src/start.S isn't linked): main.cpp's _start sets the stack, updaterMain zeroes
 * .bss, and nothing else runs first (so no static constructors).
 */
OUTPUT_ARCH("riscv")
ENTRY(_start)

MEMORY
{
  RAM (rwx) : ORIGIN = 0x20000000, LENGTH = 0x3000  /* KCUPD_BASE to KCUPD_RAM_MAX */
}

SECTIONS
{
  .image :
  {
    KEEP(*(.upd_header))
    KEEP(*(.upd_start))
    *(.text .text.*)
    *(.highcode .highcode.*)
    *(.rodata .rodata.* .srodata .srodata.*)
    *(.data .data.* .sdata .sdata.*)
    . = ALIGN(4);
    _upd_image_end = .;
  } >RAM

  .ctors :
  {
    _upd_ctors = .;
    KEEP(*(.init_array .init_array.* .ctors .ctors.* .preinit_array))
    _upd_ctors_end = .;
  } >RAM
  ASSERT(_upd_ctors == _upd_ctors_end, "the updater has static constructors: nothing would run them")

  .bss (NOLOAD) :
  {
    . = ALIGN(4);
    _upd_bss_start = .;
    *(.bss .bss.* .sbss .sbss.* COMMON)
    . = ALIGN(4);
    _upd_bss_end = .;
  } >RAM

  .noinit (NOLOAD) :
  {
    . = ALIGN(4);
    *(.noinit .noinit.*)
    . = ALIGN(4);
    _upd_ram_end = .;
  } >RAM

  /DISCARD/ : { *(.eh_frame .eh_frame_hdr .note .note.* .comment) }

  ASSERT(ADDR(.image) == 0x20000000 && kc_upd_header == 0x20000000, "the header first, at KCUPD_BASE")
  ASSERT(_upd_ram_end <= 0x20003000, "the updater must end below KCUPD_RAM_MAX (updater.h)")
}
