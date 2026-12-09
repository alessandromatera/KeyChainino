/*
 * main.cpp — the KC-USB bootloader (kcboot.h has the layout).
 *
 * WCH's ROM bootloader starts it at every reset (after its own look at B at
 * power-on, the rescue). At the reset clock, touching only what it reads:
 *   - B held and USB there: WCH's ROM bootloader after all (rom.cpp), the
 *     same jump the games make, so the rescue is there even with no games
 *     to make it (B wins over Down, as in the games); or else
 *   - the games asked for the drive (R8_GLOB_RESET_KEEP = KCBOOT_KEEP_DRIVE,
 *     then a software reset: Down + USB with the cell in), or
 *   - Down is held and USB is there (Down + USB with no cell: this is the
 *     power-up), Up not held with it (Up + Down at the start is the games'
 *     factory self-test, selftest.h), or
 *   - the games' image isn't complete and committed (an upload cut short:
 *     no commit, or no end word; kcboot.h),
 * and it opens the drive; otherwise it jumps to the games at 0x4000, whose
 * own start-up sets the chip up from scratch.
 *
 * The drive: its code copied into RAM first (the .drive section, boot_ld.py,
 * each of its functions marked DRIVE, ram.h: USB, mass storage, the disk,
 * the writer, the pictures and this loop; from flash a 64-byte packet took
 * 930 us and a disk sector 2.8 ms), the clock
 * and USB on, the disk (ghostfat), the writer (uf2), pictures on the matrix
 * scanned by a timer (an arrow to the plug, a pile that grows as the file
 * comes in, a tick, a cross; INFO_UF2.TXT's last line says what became of
 * the last file, and why a refused one was refused). It leaves by a
 * software reset, never by a jump, so the games always start from a reset:
 * after a file is written and checked (the tick, until the computer has
 * gone quiet), when USB goes away, or when B is pressed and let go while no
 * file is coming in and the games are complete. Without USB (the cell in,
 * an upload cut short) it shows the arrow for HINT_MS and sleeps; plugging
 * in or a button wakes it (a reset).
 */
#include <string.h>

#include "board.h"
#include "flash.h"
#include "ghostfat.h"
#include "kcboot.h"
#include "leds.h"
#include "msc.h"
#include "ram.h"
#include "rom.h"
#include "uf2.h"
#include "usbmsc.h"

#define RAMFN __attribute__((section(".highcode"), noinline, used))
/* The drive's own loop and what it calls each pass are marked DRIVE (ram.h):
   in RAM with the rest of the drive, copied by drive() before any of it runs. */

