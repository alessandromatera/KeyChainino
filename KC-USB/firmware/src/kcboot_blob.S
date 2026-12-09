/*
 * kcboot_blob.S: the bootloader's binary (boot/, built on its own into
 * build/bootloader/kcboot.bin or build/bootloader/) in the games' link
 * (BOOT=1, the default since 2026-11-24): section .kcboot, which
 * tools/boot_ld.py puts at 0x0000 and pads with 0xFF to 16 KB. So the games'
 * ELF, .bin and .hex hold the whole flash from address 0: what the ROM path
 * writes (it erases from 0), and what the simulator loads. The Makefile
 * passes the file as KCBOOT_BIN.
 */
  .section .kcboot, "a"
  .incbin KCBOOT_BIN
