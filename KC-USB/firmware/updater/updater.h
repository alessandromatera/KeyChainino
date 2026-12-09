/*
 * updater.h — the firmware update over the USB link (2026-11-25): what the
 * games and the updater agree on.
 *
 * The games can't rewrite the flash they run from, so on the link's UPDATE
 * (src/usblink.h) they stop everything and copy the updater, a program of
 * its own (this folder, built on its own like the bootloader: make builds
 * it into build/updater/kcupd.bin, or build/updater/), into RAM and
 * jump to it. It never returns to flash code: it takes the image from the
 * page over the same USB serial port (polled, the bus not reset, so the
 * computer keeps the port open), writes it with the bootloader's own drive
 * writer (boot/uf2.cpp, boot/flash.cpp: the header's sector erased first,
 * the commit word last), shows the drive's pile as it goes (boot/leds.cpp),
 * answers, and ends in a software reset. The bootloader then starts the new
 * games, or, if anything stopped it half way (no commit), opens the drive.
 * The bootloader itself is untouched (src/kcboot.h: only 0x4000-0x6FFFF is
 * ever written), and so are the saves (the DataFlash).
 *
 * The updater is linked to run at KCUPD_BASE and carried in the games as a
 * blob (src/updater_blob.S, section .rodata.kcupd, in flash). Its first 32
 * bytes are a KcUpdHeader: the games read it to know what to copy, where
 * the updater's USB buffers are, and how much RAM it claims; then they call
 * entry(length, sum, family) with interrupts off.
 *
 * RAM: the updater's code and data at 0x20000000 (over the games' RAM code
 * and data: nothing of the games runs again), its zeroed state after them,
 * then its two USB buffers (not zeroed: the games point the USB block at
 * them before the copy, so a packet that lands meanwhile is kept), all
 * under KCUPD_RAM_MAX; its stack from the games' stack top down. The 64
 * bytes above (src/keep.h: the clock) are left alone.
 */
#ifndef KC_UPDATER_H
#define KC_UPDATER_H

#include <stdint.h>

#define KCUPD_BASE 0x20000000u
#define KCUPD_RAM_MAX 0x20003000u  // the updater's code, data and buffers end below (updater.ld checks)
#define KCUPD_STACK_TOP 0x200067C0u  // the games' _eusrstack (the Makefile): keep.h's 64 bytes above
#define KCUPD_MAGIC 0x3150554Bu  // "KUP1"

struct KcUpdHeader {
  uint32_t magic;     // KCUPD_MAGIC
  uint32_t entry;     // void entry(uint32_t length, uint32_t sum, uint32_t family), never returns
  uint32_t imageEnd;  // the bytes to copy: KCUPD_BASE up to here (the blob's size)
  uint32_t ramEnd;    // everything the updater uses but its stack ends below here
  uint32_t ep0;       // its USB buffers: endpoint 0's (8 bytes and 2 more, 12) and
  uint32_t ep2;       // endpoint 2's (64), the OUT packets
  uint32_t spare[2];
};

/* What the updater answers when the image is in (or isn't), one line each
   (src/usblink.h, UPDATE). */
#define KCUPD_TIMEOUT_MS 3000      // no byte for this long once the stream has started: given up
#define KCUPD_FIRST_MS 5000        // and before the first byte
#define KCUPD_LEAVE_MS 300         // off the bus this long before the reset (as the link's RESTART)

#endif
