/*
 * ch592.ld — where the firmware goes in the CH592's flash and RAM: the games built from 0 (BOOT=0, the
 * test builds, the photo firmware) link with this script as it is; tools/boot_ld.py makes the bootloader's
 * script (the first 16 KB) and the games' behind it (from 0x4000, the image header, the KC API's RAM areas)
 * from it, inserting their sections before the lines it names: `  .init :`, `  .highcode :`, `  .text :`
 * and `  .bss :`, and replacing the FLASH line.
 *
 * Flash: the vector table first (the chip starts at 0, a jump over the table), then the code and constants.
 * RAM: the code that runs from RAM (.highcode: copied there by the start-up, where it runs about eight
 * times faster than from flash), the variables with a value (.data, copied), the zeroed ones (.bss), and
 * the stack from _eusrstack down (the Makefile's --defsym: 64 bytes under the RAM's end, keep.h's area).
 * The start-up copies and zeroes whole words: every start, end and load address it uses is a word's.
 */
ENTRY( InterruptVector )

MEMORY
{
  FLASH (rx) : ORIGIN = 0x00000000, LENGTH = 448K
  RAM (xrw) : ORIGIN = 0x20000000, LENGTH = 26K
}

SECTIONS
{
  /* The vector table (the start-up's): the reset's jump, then the handlers' addresses. */
  .init :
  {
   KEEP(*(.init))
   . = ALIGN(4);
  } >FLASH
  ASSERT(ADDR(.init) == ORIGIN(FLASH), "the vector table must open the flash: the chip starts there")

  /* Code that runs from RAM (KC_RAM, sys.h), loaded from the flash right after the table. */
  .highcode :
  {
   . = ALIGN(4);
   _highcode_vma_start = .;
   *(.highcode*)
   . = ALIGN(4);
   _highcode_vma_end = .;
  } >RAM AT>FLASH
  _highcode_lma = LOADADDR(.highcode);
  ASSERT(_highcode_lma % 4 == 0, "the start-up copies .highcode a word at a time")

  .text :
  {
   . = ALIGN(4);
   *(.text)
   *(.text.*)
   *(.rodata)
   *(.rodata*)
   . = ALIGN(4);
  } >FLASH

  /* Nothing runs static constructors or destructors here: a C++ object with one fails the link instead
     of starting unbuilt. */
  .init_array :
  {
   __init_array_start = .;
   KEEP(*(.preinit_array .init_array .init_array.* .ctors .ctors.* .fini_array .fini_array.* .dtors .dtors.*))
   __init_array_end = .;
  } >FLASH
  ASSERT(__init_array_end == __init_array_start, "a static constructor or destructor: nothing would run it")

  /* Variables with a value: in RAM, their values loaded from the flash after the code. The small ones
     (.sdata, .srodata) are reached through gp, 0x3FC past the start: gp's +-2 KB then covers the section's
     first 3 KB. */
  .data :
  {
   . = ALIGN(4);
   __global_pointer$ = . + 0x3fc;
   *(.data .data.*)
   . = ALIGN(8);
   *(.sdata .sdata.*)
   *(.sdata2*)
   . = ALIGN(8);
   *(.srodata.cst16)
   *(.srodata.cst8)
   *(.srodata.cst4)
   *(.srodata.cst2)
   *(.srodata .srodata.*)
   . = ALIGN(4);
   _edata = .;
  } >RAM AT>FLASH
  _data_vma = ADDR(.data);
  _data_lma = LOADADDR(.data);
  ASSERT(_data_vma % 4 == 0 && _data_lma % 4 == 0, "the start-up copies .data a word at a time")

  /* Variables the start-up zeroes. */
  .bss :
  {
   . = ALIGN(4);
   _sbss = .;
   *(.sbss*)
   *(.bss*)
   *(COMMON*)
   . = ALIGN(4);
   _ebss = .;
  } >RAM

  /DISCARD/ :
  {
   *(.note .note.*)
   *(.eh_frame .eh_frame.*)
   *(.comment .comment.*)
  }
}
