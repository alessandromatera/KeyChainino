/*
 * rom.cpp — B + USB from the bootloader: WCH's ROM bootloader (the rescue,
 * wch_flash.py), by the same jump the games make (src/kcrom.h,
 * src/hw_ch592.cpp enterRomBootloader), behind the same check: the jump
 * fits one ROM bootloader build, 2.30, whose fingerprint is KC_ROM_BOOT_SUM
 * (src/kcboot.h). Here so B + USB reaches the rescue when there are no games
 * to make the jump (an upload refused or cut short, with the cell in: on
 * 2026-11-24 the cell had to come out for the ROM's own power-on check).
 * In flash, not in the drive's RAM section: the start-up calls it.
 */
#include "rom.h"

#include "chip.h"
#include "kcboot.h"
#include "kcrom.h"

/* As the games' (a symbol in flash: the simulator's stand-in ROM bootloader
   answers with it). */
extern "C" __attribute__((used, retain, section(".rodata.kc_rom_boot_sum"))) const uint32_t kc_rom_boot_sum =
    KC_ROM_BOOT_SUM;

namespace bootrom {

bool fits() {
  const volatile uint32_t* w = (const volatile uint32_t*)kcrom::ROM_COPY_FROM;
  uint32_t sum = 0;
  for (uint32_t i = 0; i < kcrom::ROM_SIZE / 4; i++) sum += w[i] * (2 * i + 1);
  return kc_rom_boot_sum == 0 || sum == kc_rom_boot_sum;
}

void enter() {
  __disable_irq();
  kcrom::jump();  // the copy, its patches, the bootloader's start-up (kcrom.h)
}

}  // namespace bootrom
