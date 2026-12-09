/*
 * main.cpp — the updater (updater.h): from RAM, interrupts off, the image
 * over the USB link into flash, then a reset.
 *
 * The games' UPDATE (src/usblink.cpp) checked the command, answered "ok",
 * held the USB OUT endpoint (NAK), stopped the scan, the sound and every
 * interrupt, pointed the USB block at this program's buffers, copied it to
 * KCUPD_BASE and called its entry with the length, the sum and the family.
 * From here:
 *   - the port taken over as the games left it (usbcdc::adopt(): the
 *     computer keeps it open), polled; the drive's pile on the matrix,
 *     scanned by polling (leds::service(), also from the flash's waits);
 *   - the page's bytes into the writer (stream.h) as they come, 64 at a
 *     time; the USB block holds the next packet back (NAK) until the last
 *     is read, so the computer never outruns the flash;
 *   - once all are in: "ok" (written, checked, committed), "err header"
 *     (not the image announced: nothing written, the old games still
 *     start), "err flash" or "err sum" (not committed: the bootloader
 *     opens the drive); then off the bus, and a software reset;
 *   - given up, with a reset, when the cable comes out, the computer resets
 *     the bus, the page closes the port (DTR down), or no byte comes for
 *     KCUPD_TIMEOUT_MS (KCUPD_FIRST_MS before the first; "err timeout");
 *   - the watchdog on all the while (2.1 s; fed every pass): a hang ends
 *     in a reset too. Whatever stops it half way leaves no commit, and the
 *     bootloader opens the drive instead of starting a half image.
 */
#include <stddef.h>
#include <stdint.h>

#include "board.h"
#include "chip.h"
#include "flash.h"
#include "hw.h"
#include "kcboot.h"
#include "leds.h"
#include "stream.h"
#include "uf2.h"
#include "updater.h"
#include "usbcdc.h"
#include "usbdev.h"

namespace usbcdc {
extern uint8_t ep2[64];  // usbcdc.cpp's buffer in this build (section .noinit), as usbdev::ep0
}

extern "C" uint32_t _upd_image_end[], _upd_bss_start[], _upd_bss_end[], _upd_ram_end[];
extern "C" void _start();

/* The header the games read (updater.h); updater.ld puts it first, at KCUPD_BASE. */
extern "C" __attribute__((section(".upd_header"), used)) const KcUpdHeader kc_upd_header = {
    KCUPD_MAGIC,
    (uint32_t)(uintptr_t)&_start,
    (uint32_t)(uintptr_t)_upd_image_end,
    (uint32_t)(uintptr_t)_upd_ram_end,
    (uint32_t)(uintptr_t)usbdev::ep0,
    (uint32_t)(uintptr_t)usbcdc::ep2,
    {0, 0},
};

extern "C" [[noreturn]] void updaterMain(uint32_t length, uint32_t sum, uint32_t family);

/* The entry: its own stack (the games' frames are dead), the arguments left in a0-a2. */
extern "C" __attribute__((naked, section(".upd_start"), used)) void _start() {
  asm volatile(
      "li sp, %0\n"
      "j updaterMain\n" ::"i"(KCUPD_STACK_TOP));
}

/* The C library's, for uf2.cpp and the USB port: there is no library here (and the games' live in the RAM this replaced). */
extern "C" void* memset(void* d, int c, size_t n) {
  volatile uint8_t* p = (volatile uint8_t*)d;
  while (n--) *p++ = (uint8_t)c;
  return d;
}
extern "C" size_t strlen(const char* s) {
  size_t n = 0;
  while (((const volatile char*)s)[n]) n++;
  return n;
}
extern "C" void* memcpy(void* d, const void* s, size_t n) {
  volatile uint8_t* p = (volatile uint8_t*)d;
  const uint8_t* q = (const uint8_t*)s;
  while (n--) *p++ = *q++;
  return d;
}

namespace {

constexpr uint32_t FAMILY = KC_FAMILY;  // board_id.h

constexpr uint32_t TICKS_PER_MS = 2000;  // SysTick at HCLK / 8, 2 MHz (chip.h), counting since the games' start

inline uint32_t ticks() { return SysTick->CNTL; }
inline uint32_t nowMs() { return ticks() / TICKS_PER_MS; }
inline bool vbus() { return (R32_PB_PIN & PIN_BIT(PIN_VBUS_SENSE)) != 0; }
inline void feed() { R8_WDOG_COUNT = 0; }

/* One pass's chores: the watchdog, the matrix's line, the bus. */
void chores() {
  feed();
  leds::service();
  usbcdc::poll();
}

void wait(uint32_t ms) {
  const uint32_t t0 = ticks();
  while (ticks() - t0 < ms * TICKS_PER_MS) chores();
}

[[noreturn]] void softwareReset() {
  R8_GLOB_RESET_KEEP = 0;  // nothing asked of the bootloader: it starts the games, if they are complete
  SYS_SAFE_ACCESS(R8_RST_WDOG_CTRL = (R8_RST_WDOG_CTRL & ~RB_WDOG_RST_EN) | RB_SOFTWARE_RESET;);
  for (;;) {
  }
}

/* Off the bus (the computer sees the port go), then the reset. */
[[noreturn]] void leave() {
  usbcdc::end();
  wait(KCUPD_LEAVE_MS);
  leds::off();
  softwareReset();
}

/* The answer, one line, then leave(). */
[[noreturn]] void answer(const char* text) {
  uint8_t n = 0;
  while (text[n]) n++;
  uint32_t t0 = ticks();
  while (!usbcdc::canSend() && usbcdc::configured() && ticks() - t0 < 100 * TICKS_PER_MS) chores();
  if (usbcdc::send((const uint8_t*)text, n)) {
    t0 = ticks();
    while (!usbcdc::canSend() && usbcdc::configured() && ticks() - t0 < 200 * TICKS_PER_MS) chores();
  }
  wait(20);  // the computer has it before the port goes
  leave();
}

/* The pile, as the drive draws it (boot/main.cpp): a pixel for each 1/144 of the pages written, a drop falling
   onto it where the next one lands. Built again only when it changes. */
leds::Picture pic;
uint32_t dropN = 0xFFFFFFFF, dropAt, shownN = 0xFFFFFFFF, shownDrop = 0xFFFFFFFF;

void picture(uint32_t ms) {
  const uint32_t n = leds::level(updstream::pagesDone(), updstream::pagesTotal());
  if (n != dropN) dropN = n, dropAt = ms;
  uint8_t x = 0, y = 0;
  const uint32_t at = leds::drop(n, ms - dropAt, x, y) ? (uint32_t)y * 16 + x : 0xFFFF;
  if (n == shownN && at == shownDrop) return;
  leds::pile(pic, n);
  if (at != 0xFFFF) pic[y] |= (uint16_t)(1u << x);
  leds::show(pic);
  shownN = n, shownDrop = at;
}

[[noreturn]] void run() {
  const uint8_t states = usbcdc::lineStates();
  uint32_t lastAt = ticks();
  bool any = false;
  __attribute__((aligned(4))) uint8_t buf[64];
  for (;;) {
    chores();
    if (!vbus() || !usbcdc::configured()) leave();  // unplugged, or the computer reset the bus: nobody to answer
    if (usbcdc::lineStates() != states && !usbcdc::dtr()) leave();  // the page closed the port
    const uint8_t n = usbcdc::take(buf, sizeof(buf));
    if (n) {
      any = true;
      lastAt = ticks();
      updstream::take(buf, n, nowMs());
      if (updstream::complete()) break;
    } else if (ticks() - lastAt >= (any ? KCUPD_TIMEOUT_MS : KCUPD_FIRST_MS) * TICKS_PER_MS) {
      leds::show(leds::CROSS);
      answer("err timeout\n");
    }
    if (updstream::result() == updstream::GOING) picture(nowMs());
    else if (shownN != 0xFFFFFFFE) leds::show(leds::CROSS), shownN = 0xFFFFFFFE;  // refused: the rest is only counted
  }
  switch (updstream::result()) {
    case updstream::DONE:
      leds::show(leds::TICK);
      answer("ok\n");
    case updstream::ERR_HEADER:
      leds::show(leds::CROSS);
      answer("err header\n");
    case updstream::ERR_FLASH:
      leds::show(leds::CROSS);
      answer("err flash\n");
    default:
      leds::show(leds::CROSS);
      answer("err sum\n");
  }
}

}  // namespace

extern "C" [[noreturn]] void updaterMain(uint32_t length, uint32_t sum, uint32_t family) {
  for (volatile uint32_t* p = _upd_bss_start; p < _upd_bss_end; p++) *p = 0;
  feed();
  SYS_SAFE_ACCESS(R8_RST_WDOG_CTRL = (R8_RST_WDOG_CTRL & ~RB_SOFTWARE_RESET) | RB_WDOG_RST_EN;);
  usbcdc::adopt();
  leds::begin();
  /* The family the games checked; this build's own, to be sure (another's: the header won't fit, "err header"). */
  updstream::begin(&bootflash::port, length, sum, family == FAMILY ? FAMILY : 0);
  run();
}