namespace {

constexpr uint32_t FAMILY = KC_FAMILY;  // board_id.h

constexpr uint32_t BTN_PIN[6] = {PIN_BTN_UP, PIN_BTN_DOWN, PIN_BTN_LEFT, PIN_BTN_RIGHT, PIN_BTN_A, PIN_BTN_B};
constexpr uint32_t portMask(bool portB) {
  uint32_t m = 0;
  for (int i = 0; i < 6; i++)
    if (PIN_IS_B(BTN_PIN[i]) == portB) m |= PIN_BIT(BTN_PIN[i]);
  return m;
}
constexpr uint32_t BTN_A_MASK = portMask(false), BTN_B_MASK = portMask(true);
constexpr uint32_t VBUS_BIT = PIN_BIT(PIN_VBUS_SENSE);
constexpr uint32_t PIEZO_BITS = PIN_BIT(PIN_PIEZO_A) | PIN_BIT(PIN_PIEZO_B);
constexpr uint32_t USB_BITS = PIN_BIT(PIN_USB_DM) | PIN_BIT(PIN_USB_DP);
static_assert(!PIN_IS_B(PIN_BTN_DOWN) && PIN_IS_B(PIN_VBUS_SENSE) && PIN_IS_B(PIN_BTN_B) && PIN_IS_B(PIN_BTN_UP),
              "the pins read here");

#define HINT_MS 3000      // the arrow, before a sleep with no USB
#define DONE_MS 1000      // the tick at least this long, before the restart into the new games
#define QUIET_MS 500      // ... and the computer quiet this long (macOS writes a file's
                          // extended attributes after its data: gone too soon, its copy ends in an error)
#define DONE_MAX_MS 5000  // ... or this long, whatever it does
#define CROSS_MS 2000     // a refused file
#define UNPLUG_MS 50      // USB gone this long: restart
#define B_MS 50           // B held this long, then let go: back to the games

/* SysTick at HCLK/8: 2 MHz once clockInit() has set the 16 MHz clock.
   Microseconds are the 64-bit count halved (its low 32 bits); milliseconds
   are counted up from them, so no 64-bit division (a library call, in
   flash) runs in the loop. */
DRIVE uint32_t nowUs() {
  uint32_t hi, lo;
  do {
    hi = SysTick->CNTH;
    lo = SysTick->CNTL;
  } while (hi != SysTick->CNTH);
  return (hi << 31) | (lo >> 1);
}

uint32_t msUs, msCount, msLeft;  // nowMs(): where it last looked, and the ms and us since
DRIVE uint32_t nowMs() {
  const uint32_t u = nowUs(), d = u - msUs + msLeft;
  msUs = u;
  msCount += d / 1000;
  msLeft = d % 1000;
  return msCount;
}

/* Always inlined: the drive's loop reads both every pass, and a copy of its own in flash (LTO's choice for a
   function the start-up calls too) would be a call into flash each time. */
#define PIN_READ static inline __attribute__((always_inline))
PIN_READ bool vbus() { return (R32_PB_PIN & VBUS_BIT) != 0; }
PIN_READ bool bHeld() { return !(R32_PB_PIN & PIN_BIT(PIN_BTN_B)); }

[[noreturn]] RAMFN void softwareReset() {
  __disable_irq();
  SYS_SAFE_ACCESS(R8_RST_WDOG_CTRL = (R8_RST_WDOG_CTRL & ~RB_WDOG_RST_EN) | RB_SOFTWARE_RESET;);
  for (;;) {
  }
}

[[noreturn]] void restart() {
  leds::off();
  usbmsc::end();
  softwareReset();
}

/* ---- the start-up's reads ---- */

/* What is held as the chip starts with USB there: VBUS first (the board's
   divider sets it: no wait), so a power-up on the cell alone costs nothing;
   with USB there, Down, B and Up (pull-ups, pressed = low) and VBUS read
   three times about 1 ms apart at the reset clock: from flash at the reset's
   flash timing an empty loop pass is about 30 us (simulator; the first
   version counted 1000 a read, 96 ms in all). HELD_DOWN / HELD_B for each
   held all three times; HELD_UP for Up down at any of them (it only keeps
   the drive shut: Up + Down is the self-test's chord). */
#define HELD_DOWN 1
#define HELD_B 2
#define HELD_UP 4

uint8_t heldWithUsb() {
  R32_PB_PD_DRV &= ~VBUS_BIT;
  R32_PB_PU &= ~VBUS_BIT;
  R32_PB_DIR &= ~VBUS_BIT;
  if (!vbus()) return 0;
  const uint32_t down = PIN_BIT(PIN_BTN_DOWN), b = PIN_BIT(PIN_BTN_B), up = PIN_BIT(PIN_BTN_UP);
  R32_PA_PD_DRV &= ~down;
  R32_PA_DIR &= ~down;
  R32_PA_PU |= down;
  R32_PB_PD_DRV &= ~(b | up);
  R32_PB_DIR &= ~(b | up);
  R32_PB_PU |= b | up;
  uint8_t held = HELD_DOWN | HELD_B;
  for (int k = 0; k < 3; k++) {
    for (volatile uint32_t i = 0; i < 32; i++) {
    }
    if (!vbus()) return 0;
    if (R32_PA_PIN & down) held &= ~HELD_DOWN;
    if (R32_PB_PIN & b) held &= ~HELD_B;
    if (!(R32_PB_PIN & up)) held |= HELD_UP;
  }
  return held;
}

/* The games complete and committed, read straight from flash (the start-up
   runs before the drive's code is in RAM, so not uf2::committed()): the
   header, then the end word, which only an image written to its end has. */
bool gamesCommitted() {
  const volatile uint32_t* w = (const volatile uint32_t*)KCAPP_HEADER;
  KcAppHeader h;
  uint32_t* d = (uint32_t*)&h;
  for (uint32_t i = 0; i < sizeof(h) / 4; i++) d[i] = w[i];
  if (!kcHeaderFits(h, FAMILY)) return false;
  return kcCommitted(h, *(const volatile uint32_t*)kcEndWordAt(h), FAMILY);
}

[[noreturn]] void startGames() {
  __disable_irq();
  ((void (*)(void))KCAPP_BASE)();
  for (;;) {
  }
}

/* ---- the drive ---- */

void pins() {
  /* As the games' hw::init(): buttons pulled up, VBUS a plain input, the
     piezo's ends low, D+/D- pulled down until USB takes them. */
  R32_PA_PD_DRV &= ~BTN_A_MASK;
  R32_PA_DIR &= ~BTN_A_MASK;
  R32_PA_PU |= BTN_A_MASK;
  R32_PB_PD_DRV &= ~BTN_B_MASK;
  R32_PB_DIR &= ~BTN_B_MASK;
  R32_PB_PU |= BTN_B_MASK;
  R32_PB_PD_DRV &= ~VBUS_BIT;
  R32_PB_PU &= ~VBUS_BIT;
  R32_PB_DIR &= ~VBUS_BIT;
  R32_PB_OUT &= ~PIEZO_BITS;
  R32_PB_PD_DRV &= ~PIEZO_BITS;
  R32_PB_DIR |= PIEZO_BITS;
  R32_PB_PU &= ~USB_BITS;
  R32_PB_DIR &= ~USB_BITS;
  R32_PB_PD_DRV |= USB_BITS;
}

DRIVE void sectorWrite(uint32_t lba, const uint8_t* s) { uf2::write(lba, s, nowMs()); }

const msc::Disk DISK = {ghostfat::BLOCKS, ghostfat::read, sectorWrite};

/* ---- INFO_UF2.TXT's last line: what became of the last file ---- */

struct Line {
  char s[ghostfat::STATUS_LEN + 1];
  uint32_t n = 0;
  Line& add(const char* t) {
    while (*t && n < ghostfat::STATUS_LEN) s[n++] = *t++;
    s[n] = 0;
    return *this;
  }
  Line& hex(uint32_t v, int digits = 8) {
    char t[9];
    for (int i = 0; i < digits; i++) t[i] = "0123456789ABCDEF"[(v >> (4 * (digits - 1 - i))) & 15];
    t[digits] = 0;
    return add(t);
  }
  Line& dec(int32_t v) {
    char t[12];
    int i = 11;
    const bool neg = v < 0;
    uint32_t u = neg ? 0u - (uint32_t)v : (uint32_t)v;
    t[i] = 0;
    do t[--i] = (char)('0' + u % 10), u /= 10;
    while (u);
    if (neg) t[--i] = '-';
    return add(t + i);
  }
};

void reportDone() {
  Line l;
  ghostfat::status(l.add("Last file: written and checked, ").dec((int32_t)uf2::total()).add(" blocks.").s);
}

void reportForeign() { ghostfat::status("Last file: refused, it is for another board."); }

void reportRefused() {
  static const char* const WHY[] = {
      "",
      "its addresses are outside the games' area, 0x4000-0x6FFFF.",
      "its blocks are not 256 bytes each.",
      "it is too big for the games' area.",
      "the flash did not take it",
      "it has no KC-USB games header for this board.",
      "it is damaged, or made for an older bootloader (its sum is wrong).",
  };
  Line l;
  l.add("Last file: refused at block ").dec((int32_t)uf2::done()).add(" of ").dec((int32_t)uf2::total());
  l.add(", ").add(WHY[uf2::why() < sizeof(WHY) / sizeof(WHY[0]) ? uf2::why() : 0]);
  if (uf2::why() == uf2::WHY_FLASH) {
    const uf2::Fail f = uf2::fail();
    const bootflash::EraseStats& e = bootflash::lastErase;
    l.add(" at ").hex(f.addr, 5).add(": read ").hex(f.got).add(", wanted ").hex(f.want);
    l.add("; erase: status ").hex(e.status, 2).add(", 4 KB busy ").dec(e.sectorBusy);
    if (e.pages) l.add(", ").dec(e.pages).add(" pages busy ").dec(e.pageBusy);
    l.add(".");
  }
  ghostfat::status(l.s);
}

/* No USB: asleep until it comes, or until a button (a reset, the start-up
   again). The games' deep sleep (src/hw_ch592.cpp deepSleep(), after WCH's
   LowPower_Sleep), all RAM kept; edge interrupts, each armed away from the
   level its pin is at; the GPIO interrupt resets the chip. */
#define PWR_PLAN_MUST_0010 (2 << 11)

RAMFN void deepSleep() {
  SYS_SAFE_ACCESS(R8_BAT_DET_CTRL = 0;);
  SYS_SAFE_ACCESS(R8_XT32M_TUNE = (R8_XT32M_TUNE & 0xFC) | 0x03;);
  SYS_SAFE_ACCESS(R16_POWER_PLAN &= ~RB_XT_PRE_EN;);
  NVIC->SCTLR |= (1 << 2);  // WFI = deep sleep
  const uint16_t plan = (R16_POWER_PLAN & (RB_PWR_DCDC_EN | RB_PWR_DCDC_PRE)) | RB_PWR_PLAN_EN | RB_PWR_CORE |
                        RB_PWR_RAM2K | RB_PWR_RAM24K | PWR_PLAN_MUST_0010;
  SYS_SAFE_ACCESS(R8_SLP_POWER_CTRL |= RB_RAM_RET_LV; R16_POWER_PLAN = plan;);
  SYS_SAFE_ACCESS(R8_PLL_CONFIG |= (1 << 5););
  __enable_irq();
  __WFI();
  asm volatile("nop\nnop");
  softwareReset();  // woke (if the interrupt didn't reset first)
}

inline uint16_t pbIntBits(uint32_t pins) {
  return (uint16_t)(pins | ((pins & (PIN_BIT(PB22) | PIN_BIT(PB23))) >> 14));  // PB22/23 report on bits 8/9
}

[[noreturn]] void sleepUntilPlugged() {
  leds::park();
  SYS_SAFE_ACCESS(R8_CK32K_CONFIG &= ~(RB_CLK_OSC32K_XT | RB_CLK_XT32K_PON); R8_CK32K_CONFIG |= RB_CLK_INT32K_PON;);
  SYS_SAFE_ACCESS(R8_SLP_WAKE_CTRL |= RB_SLP_GPIO_WAKE | RB_WAKE_EV_MODE;);
  __disable_irq();
  const uint32_t a = BTN_A_MASK, b = BTN_B_MASK | VBUS_BIT;
  const uint32_t pa = R32_PA_PIN, pb = R32_PB_PIN;
  R32_PA_OUT = (R32_PA_OUT & ~a) | (~pa & a);  // on an input OUT picks the edge: 0 falling, 1 rising
  R32_PB_OUT = (R32_PB_OUT & ~b) | (~pb & b);
  R16_PA_INT_MODE |= (uint16_t)a;
  R16_PB_INT_MODE |= pbIntBits(b);
  R16_PA_INT_IF = 0xFFFF;
  R16_PB_INT_IF = 0xFFFF;
  NVIC_ClearPendingIRQ(GPIOA_IRQn);
  NVIC_ClearPendingIRQ(GPIOB_IRQn);
  R16_PA_INT_EN = (uint16_t)a;
  R16_PB_INT_EN = pbIntBits(b);
  NVIC_EnableIRQ(GPIOA_IRQn);
  NVIC_EnableIRQ(GPIOB_IRQn);
  if (((R32_PA_PIN ^ pa) & a) || ((R32_PB_PIN ^ pb) & b)) softwareReset();  // moved while arming
  deepSleep();
  softwareReset();
}

/* The drive's loop: USB polled, the file's progress, the pictures, the
   ways out. In RAM, and never inlined: LTO would put it, and all it
   inlines, into drive() in flash (a function goes where its caller is). */
DRIVE __attribute__((noinline)) [[noreturn]] void driveLoop() {
  uint32_t unplugAt = 0, bAt = 0, doneAt = 0, crossUntil = 0;
  uint32_t cmds = msc::commands(), cmdAt = nowMs();
  bool unplugged = false, bDown = false;
  uf2::State reported = uf2::IDLE;
  uint8_t shown = 0xFF;                 // 0 the arrow, 1 the pile, 2 the tick, 3 the cross
  uint32_t shownN = 0xFFFFFFFF, shownDrop = 0xFFFFFFFF;
  uint32_t dropN = 0xFFFFFFFF, dropAt = 0;  // the drop: for which pixel, and since when
  leds::Picture pic;
  for (;;) {
    usbmsc::poll();
    const uint32_t ms = nowMs();
    if (msc::commands() != cmds) cmds = msc::commands(), cmdAt = ms;
    uf2::tick(ms);
    const uf2::State st = uf2::state();
    if (uf2::takeForeign() && st == uf2::IDLE) {  // a file for another board
      if ((int32_t)(crossUntil - ms) <= 0) reportForeign();
      crossUntil = ms + CROSS_MS;
    }
    if (st != reported) {
      if (st == uf2::REFUSED) reportRefused();
      if (st == uf2::DONE) reportDone();
      reported = st;
    }

    /* The picture: only built again when it changes. The pile grows as the
       pages go in; a drop falls onto it where the next one lands. */
    uint8_t want = st == uf2::WRITING ? 1 : st == uf2::DONE ? 2 : st == uf2::REFUSED ? 3 : 0;
    if (want == 0 && (int32_t)(crossUntil - ms) > 0) want = 3;
    if (want == 1) {
      const uint32_t n = leds::level(uf2::done(), uf2::total());
      if (n != dropN) dropN = n, dropAt = ms;
      uint8_t x = 0, y = 0;
      const uint32_t at = leds::drop(n, ms - dropAt, x, y) ? (uint32_t)y * 16 + x : 0xFFFF;
      if (shown != 1 || n != shownN || at != shownDrop) {
        leds::pile(pic, n);
        if (at != 0xFFFF) pic[y] |= (uint16_t)(1u << x);
        leds::show(pic);
        shownN = n, shownDrop = at;
      }
    } else if (want != shown) {
      leds::show(want == 2 ? leds::TICK : want == 3 ? leds::CROSS : leds::WAIT);
    }
    shown = want;

    if (st == uf2::DONE) {
      if (!doneAt) doneAt = ms | 1;
      if (ms - doneAt >= DONE_MS && (ms - cmdAt >= QUIET_MS || ms - doneAt >= DONE_MAX_MS)) restart();
    }
    if (!vbus()) {
      if (!unplugged) unplugged = true, unplugAt = ms;
      if (ms - unplugAt >= UNPLUG_MS) restart();
    } else {
      unplugged = false;
    }
    /* B, pressed and let go (held at a start-up, B is WCH's rescue). */
    if (bHeld()) {
      if (!bDown) bDown = true, bAt = ms;
    } else {
      if (bDown && ms - bAt >= B_MS && st == uf2::IDLE && uf2::committed(&bootflash::port, FAMILY)) restart();
      bDown = false;
    }
  }
}

/* The drive's code into RAM (the .drive section's bytes, from where the
   linker put them in flash). */
extern "C" uint32_t _drive_lma[], _drive_vma_start[], _drive_vma_end[];
void driveToRam() {
  const uint32_t* s = _drive_lma;
  for (uint32_t* d = _drive_vma_start; d < _drive_vma_end;) *d++ = *s++;
  asm volatile("fence.i" ::: "memory");
}

/* usbAtStart: whether the start-up saw USB (and so read what was held). */
[[noreturn]] void drive(bool usbAtStart) {
  driveToRam();
  clockInit();  // the crystal's 16 MHz (chip.h), the PLL powered
  pins();
  /* USB came since the start-up looked (a button woke the chip on the way,
     as when B or Down is held and then the cable goes in): the start-up
     again, which reads what is held with USB there. */
  if (vbus() && !usbAtStart) softwareReset();
  leds::begin();
  __enable_irq();  // the scan's timer interrupt
  uf2::begin(&bootflash::port, FAMILY);
  msc::begin(&DISK);
  msUs = nowUs();

  if (!vbus()) {
    leds::show(leds::WAIT);
    const uint32_t t0 = nowMs();
    while (nowMs() - t0 < HINT_MS) {
      if (vbus()) restart();  // USB came: the start-up again, as above
    }
    sleepUntilPlugged();
  }

  usbmsc::begin();
  driveLoop();
}

}  // namespace

/* The wake from sleepUntilPlugged(): a reset, from RAM (straight after a
   wake the flash may not be ready). */
KC_ISR __attribute__((section(".highcode"))) void GPIOA_IRQHandler(void) { softwareReset(); }
KC_ISR __attribute__((section(".highcode"))) void GPIOB_IRQHandler(void) { softwareReset(); }

int main() {
  const uint8_t keep = R8_GLOB_RESET_KEEP;
  if (keep) R8_GLOB_RESET_KEEP = 0;
  const bool usb = vbus();
  const uint8_t held = heldWithUsb();
  if (held & HELD_B) {
    clockInit();  // as the games are when they jump: 16 MHz, the flash's timing set
    if (bootrom::fits()) bootrom::enter();
  }
  const bool open = keep == KCBOOT_KEEP_DRIVE || (held & (HELD_DOWN | HELD_UP)) == HELD_DOWN;
  if (!open && gamesCommitted()) startGames();
  drive(usb);
}
