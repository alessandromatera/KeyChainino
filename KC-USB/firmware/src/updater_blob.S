/*
 * updater_blob.S: the updater's binary (updater/, built on its own into
 * build/updater/kcupd.bin or build/updater/; updater/updater.h) in the
 * games' flash, in every image behind the bootloader (BOOT=1): the link's
 * UPDATE copies it to RAM (hw::runUpdater, src/hw_ch592.cpp). A .rodata
 * section, so the linker script (src/ch592.ld) keeps it in flash (.srodata would go
 * to RAM). The Makefile passes the file as KCUPD_BIN.
 */
  .section .rodata.kcupd, "a"
  .balign 4
  .global kc_updater
kc_updater:
  .incbin KCUPD_BIN
  .global kc_updater_end
kc_updater_end:
