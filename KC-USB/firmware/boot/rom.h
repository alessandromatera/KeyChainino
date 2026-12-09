/*
 * rom.h — WCH's ROM bootloader from ours (rom.cpp): B + USB.
 */
#ifndef KC_BOOT_ROM_H
#define KC_BOOT_ROM_H

namespace bootrom {

/* Is the ROM bootloader the build the jump is written for? */
bool fits();

/* Hand the chip to it (wch_flash.py --jumped). Never returns. */
[[noreturn]] void enter();

}  // namespace bootrom

#endif
