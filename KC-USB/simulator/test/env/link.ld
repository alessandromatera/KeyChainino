/* riscv-tests on the simulator's core: code at 0 (flash), data in RAM. */
OUTPUT_ARCH("riscv")
ENTRY(_start)
SECTIONS
{
  . = 0x00000000;
  .text : { *(.text.init) *(.text*) }
  . = 0x20000000;
  .data : { *(.data*) *(.sdata*) *(.rodata*) }
  .bss : { *(.bss*) *(.sbss*) }
}
