/*
 * flash.h — the bootloader's writes to the games' area of the CodeFlash
 * (uf2::Flash on the chip). Only 0x4000-0x6FFFF: the bootloader can't
 * erase itself, nor the DataFlash (the saves).
 */
#ifndef KC_BOOT_FLASH_H
#define KC_BOOT_FLASH_H

#include "uf2.h"

namespace bootflash {

extern const uf2::Flash port;

/* The last sector's erase, for the drive's INFO_UF2.TXT: the flash's
   status after the write enable (the write-enable latch is bit 1, any
   protection bits above), how many polls read busy after the 4 KB erase
   (0x20; -1: still busy after a second), and when that never read busy,
   how many 256-byte erases followed (0x81) and the fewest busy polls of
   any of them. */
struct EraseStats {
  uint8_t status;
  int32_t sectorBusy;
  uint8_t pages;
  int32_t pageBusy;
};
extern EraseStats lastErase;

}  // namespace bootflash

#endif
