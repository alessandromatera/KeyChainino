/*
 * flashctl.h — every erase and program of the chip's own flash goes through here: the games' saves (the
 * DataFlash, hw.h), the library's game files (the CodeFlash, KC_API), the bootloader's drive and the
 * updater (the games' area of the CodeFlash, boot/flash.h). One chain of commands, built into all three
 * programs; each caller keeps its own window (what it may touch) and checks it first.
 *
 * What the chain itself enforces, whoever calls it:
 *   - only 0x4000-0x77FFF: never our bootloader (the CodeFlash's first 16 KB, src/kcboot.h) nor anything
 *     past the DataFlash (WCH's bootloader, the chip's settings); and the area an address lies in is the
 *     only one opened (R8_GLOB_ROM_CFG: RB_ROM_CODE_WE below 0x70000, RB_ROM_DATA_WE from there), so one
 *     call never spans both;
 *   - interrupts off from the open to the close, then put back as they were (a vector is read from the
 *     flash, which answers nothing else while it takes commands);
 *   - all of it in RAM (.highcode), and the words to program must be in RAM too;
 *   - while it waits for the flash (a 4 KB erase 6-30 ms, datasheet; a page program well under 1 ms), the
 *     watchdog is fed and the matrix's scan goes on: the slot or line that is due is shown (the games'
 *     display::service(), the bootloader's and the updater's leds::service()), so a caller needn't stop
 *     the picture; a flash still busy after a second fails the call instead.
 *
 * Erased cells read as a pattern, not 0xFF (hw.h, HW_FLASH_ERASED; CodeFlash: boot/flash.cpp): a caller
 * that must know an erase ran looks at how long the flash read busy (erase()'s result), and every write
 * is read back by its caller.
 */
#ifndef KC_FLASHCTL_H
#define KC_FLASHCTL_H

#include <stdint.h>

#define FLASHCTL_CODE_START 0x04000u  // the games' area of the CodeFlash: after our bootloader (KCAPP_BASE)
#define FLASHCTL_DATA_START 0x70000u  // the DataFlash: after the 448 KB CodeFlash
#define FLASHCTL_DATA_END 0x78000u    // its 32 KB end; WCH's bootloader follows

namespace flashctl {

constexpr uint8_t PAGE_ERASE = 0x81;    // 256 bytes
constexpr uint8_t SECTOR_ERASE = 0x20;  // 4 KB

/* One erase at addr (a multiple of its size). How many status reads saw the flash busy before it was
   done: 0 means it never did, which on the CodeFlash is a sector erase the chip didn't take
   (boot/flash.cpp, kcapi.cpp: then page by page); -1: refused (outside the chain's range, misaligned,
   another command) or still busy after a second. status, if given: the flash's status register after
   the write enable (bit 1 the write-enable latch, protection bits above), for the drive's INFO_UF2.TXT. */
int32_t erase(uint32_t addr, uint8_t cmd, uint8_t* status = nullptr);

/* n words from RAM to addr (a multiple of 4), onto erased flash, a page program up to each 256-byte
   boundary. false: refused, or a page still busy after a second. */
bool program(uint32_t addr, const uint32_t* words, uint32_t n);

}  // namespace flashctl

#endif
