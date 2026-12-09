/*
 * chip.h — the CH592 register map (ch592.h), or the host test double.
 *
 * Shared modules (display, sound) write the GPIO and timer registers by
 * their WCH names. The host build (test/, KC_HOST defined) maps the same
 * names onto plain variables so the scan can be simulated.
 */
#ifndef KC_CHIP_H
#define KC_CHIP_H

#ifdef KC_HOST
#include "host_chip.h"
#else
#include "ch592.h"

/* An interrupt handler. The start-up's vector table names the handlers in
   assembly, which LTO can't see: without externally_visible, LTO may make
   a handler local once the program is split into partitions, and the link
   fails with "undefined reference to TMR0_IRQHandler" (seen 2026-11-01). */
#define KC_ISR extern "C" __attribute__((interrupt)) __attribute__((used, externally_visible))

/* main(): the reset's mret goes there (start.S). */
int main() __attribute__((used));

/* ---- The clock and a busy wait ----
   clockInit(): Fsys = the 32 MHz crystal / 2 = 16 MHz, the PLL powered (USB's 48 MHz comes from it), the
   flash's timing for it. The reset's clock is 32 MHz / 5 = 6.4 MHz (datasheet 6.3); the firmware calls
   this first (hw::init, the bootloader's main). The sequence is WCH's own for a crystal divider (its
   driver's SetSysClock): PLL_CONFIG bit 5 off, CLK_SYS_CFG, four nops, FLASH_CFG 0x51, PLL_CONFIG bit 7
   on. The datasheet has neither PLL_CONFIG bit (6.3: bits 6:0 are "PLL configuration parameters", bit 7
   reserved) nor FLASH_CFG's values (4.4: "refer to subprograms"). KC_FSYS_HZ, which the timers' constants
   follow, is the clock it sets: the crystal / 2, so HSE dividers take the simplest flash timing (0x51) on
   every CH592, plenty for the scan; the DC-DC is never on (tools/check_chip.py checks both). */
#define KC_FSYS_HZ 16000000u
#define KC_SYSTICK_PER_US (KC_FSYS_HZ / 8000000u)  // SysTick at HCLK/8 (start.S): 2 counts a microsecond
static inline void clockInit(void) {
  SYS_SAFE_ACCESS(R8_PLL_CONFIG &= ~(1 << 5););
  SYS_SAFE_ACCESS(R32_CLK_SYS_CFG = RB_PLL_PWR_EN | RB_XT_32M_PWR_EN | RB_CLK_SYS_MOD_CK32M | 2;);
  __asm__ volatile("nop\nnop\nnop\nnop");
  SYS_SAFE_ACCESS(R8_FLASH_CFG = 0x51;);
  SYS_SAFE_ACCESS(R8_PLL_CONFIG |= 1 << 7;);
}

/* At least us microseconds, on SysTick (HCLK/8 = 2 MHz, counting since the reset: start.S). */
static inline void delayUs(uint32_t us) {
  const uint32_t n = us * KC_SYSTICK_PER_US;
  const uint32_t t0 = SysTick->CNTL;
  while (SysTick->CNTL - t0 < n) {
  }
}
#endif

/* Pin ids: PAx = x, PBx = 0x80000000 | x (ch592.h). */
#define PIN_IS_B(p) (((p) & 0x80000000u) != 0)
#define PIN_BIT(p) (1u << ((p) & 31u))

#endif
