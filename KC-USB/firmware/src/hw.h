/*
 * hw.h — the chip-specific services, one implementation per platform:
 * hw_ch592.cpp on the board, test/hw_host.cpp in the host tests.
 *
 * Everything else (display, sound, input, save, power, engine, games) is
 * shared. Display and sound write GPIO/timer registers by name through
 * chip.h; the rest go through here.
 */
#ifndef KC_HW_H
#define KC_HW_H

#include <stdint.h>

namespace hw {

/* Clock, SysTick, pins, LSI, watchdog. Called first in main(). */
void init();

#define HW_TICKS_PER_US 2  // SysTick at HCLK/8, HCLK 16 MHz (chip.h, KC_SYSTICK_PER_US)
uint64_t ticks();          // free-running, stops while asleep

/* The RTC (every build since 2026-11-13, for the clock: wall.h). It counts
   the chip's 32 kHz LSI, asleep too, in one 32-bit count that comes round
   at HW_RTC_WRAP (43200 x 65536: a day at exactly 32768 Hz; the LSI is
   20-48 kHz before calibration, datasheet 20.4, so it is counted against
   the crystal instead of trusted: lsiMeasure(), rtcSample()). */
#define HW_RTC_WRAP 0xA8C00000u
uint32_t rtcCount();
/* The count and ticks() read together, interrupts off for a moment: two
   of these some time apart give the LSI's rate against the crystal. */
void rtcSample(uint32_t& count, uint64_t& tick);
/* The LSI's rate in mHz, counted against the crystal over `cycles` of its
   cycles, edge to edge, in a loop in RAM with interrupts off (about
   cycles / 32 ms: only with the display parked). 0 = it didn't count. */
uint32_t lsiMeasure(uint16_t cycles);

uint8_t buttons();  // BTN_* bits, 1 = pressed
bool vbus();        // USB is powering the board

void irqOff();
void irqOn();

/* HW_KEEP_BYTES at the top of RAM that the start-up neither zeroes nor
   paints: what outlives a reset (keep.h). */
#define HW_KEEP_BYTES 64
#ifdef KC_HOST
uint32_t* keepArea();
#else
__attribute__((always_inline)) inline uint32_t* keepArea() { return (uint32_t*)(0x20000000u + 26 * 1024 - HW_KEEP_BYTES); }
#endif

/* Wait for the next interrupt with the core stopped (the CH592's idle
   mode: 1.1-1.3 mA instead of 3.4 mA running, datasheet 20.2/20.3). The
   timers keep running, and the scan ISR wakes the core at least every
   millisecond, so loops that call this still see every button. Returns
   at once when the scan isn't running (nothing would wake it).

   It returns at the first interrupt HW_IDLE_US or more after its last
   return, not at every scan interrupt (since 2026-11-15). The scan wakes
   the core at least every 1 ms (its longest pad) and the WFI loop runs
   from RAM, so the main loop makes a pass every 2-3 ms: about 400 a second.
   1 ms until Q18 step 7b (2026-11-28): nothing a pass looks at needs it
   sooner (buttons debounced over 8 ms, frames every 20 ms, text steps
   50 ms), and the menu standing still was busy 25 % of the time, most of
   it the passes' checks from flash. idleFine(true): at every interrupt
   again (the radio switches it on while it is on; the test builds always
   have it). idleFor(us), since 2026-11-20: the first interrupt us or more
   after the last return (0 = every interrupt, as idleFine(true);
   idleFine(false) is idleFor(HW_IDLE_US)). The radio's loops set it at
   every pass from the link's next deadline (engine_two.cpp), and the
   radio's interrupt ends any wait at once (hw_idleWake): a loop that idled
   at every scan interrupt was busy half the time on the pairing screen
   (*sim*, 1170 passes a second). */
#define HW_IDLE_US 2000
void idle();
void idleFine(bool on);
void idleFor(uint32_t us);

/* Stop until one of the given buttons, or VBUS if asked, differs from
   its level at the call (the 328P's pin-change wake). Call with
   interrupts off and the display parked; returns with interrupts still
   off (they're on only around the WFI: the chip wakes only for an
   interrupt it can take; edge interrupts, and the pins read again once
   armed). The sleep keeps all RAM. The buttons not in the mask have their
   pull-up swapped for a pull-down while asleep (a pressed one would draw
   25-90 uA through the pull-up); they read right again on return.
   wakeAfterCounts: also end the sleep after this many RTC counts (the
   clock's and the timers' wakes: wall.h works them
   out); 0 = only a change ends it. At least about 1 ms (33 counts). True
   if the time ended it.
   settle = false: no 100 us wait at the end for the swapped pull-ups (a caller that reads no button not in the
   mask before its next sleep: a firmware that wakes ~30 times a second to light the matrix). */
bool sleepUntilChange(uint8_t buttonMask, bool watchVbus, uint32_t wakeAfterCounts = 0, bool settle = true);

/* Watchdog: about 2.1 s at 16 MHz. Fed by input::poll(); stopped while
   asleep. */
void watchdogFeed();
void watchdogEnable(bool on);

/* True if the chip's last reset was the watchdog's (the reset flag, read
   at the call: ask once at start, before anything resets again). */
bool watchdogReset();

/* DataFlash used for saves: FLASH_PAGES pages of SAVE_PAGE_SIZE bytes,
   the first SAVE_PAGES for the records and settings, the next
   STATE_PAGES for a game's saved state, then ITEM_PAGES for the items
   (the owner's pictures and badge text: save.h). 16 KB of the chip's
   32 KB. Reads go through flashData(). Erase sets every word of a page to
   HW_FLASH_ERASED (below), not 0xFFFFFFFF; write programs whole 32-bit
   words, onto erased words only. Both return false on a timeout. They stop
   interrupts while they run; the picture stays on (flashctl.h). */
#define SAVE_PAGE_SIZE 256
/* What an erased flash word reads on the CH592. The flash reads through a
   scrambler: erased cells read as this, and a word written reads back as
   written. CodeFlash: the chip's unset settings words are this (2026-11-24). DataFlash: every one of the save area's 4096 words read this
   after an erase, on a board, 2026-11-25 (the USB link's
   restore failed on it: it expected 0xFF). */
#define HW_FLASH_ERASED 0xF3F9BDA9u
#define SAVE_PAGES 16
#define STATE_PAGES 16
#define ITEM_PAGES 32  // added 2026-11-13 after the other two, which stay where they were
#if KC_API
#define KC_LOG_PAGES 48  // the library's games' records and saves (save.h, KC_LOGS; 2026-11-25), KC_API=1 builds
#else
#define KC_LOG_PAGES 0
#endif
#define FLASH_PAGES (SAVE_PAGES + STATE_PAGES + ITEM_PAGES + KC_LOG_PAGES)
const uint8_t* flashData();
bool flashErasePage(uint16_t page);
bool flashWrite(uint32_t offset, const uint32_t* words, uint16_t nWords);

#if KC_API
/* The library (kcabi.h: KC_LIB_BASE..KC_LIB_END): game files in the CodeFlash, written over the
   USB link (usblink.h, LIB). Addresses are the flash's; nothing outside the library can be
   touched. Erase: a 256-byte page (address a multiple of 256), erased words reading a pattern, not
   0xFF. Write: whole words, onto erased flash. Interrupts are off meanwhile (a few ms a page); the
   picture stays on (flashctl.h). libData() is where the library's bytes are read (the flash itself
   on the chip, a copy on the host). */
const uint8_t* libData(uint32_t addr);
bool libErase(uint32_t addr);
/* The 4 KB sector erase (command 0x20; addr a multiple of 4096), 16 pages in one 6-30 ms command: how many times
   the flash read busy (0: the chip didn't take it, erase the pages instead), or -1 for a flash that stayed busy. */
int32_t libEraseSector(uint32_t addr);
bool libWrite(uint32_t addr, const uint32_t* words, uint16_t nWords);
#endif

/* The chip's own supply (VDD33) in mV, from the ADC's VBAT channel: on
   battery that is the cell, less a few mV across Q1; on USB the LDO's
   3.3 V. About 35 us; the ADC is off again on return. Within about
   +-50 mV (the reference is VINTA, 1.05 V +-1.4 %, and the offset isn't
   calibrated). 0 = the ADC didn't answer. */
uint16_t supplyMv();
/* The same reading taken while the scan runs, whatever is lit at that
   moment (battery::watch()). */
uint16_t supplyMvRunning();

/* A few bits of entropy for the boot seed. */
uint32_t entropy();

/* The jump into WCH's ROM bootloader is kcrom::jump() (src/kcrom.h): it
   does what the ROM's own reset does, by hand: it copies 9.25 KB of the bootloader into
   RAM, patches it (stay while USB is in, the UID, requests wait for their
   reply, Left not driven) and enters it mid-way, at addresses that fit one
   bootloader build (2026-11-23 and 2026-11-24). romBootloaderSum() fingerprints those bytes as the chip has
   them; romBootloaderFits() is true when they are the build the jump is
   written for (bootloader 2.30, ROM_BOOT_SUM in hw_ch592.cpp), or while
   that build's fingerprint is not yet measured (ROM_BOOT_SUM 0). */
uint32_t romBootloaderSum();
bool romBootloaderFits();

/* Hand the chip to WCH's ROM USB bootloader (wch_flash.py). Never returns.
   Callers check romBootloaderFits() first. */
[[noreturn]] void enterRomBootloader();

/* Hand the chip to our own bootloader's drive (a BOOT=1 build, src/kcboot.h):
   the matrix dark, R8_GLOB_RESET_KEEP = KCBOOT_KEEP_DRIVE, a software reset;
   the bootloader runs first after it and opens the drive. Never returns. */
[[noreturn]] void enterDrive();

/* Start again as a reset does: a software reset, so our bootloader runs
   first and starts the games (the stock link's RESTART, usblink.h). The
   matrix dark first. Never returns. */
[[noreturn]] void restart();

/* The firmware update over the USB link (the link's UPDATE, usblink.h;
   updater/updater.h), in a build behind our bootloader (KC_BOOT):
   updaterReady() is true when the updater carried in flash is whole and the
   stack lies clear of the RAM it takes. runUpdater() then stops everything
   (as restart()), points the USB block at the updater's buffers, copies the
   updater over the games' RAM and enters it with the image's length, sum and
   family; the USB port stays on the bus (the computer keeps it open), and the
   updater ends in a software reset. Never returns. */
bool updaterReady();
[[noreturn]] void runUpdater(uint32_t length, uint32_t sum, uint32_t family);

/* The chip's 8-byte unique ID (at 0x7F018), in the order the bytes lie (the
   stock link's INFO and its USB serial number; tools/wch_flash.py prints it
   the same way). */
void uid(uint8_t out[8]);

/* The running image's fingerprint: its header's sum (src/kcboot.h); 0 in a
   build without our bootloader (no header). */
uint32_t imageSum();

/* Restart the chip as a power-up would (datasheet 4.1.5, "Global Reset by
   Waking under Shutdown Mode"): shutdown, woken by the RTC `ms` later. A
   new USER_CFG's reset and debug pins take effect only at such a reset or
   a real power-up, not at the bootloader's restart (2026-11-20).
   Never returns. */
[[noreturn]] void powerCycle(uint16_t ms);

}  // namespace hw

#endif
