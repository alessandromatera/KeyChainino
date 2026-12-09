/*
 * ram.h — byte helpers for the drive's hot paths (a USB packet, a disk
 * sector, a UF2 block). The drive's code runs from RAM (the .drive section,
 * copied when the drive opens: boot_ld.py, main.cpp); the C library's
 * memset/memcpy/memcmp stay in flash, where code runs about eight times
 * slower (a 64-byte packet took 930 us, a disk sector 2.8 ms, measured on
 * the simulator at the chip's flash timing, 2026-11-24), so these are
 * inlined where they are called. Word at a time when everything is
 * aligned, byte at a time otherwise.
 */
#ifndef KC_BOOT_RAM_H
#define KC_BOOT_RAM_H

#include <stdint.h>

/* The drive's code: each of its functions marked, so the linker puts it in
   the .drive section (boot_ld.py), which drive() copies into RAM before
   any of it runs. By attribute, not by object file: the bootloader is
   built with LTO, whose partitions lose the files' names (Q18 step 7c).
   The USB core (src/usbdev.cpp) marks its own (usbdev.h, USBDEV_FAST and
   USBDEV_CODE). Empty in the updater (all of it runs from RAM) and in the
   host tests. */
#if defined(KC_BOOTLOADER) && KC_BOOTLOADER && !defined(KC_HOST)
#define DRIVE __attribute__((section(".drive")))
#else
#define DRIVE
#endif

#define KC_RAM_INLINE static inline __attribute__((always_inline))

KC_RAM_INLINE bool ramAligned(const void* a, const void* b, uint32_t n) {
  return (((uintptr_t)a | (uintptr_t)b | n) & 3) == 0;
}

KC_RAM_INLINE void ramZero(void* d, uint32_t n) {
  if ((((uintptr_t)d | n) & 3) == 0) {
    uint32_t* w = (uint32_t*)d;
    for (uint32_t i = 0; i < n / 4; i++) w[i] = 0;
  } else {
    uint8_t* b = (uint8_t*)d;
    for (uint32_t i = 0; i < n; i++) b[i] = 0;
  }
}

KC_RAM_INLINE void ramCopy(void* d, const void* s, uint32_t n) {
  if (ramAligned(d, s, n)) {
    uint32_t* w = (uint32_t*)d;
    const uint32_t* r = (const uint32_t*)s;
    for (uint32_t i = 0; i < n / 4; i++) w[i] = r[i];
  } else {
    uint8_t* b = (uint8_t*)d;
    const uint8_t* r = (const uint8_t*)s;
    for (uint32_t i = 0; i < n; i++) b[i] = r[i];
  }
}

KC_RAM_INLINE bool ramSame(const void* a, const void* b, uint32_t n) {
  if (ramAligned(a, b, n)) {
    const uint32_t *x = (const uint32_t*)a, *y = (const uint32_t*)b;
    for (uint32_t i = 0; i < n / 4; i++)
      if (x[i] != y[i]) return false;
  } else {
    const uint8_t *x = (const uint8_t*)a, *y = (const uint8_t*)b;
    for (uint32_t i = 0; i < n; i++)
      if (x[i] != y[i]) return false;
  }
  return true;
}

#endif
