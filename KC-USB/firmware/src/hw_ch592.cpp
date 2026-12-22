/*
 * hw_ch592.cpp — the chip-specific services on the CH592X (see hw.h).
 *
 * The sleep sequence and the GPIO interrupt mapping follow WCH's own
 * CH592 drivers (openwch/ch592, CH59x_pwr.c LowPower_Sleep and
 * CH59x_gpio.c GPIOB_ITModeCfg). The flash's erase and program commands
 * are src/flashctl.cpp's.
 */
#include "hw.h"
#include "kcapi.h"  // KC_API, kcabi.h's library

#include "keep.h"

#include "board.h"
#include "flashctl.h"
#include "kcboot.h"
#include "kcrom.h"
#include "updater.h"

namespace {

constexpr uint32_t BTN_PIN[6] = {PIN_BTN_UP,    PIN_BTN_DOWN, PIN_BTN_LEFT,
                                 PIN_BTN_RIGHT, PIN_BTN_A,    PIN_BTN_B};
constexpr uint32_t LINE_PIN[N_LINES] = LINE_PINS;

constexpr uint32_t portMask(const uint32_t* pins, int n, bool portB) {
  uint32_t m = 0;
  for (int i = 0; i < n; i++) {
    if (PIN_IS_B(pins[i]) == portB) m |= PIN_BIT(pins[i]);
  }
  return m;
}

constexpr uint32_t BTN_A_MASK = portMask(BTN_PIN, 6, false);
constexpr uint32_t BTN_B_MASK = portMask(BTN_PIN, 6, true);
constexpr uint32_t LINE_A_MASK = portMask(LINE_PIN, N_LINES, false);
constexpr uint32_t LINE_B_MASK = portMask(LINE_PIN, N_LINES, true);
static_assert(kcrom::LINES_A == LINE_A_MASK && kcrom::LINES_B == LINE_B_MASK, "kcrom.h floats every matrix line");
static_assert(LINE_PIN[kcrom::BAR_CATHODE] == PA15 && kcrom::LIGHT_CATHODE == PIN_BIT(PA15),
              "the rescue light's cathode: L6 = PA15");
constexpr uint32_t USB_B_MASK = PIN_BIT(PIN_USB_DM) | PIN_BIT(PIN_USB_DP);
constexpr uint32_t PIEZO_B_MASK = PIN_BIT(PIN_PIEZO_A) | PIN_BIT(PIN_PIEZO_B);

/* The PB interrupt registers are 16 bits: PB22/PB23 report on bits 8/9. */
inline uint16_t pbIntBits(uint32_t pins) {
  return (uint16_t)(pins | ((pins & (PIN_BIT(PB22) | PIN_BIT(PB23))) >> 14));
}

/* R16_POWER_PLAN bits 13..10 "must write 0010" (WCH: 2 << 11). */
#define PWR_PLAN_MUST_0010 (2 << 11)

/* The 64-bit count is two 32-bit registers, read one after the other: if
   the low word rolls over in between, the halves don't belong together
   (a jump of 36 minutes). Read high, low, high again until the high word
   holds still. */
__attribute__((always_inline)) inline uint64_t sysTick() {
  uint32_t hi, lo;
  do {
    hi = SysTick->CNTH;
    lo = SysTick->CNTL;
  } while (hi != SysTick->CNTH);
  return ((uint64_t)hi << 32) | lo;
}

void delayTicks(uint32_t n) {
  uint64_t end = sysTick() + n;
  while ((int64_t)(sysTick() - end) < 0) {
  }
}

/* Code that runs straight after a sleep's wake lives in RAM, as WCH's
   LowPower_Sleep (__HIGH_CODE) does: the power plan doesn't keep the flash
   powered (no RB_PWR_XROM), and WCH's note says the code right after the
   wake must not run from flash. */
#define RAMCODE __attribute__((section(".highcode"), noinline, used))

/* About 6 cycles a turn, no SysTick: 200 turns is about 75 us at 16 MHz. */
RAMCODE void spin(uint32_t n) {
  for (volatile uint32_t i = 0; i < n; i++) {
  }
}

/* The core's state that this sleep loses. Measured on a CH592F
   (sleep lab, 2026-11-11): SysTick comes back with CTLR = 0 and its count
   reset, and never starts by itself (WCH's code never notices: its delays
   are counted loops, its examples don't use SysTick). Writing CTLR again
   restarts it; sleepUntilChange() carries the time over (tickOffset).
   The interrupt enables (PFIC) were kept (measured the same day); they're
   put back anyway if ever lost, since the GPIO and sound interrupts are
   enabled only at start-up. */
struct CoreState {
  uint32_t stk, ie0, ie1;
};

RAMCODE void coreBack(const CoreState& c) {
  if (SysTick->CTLR != c.stk) SysTick->CTLR = c.stk;
  if (NVIC->ISR[0] != c.ie0) NVIC->IENR[0] = c.ie0;
  if (NVIC->ISR[1] != c.ie1) NVIC->IENR[1] = c.ie1;
}

/* WCH's LowPower_Sleep for the CH592, keeping all 26 KB of RAM (the
   program carries on after wake). RAM2K alone would save about 0.7 uA
   but needs .data/.bss/.highcode moved into that block. Then SysTick
   back (coreBack).

   Interrupts are on for the WFI itself, as in WCH's examples: this core
   (QingKe V4) only leaves WFI for an interrupt it can take. With them off,
   a pending, enabled GPIO interrupt never woke a CH592F, from any
   sleep, idle included; with them on it always did (sleep lab,
   2026-11-11). The GPIO ISRs (in RAM) run straight after the wake. */
RAMCODE void deepSleep() {
  const uint16_t keep = RB_PWR_RAM2K | RB_PWR_RAM24K;
  const CoreState core = {SysTick->CTLR, NVIC->ISR[0], NVIC->ISR[1]};

  SYS_SAFE_ACCESS_IRQ_OFF(R8_BAT_DET_CTRL = 0;);  // voltage monitor off
  SYS_SAFE_ACCESS_IRQ_OFF(R8_XT32M_TUNE = (R8_XT32M_TUNE & 0xFC) | 0x03;);  // HSE bias 150% to restart
  SYS_SAFE_ACCESS_IRQ_OFF(R16_POWER_PLAN &= ~RB_XT_PRE_EN;);

  NVIC->SCTLR |= (1 << 2);  // WFI = deep sleep
  uint16_t plan = (R16_POWER_PLAN & (RB_PWR_DCDC_EN | RB_PWR_DCDC_PRE)) |
                  RB_PWR_PLAN_EN | RB_PWR_CORE | keep | PWR_PLAN_MUST_0010;
  SYS_SAFE_ACCESS_IRQ_OFF(R8_SLP_POWER_CTRL |= RB_RAM_RET_LV; R16_POWER_PLAN = plan;);
  SYS_SAFE_ACCESS_IRQ_OFF(R8_PLL_CONFIG |= (1 << 5););

  __enable_irq();
  __WFI();
  asm volatile("nop\nnop");
  __disable_irq();

  SYS_SAFE_ACCESS_IRQ_OFF(R16_POWER_PLAN &= ~RB_PWR_PLAN_EN;);
  SYS_SAFE_ACCESS_IRQ_OFF(R16_POWER_PLAN &= ~RB_XT_PRE_EN;);
  SYS_SAFE_ACCESS_IRQ_OFF(R8_PLL_CONFIG &= ~(1 << 5););
  spin(200);  // WCH's DelayUs(20), without SysTick
  coreBack(core);
  NVIC->SCTLR &= ~(1 << 2);
  SYS_SAFE_ACCESS_IRQ_OFF(R8_XT32M_TUNE = (R8_XT32M_TUNE & 0xFC) | 0x01;);  // bias back to 100%
}

/* Added to SysTick's count by ticks(): if a sleep restarts the count, the
   time carries on from where it was instead of going back. */
uint64_t tickOffset;

}  // namespace

/* An exception (a bad address, a bad instruction, a stray ecall): note its
   cause and where (keep.h) and wait for the watchdog, which restarts the
   board to the menu; the VERSION setting then says what it was. Without these,
   start.S's weak names are a loop that notes nothing. In RAM: it mustn't
   depend on the flash. */
__attribute__((section(".highcode"), noinline, noreturn)) static void faultNote() {
  uint32_t* k = hw::keepArea();
  uint32_t v;
  asm volatile("csrr %0, mcause" : "=r"(v));
  k[keep::W_CAUSE] = v;
  asm volatile("csrr %0, mepc" : "=r"(v));
  k[keep::W_EPC] = v;
  asm volatile("csrr %0, mtval" : "=r"(v));
  k[keep::W_TVAL] = v;
  k[keep::W_FAULT] = keep::FAULT_MAGIC;
  for (;;) {
  }
}
#define KC_FAULT(name) \
  extern "C" __attribute__((section(".highcode"), used, externally_visible)) void name(void) { faultNote(); }
KC_FAULT(HardFault_Handler)
KC_FAULT(NMI_Handler)
KC_FAULT(Ecall_M_Mode_Handler)
KC_FAULT(Ecall_U_Mode_Handler)
KC_FAULT(Break_Point_Handler)

/* Armed only while asleep: the wake is this interrupt, taken straight
   after the WFI (deepSleep() sleeps with interrupts on). They only clear
   the flag and leave the pin armed: an edge landing between interrupts
   going on and the WFI runs this first, and the sleep must still end at
   the next edge (sleepUntilChange() disarms after the wake). Edge
   interrupts don't fire again until the next edge. In RAM, as WCH's PM
   example has them: they run before the flash is back. */
KC_ISR __attribute__((section(".highcode"))) void GPIOA_IRQHandler(void) { R16_PA_INT_IF = 0xFFFF; }
KC_ISR __attribute__((section(".highcode"))) void GPIOB_IRQHandler(void) { R16_PB_INT_IF = 0xFFFF; }

/* ------------------------------------------------------------------ *
 *  The RTC (every build since 2026-11-13: the clock, wall.h)          *
 * ------------------------------------------------------------------ */

namespace {

/* The RTC counts the 32 kHz clock (the LSI here: the LSE's pins are matrix
   lines) in one 32-bit count: the low 16 bits are R16_RTC_CNT_32K, the
   high 16 bits R16_RTC_CNT_2S (one step every 65536 counts), which comes
   round after a day (43200 steps): it wraps at HW_RTC_WRAP (datasheet
   6.4.4; WCH's RTC_GetCycle32k and RTC_TRIGFunCfg). Read until two reads
   agree: the halves change at different moments. */
static_assert(HW_RTC_WRAP == RTC_MAX_COUNT, "hw.h's wrap is the chip's");
__attribute__((always_inline)) inline uint32_t rtcRead() {
  uint32_t v;
  do {
    v = R32_RTC_CNT_32K;
  } while (v != R32_RTC_CNT_32K);
  return v;
}

__attribute__((always_inline)) inline uint32_t rtcPlus(uint32_t t, uint32_t d) {
  t += d;
  return t >= HW_RTC_WRAP ? t - HW_RTC_WRAP : t;
}

/* The trigger's match came (the wake was the RTC's). */
volatile uint8_t rtcWoke;

/* The trigger due in d counts, its interrupt on (the chip wakes only for
   an interrupt it can take, as with the GPIO's). */
void rtcArm(uint32_t d) {
  if (d < 33) d = 33;  // at least 1 ms ahead: never already past
  if (d > HW_RTC_WRAP / 2) d = HW_RTC_WRAP / 2;
  rtcWoke = 0;
  R8_RTC_FLAG_CTRL = RB_RTC_TRIG_CLR;
  uint32_t t = rtcPlus(rtcRead(), d);
  /* The mode register is written whole: its two LOAD bits read back as
     1 at reset, and writing a 1 there would load R32_RTC_TRIG into the
     count. */
  SYS_SAFE_ACCESS(R8_SLP_WAKE_CTRL |= RB_SLP_RTC_WAKE;);
  SYS_SAFE_ACCESS(R32_RTC_TRIG = t;);
  SYS_SAFE_ACCESS(R8_RTC_MODE_CTRL = (uint8_t)((R8_RTC_MODE_CTRL & (RB_RTC_TMR_MODE | RB_RTC_TMR_EN)) |
                                                RB_RTC_TRIG_EN););
  NVIC_ClearPendingIRQ(RTC_IRQn);
  NVIC_EnableIRQ(RTC_IRQn);
}

/* Trigger off, its interrupt off and cleared; whether it had fired. */
bool rtcDisarm() {
  NVIC_DisableIRQ(RTC_IRQn);
  bool fired = rtcWoke || (R8_RTC_FLAG_CTRL & RB_RTC_TRIG_FLAG);
  SYS_SAFE_ACCESS(R8_RTC_MODE_CTRL = (uint8_t)(R8_RTC_MODE_CTRL & (RB_RTC_TMR_MODE | RB_RTC_TMR_EN)););
  R8_RTC_FLAG_CTRL = RB_RTC_TRIG_CLR;
  NVIC_ClearPendingIRQ(RTC_IRQn);
  rtcWoke = 0;
  return fired;
}

/* SysTick's ticks over `cycles` of the LSI's, from one edge of its count
   to another. In RAM (a turn of the loop is about 0.5 us there, against
   several from flash), so an edge is seen within a SysTick tick or so; the
   low half of the count is enough (the edges are 30 us apart), read
   twice until two reads agree. 0 if it stops counting for ~0.1 s. */
RAMCODE uint32_t lsiTicks(uint16_t cycles) {
  volatile uint16_t* cnt = (volatile uint16_t*)&R16_RTC_CNT_32K;
  uint32_t guard = 400000;  // turns: well past 0.1 s
  uint16_t a, b;
  do {
    a = *cnt;
    b = *cnt;
  } while (a != b);
  uint16_t c0 = a;
  do {  // the next edge
    a = *cnt;
    b = *cnt;
    if (!--guard) return 0;
  } while (a != b || a == c0);
  uint32_t t0 = SysTick->CNTL;
  uint16_t end = (uint16_t)(a + cycles);
  do {
    a = *cnt;
    b = *cnt;
    if (!--guard) return 0;
  } while (a != b || (int16_t)(a - end) < 0);
  return SysTick->CNTL - t0;
}

}  // namespace

/* Enabled only while a timed sleep is armed. Interrupts go on a moment
   before the WFI (deepSleep()): if the match lands in that moment, this
   runs first and the WFI would then wait for a button. So it sets the
   trigger again 1 ms on (33 counts): the WFI still ends. After a normal
   wake that second match is cancelled by rtcDisarm() before interrupts go
   on again. Safe access here is safe: the main code is in deepSleep()'s
   last instructions or asleep, never inside a safe-access sequence of its
   own. In RAM, like the GPIO's: it runs before the flash is back. */
KC_ISR __attribute__((section(".highcode"))) void RTC_IRQHandler(void) {
  R8_RTC_FLAG_CTRL = RB_RTC_TRIG_CLR;
  rtcWoke = 1;
  uint32_t t = rtcPlus(rtcRead(), 33);
  SYS_SAFE_ACCESS_IRQ_OFF(R32_RTC_TRIG = t;);
}

namespace hw {

void init() {
  clockInit();  // HSE/2 = 16 MHz (chip.h); SysTick already runs (start.S)

  /* The crystal is a 12 pF part: load = 10 pF + 2 pF * field. */
  SYS_SAFE_ACCESS(R8_XT32M_TUNE = (R8_XT32M_TUNE & ~RB_XT32M_C_LOAD) | (1 << 4););

  /* 32 kHz from the LSI; LSE off, because PA10/PA11 are matrix lines.
     The DC-DC stays off: VSW is tied to VDCID on this board. */
  SYS_SAFE_ACCESS(R8_CK32K_CONFIG &= ~(RB_CLK_OSC32K_XT | RB_CLK_XT32K_PON);
                  R8_CK32K_CONFIG |= RB_CLK_INT32K_PON;);

  /* The chip's supply monitor (its brown-out detect and the interrupt it can
     raise) off, from the start: nothing in this firmware acts on the cell's
     voltage. What is left is the chip's own
     power-on reset near 1.5 V, which no register switches off. */
  SYS_SAFE_ACCESS(R8_BAT_DET_CTRL = 0;);

  /* The radio's clock stopped from the start (the
     Bluetooth on only while a card uses it). link::begin() -> rphy_on()
     starts it for TENNIS FOR TWO and rphy_off() stops it again on the way
     out; nothing else in the firmware touches the radio. */
  SYS_SAFE_ACCESS(R8_SLP_CLK_OFF1 |= RB_SLP_CLK_BLE;);

  /* Matrix lines: Hi-Z, no pulls, until display::begin(). */
  R32_PA_PD_DRV &= ~LINE_A_MASK;
  R32_PA_PU &= ~LINE_A_MASK;
  R32_PA_DIR &= ~LINE_A_MASK;
  R32_PB_PD_DRV &= ~LINE_B_MASK;
  R32_PB_PU &= ~LINE_B_MASK;
  R32_PB_DIR &= ~LINE_B_MASK;

  /* Buttons: inputs with pull-ups (current flows only while pressed). */
  R32_PA_PD_DRV &= ~BTN_A_MASK;
  R32_PA_DIR &= ~BTN_A_MASK;
  R32_PA_PU |= BTN_A_MASK;
  R32_PB_PD_DRV &= ~BTN_B_MASK;
  R32_PB_DIR &= ~BTN_B_MASK;
  R32_PB_PU |= BTN_B_MASK;

  /* VBUS sense: plain input, the board's resistors set the level. */
  R32_PB_PD_DRV &= ~PIN_BIT(PIN_VBUS_SENSE);
  R32_PB_PU &= ~PIN_BIT(PIN_VBUS_SENSE);
  R32_PB_DIR &= ~PIN_BIT(PIN_VBUS_SENSE);

  /* USB D+/D-: unused by the app; pulled down so they never float. */
  R32_PB_PU &= ~USB_B_MASK;
  R32_PB_DIR &= ~USB_B_MASK;
  R32_PB_PD_DRV |= USB_B_MASK;

  /* Piezo: both ends low, 5 mA drive (sound.cpp toggles them). */
  R32_PB_CLR = PIEZO_B_MASK;
  R32_PB_PD_DRV &= ~PIEZO_B_MASK;
  R32_PB_DIR |= PIEZO_B_MASK;

  /* GPIO interrupts may wake the chip from sleep (armed in sleep only). */
  SYS_SAFE_ACCESS(R8_SLP_WAKE_CTRL |= RB_SLP_GPIO_WAKE | RB_WAKE_EV_MODE;);
  R16_PA_INT_EN = 0;
  R16_PB_INT_EN = 0;
  NVIC_EnableIRQ(GPIOA_IRQn);
  NVIC_EnableIRQ(GPIOB_IRQn);
}

KC_RAM uint64_t ticks() { return sysTick() + tickOffset; }

uint32_t rtcCount() { return rtcRead(); }

void rtcSample(uint32_t& count, uint64_t& tick) {
  uint32_t m = __get_MSTATUS();
  __disable_irq();
  count = rtcRead();
  tick = ticks();
  if (m & 0x8) __enable_irq();
}

uint32_t lsiMeasure(uint16_t cycles) {
  uint32_t m = __get_MSTATUS();
  __disable_irq();
  uint32_t t = lsiTicks(cycles);
  if (m & 0x8) __enable_irq();
  if (!t) return 0;
  /* mHz = cycles / (t / 2 MHz) * 1000 */
  return (uint32_t)(((uint64_t)cycles * HW_TICKS_PER_US * 1000000000ULL + t / 2) / t);
}

/* Button i's bit, from its port's pins (active low, inverted by the caller): a constant shift and mask, so
   buttons() reads no table (it runs from RAM every pass; BTN_PIN lies in flash). */
template <uint8_t I>
static inline __attribute__((always_inline)) uint32_t buttonBit(uint32_t pa, uint32_t pb) {
  constexpr uint32_t p = BTN_PIN[I], pin = p & 31u;
  return (((PIN_IS_B(p) ? pb : pa) >> pin) & 1u) << I;
}

KC_RAM uint8_t buttons() {
  const uint32_t pa = ~R32_PA_PIN, pb = ~R32_PB_PIN;  // active low
  return (uint8_t)(buttonBit<0>(pa, pb) | buttonBit<1>(pa, pb) | buttonBit<2>(pa, pb) | buttonBit<3>(pa, pb) |
                   buttonBit<4>(pa, pb) | buttonBit<5>(pa, pb));
}

KC_RAM bool vbus() { return (R32_PB_PIN & PIN_BIT(PIN_VBUS_SENSE)) != 0; }

void irqOff() { __disable_irq(); }
void irqOn() { __enable_irq(); }

/* The scan interrupts about 4000 times a second, and a pass of the main
   loop after each one ran from flash (8 cycles a word): the menu idled a
   third of the time (simulator, 2026-11-15). Nothing the loop looks at
   changes faster than a few milliseconds (the buttons are debounced over
   8 ms, a frame is 20 ms), so the wait goes on, in RAM, until HW_IDLE_US
   (2 ms since Q18 step 7b) have gone by since the last pass. With idleFine(true) every interrupt ends
   it, as before: the radio's answers are timed in tenths of a millisecond,
   and the test builds serve USB from the loop. */
}  // namespace hw

/* Set by the radio's interrupt (radio_phy.cpp): the main loop is wanted
   now, whatever idleFor() said. C linkage, its plain name. Only
   in the builds with the radio (the factory test's image stays as it
   was). */
#if KC_RADIO
extern "C" {
volatile uint8_t hw_idleWake;
}
#define IDLE_WOKEN() (hw_idleWake != 0)
#define IDLE_WOKEN_CLEAR() (hw_idleWake = 0)
#else
#define IDLE_WOKEN() false
#define IDLE_WOKEN_CLEAR() ((void)0)
#endif

namespace hw {

static uint32_t idleTicks = HW_IDLE_US * HW_TICKS_PER_US;  // the wait from the last return (0: every interrupt)
void idleFor(uint32_t us) { idleTicks = (us > 100000 ? 100000 : us) * HW_TICKS_PER_US; }
void idleFine(bool on) { idleFor(on ? 0 : HW_IDLE_US); }

RAMCODE void idle() {
  static uint32_t last;  // SysTick's low word at the last return
  if (!(R8_TMR0_INTER_EN & RB_TMR_IE_CYC_END)) return;  // display parked
  NVIC->SCTLR &= ~(1 << 2);  // WFI = idle, not deep sleep
  const uint32_t limit = idleTicks;
  /* The flag is looked at before each WFI too: set by an interrupt during
     the pass, it would otherwise wait for the next interrupt (up to a
     millisecond, the scan's longest pad). */
  while (!IDLE_WOKEN()) {
    __WFI();
    if ((uint32_t)(SysTick->CNTL - last) >= limit) break;
  }
  IDLE_WOKEN_CLEAR();
  last = SysTick->CNTL;
}

bool sleepUntilChange(uint8_t buttonMask, bool watchVbus, uint32_t wakeAfterCounts, bool settle) {
  uint32_t a = 0, b = 0;
  for (uint8_t i = 0; i < 6; i++) {
    if (!(buttonMask & (1 << i))) continue;
    if (PIN_IS_B(BTN_PIN[i])) b |= PIN_BIT(BTN_PIN[i]);
    else a |= PIN_BIT(BTN_PIN[i]);
  }
  if (watchVbus) b |= PIN_BIT(PIN_VBUS_SENSE);

  /* The other buttons: pull-up off, pull-down on, for the sleep. A pressed
     one pulls its pin to 0 V, so it draws nothing; released, the pull-down
     keeps it low. On an input R32_Px_PD_DRV is the pull-down (datasheet
     7.4), shared with the drive strength of outputs; none of these is one. */
  uint32_t offA = BTN_A_MASK & ~a, offB = BTN_B_MASK & ~b;
  R32_PA_PU &= ~offA;
  R32_PB_PU &= ~offB;
  R32_PA_PD_DRV |= offA;
  R32_PB_PD_DRV |= offB;

  /* Edge interrupts, each armed for the edge away from the level its pin
     is at now: on an input, OUT = 0 selects falling, 1 rising. Not level
     interrupts: on a CH592F a level interrupt never woke the chip,
     from any sleep, idle included, while an edge always did (2026-11-11). A
     change between this read and the arming makes no edge, so the pins
     are read again once armed: if one has moved, no sleep. */
  const uint64_t before = sysTick();
  uint32_t pa = R32_PA_PIN, pb = R32_PB_PIN;
  R32_PA_OUT = (R32_PA_OUT & ~a) | (~pa & a);
  R32_PB_OUT = (R32_PB_OUT & ~b) | (~pb & b);
  R16_PA_INT_MODE |= (uint16_t)a;
  R16_PB_INT_MODE |= pbIntBits(b);
  R16_PA_INT_IF = 0xFFFF;
  R16_PB_INT_IF = 0xFFFF;
  NVIC_ClearPendingIRQ(GPIOA_IRQn);
  NVIC_ClearPendingIRQ(GPIOB_IRQn);
  R16_PA_INT_EN = (uint16_t)a;
  R16_PB_INT_EN = pbIntBits(b);

  if (wakeAfterCounts) rtcArm(wakeAfterCounts);

  bool moved = ((R32_PA_PIN ^ pa) & a) || ((R32_PB_PIN ^ pb) & b);
  if (!moved) {
      deepSleep();  // on only around its WFI: the GPIO ISR (or the RTC's) is the wake
  }
  bool timed = wakeAfterCounts && rtcDisarm();

  R16_PA_INT_EN = 0;
  R16_PB_INT_EN = 0;
  R16_PA_INT_IF = 0xFFFF;
  R16_PB_INT_IF = 0xFFFF;
  NVIC_ClearPendingIRQ(GPIOA_IRQn);
  NVIC_ClearPendingIRQ(GPIOB_IRQn);

  /* Pull-ups back for reading: the pins charge through them (tens of kohm
     into a few pF: microseconds), so wait well past that. */
  R32_PA_PD_DRV &= ~offA;
  R32_PB_PD_DRV &= ~offB;
  R32_PA_PU |= offA;
  R32_PB_PU |= offB;

  /* If the sleep restarted SysTick's count, carry on from where it was. */
  const uint64_t now = sysTick();
  if (now < before) tickOffset += before - now;
  if (settle) delayTicks(100 * HW_TICKS_PER_US);
  return timed;
}

/* The watchdog counts Fsys/131072 (122 Hz at 16 MHz) and resets the chip
   when its 8-bit count overflows: about 2.1 s without a feed. */
void watchdogFeed() { R8_WDOG_COUNT = 0; }

void watchdogEnable(bool on) {
  R8_WDOG_COUNT = 0;
  if (on) {
    SYS_SAFE_ACCESS(R8_RST_WDOG_CTRL = (R8_RST_WDOG_CTRL & ~RB_SOFTWARE_RESET) | RB_WDOG_RST_EN;);
  } else {
    SYS_SAFE_ACCESS(R8_RST_WDOG_CTRL &= ~(RB_WDOG_RST_EN | RB_SOFTWARE_RESET););
  }
}

/* WCH's ADC_InterBATSampInit and ADC_ExcutSingleConver (CH59x_adc.c):
   channel 0Eh, the input buffer on, PGA -12 dB, where the datasheet's
   table 15-2 gives V = (ADC / 512 - 3) * Vref with Vref = VINTA = 1.05 V,
   about 2 mV a count. The touch-key block (R8_TKEY_CFG) is never powered
   here, so it needs no switching off. The first conversion after power-on
   is thrown away, then four are averaged. Each wait is bounded: this also
   runs with the watchdog off, so a dead ADC mustn't hang the wake. */
uint16_t supplyMv() {
  R8_ADC_CHANNEL = 0x0E;
  R8_ADC_CFG = RB_ADC_POWER_ON | RB_ADC_BUF_EN;  // -12 dB, CK32M / 10
  R8_ADC_CONVERT &= ~RB_ADC_PGA_GAIN2;
  uint32_t sum = 0;
  bool ok = true;
  for (uint8_t i = 0; i < 5 && ok; i++) {
    R8_ADC_CONVERT |= RB_ADC_START;
    uint16_t guard = 2000;  // a conversion is 17 ADC clocks, about 5 us
    while ((R8_ADC_CONVERT & RB_ADC_START) && --guard) {
    }
    ok = guard != 0;
    if (i) sum += R16_ADC_DATA & RB_ADC_DATA;
  }
  R8_ADC_CONVERT &= ~RB_ADC_START;
  R8_ADC_CFG = 0xA0;  // the reset value: power off (0.4 mA while on)
  if (!ok) return 0;
  int32_t mv = (int32_t)((sum * 1050 + 1024) / 2048) - 3150;  // sum = 4 readings
  return mv > 0 ? (uint16_t)mv : 0;
}

uint16_t supplyMvRunning() { return supplyMv(); }

/* RB_RESET_FLAG (R8_RESET_STATUS bits 2:0, datasheet 4.4): 010 = watchdog
   timeout reset (WTR). 110 = a local reset by waking (power-on reset
   during sleep) after a WTR: also the watchdog's. */
bool watchdogReset() {
  uint8_t flag = R8_RESET_STATUS & RB_RESET_FLAG;
  return flag == RST_FLAG_WTR || flag == (RST_FLAG_WTR | 4);
}

uint32_t entropy() {
  return (uint32_t)SysTick->CNT ^ ((uint32_t)R16_RTC_CNT_32K << 16) ^ R8_WDOG_COUNT;
}

}  // namespace hw

/* ------------------------------------------------------------------ *
 *  DataFlash and the library                                          *
 * ------------------------------------------------------------------ */

/* The windows: the saves' pages of the DataFlash, the library's part of the CodeFlash. The commands,
   with interrupts off meanwhile, are src/flashctl.cpp's (the bootloader's and the updater's too). */

namespace hw {

#if KC_API
const uint8_t* libData(uint32_t addr) { return (const uint8_t*)addr; }

static bool inLib(uint32_t addr, uint32_t len) {
  return addr >= KC_LIB_BASE && addr <= KC_LIB_END && len <= KC_LIB_END - addr;
}

/* The 256-byte page erase, as the saves' and the drive's fallback: only the pages a game needs, and
   every write after it is read back, so an erase that didn't take shows there. */
bool libErase(uint32_t addr) {
  if ((addr % 256) || !inLib(addr, 256)) return false;
  return flashctl::erase(addr, flashctl::PAGE_ERASE) >= 0;
}

int32_t libEraseSector(uint32_t addr) {
  if ((addr % 4096) || !inLib(addr, 4096)) return -1;
  return flashctl::erase(addr, flashctl::SECTOR_ERASE);
}

bool libWrite(uint32_t addr, const uint32_t* words, uint16_t nWords) {
  if ((addr & 3) || !inLib(addr, nWords * 4u)) return false;
  return flashctl::program(addr, words, nWords);
}
#endif

const uint8_t* flashData() { return (const uint8_t*)FLASHCTL_DATA_START; }

bool flashErasePage(uint16_t page) {
  if (page >= FLASH_PAGES) return false;
  return flashctl::erase(FLASHCTL_DATA_START + (uint32_t)page * SAVE_PAGE_SIZE, flashctl::PAGE_ERASE) >= 0;
}

bool flashWrite(uint32_t offset, const uint32_t* words, uint16_t nWords) {
  const uint32_t size = FLASH_PAGES * SAVE_PAGE_SIZE;
  if ((offset & 3) || offset > size || nWords * 4u > size - offset) return false;  // no offset + n: it wraps
  return flashctl::program(FLASHCTL_DATA_START + offset, words, nWords);
}

/* ------------------------------------------------------------------ *
 *  ROM bootloader                                                     *
 * ------------------------------------------------------------------ */

/* Shutdown (power plan without RB_PWR_CORE and with no RAM kept: WCH's
   LowPower_Shutdown(0)), the RTC's trigger as the wake: the wake is a
   global reset, "similar to that of power-on" (datasheet 4.1.5), then the
   ROM starts the firmware again. If the WFI returns, the shutdown did not
   happen: a software reset instead. In RAM, as deepSleep(). Only in the
   factory test firmware (the stock images stay as they were). */

/* The fingerprint of the bootloader the jump is written for: version 2.30,
   as on the chips the boards are built with, measured 2026-11-24.
   0 would mean every bootloader fits (the jump unchecked). */
#ifndef ROM_BOOT_SUM
#define ROM_BOOT_SUM KC_ROM_BOOT_SUM  // src/kcboot.h
#endif
/* Kept as a symbol in flash for the simulator, which serves a stand-in
   bootloader with this fingerprint (WCH's bytes aren't ours to ship). Its
   own section: a 4-byte constant would otherwise go to .srodata, which
   our linker script (src/ch592.ld) keeps in RAM; retain: --gc-sections keeps it. */
extern "C" __attribute__((used, retain, section(".rodata.kc_rom_boot_sum"))) const uint32_t kc_rom_boot_sum = ROM_BOOT_SUM;

/* Each 32-bit word of what the jump copies (kcrom.h's ROM_COPY_FROM and
   ROM_SIZE, so the two stay in step) times an odd weight, 2i + 1, added
   up: a changed word changes it, and so do two words swapped. */
uint32_t romBootloaderSum() {
  const volatile uint32_t* w = (const volatile uint32_t*)kcrom::ROM_COPY_FROM;
  uint32_t sum = 0;
  for (uint32_t i = 0; i < kcrom::ROM_SIZE / 4; i++) sum += w[i] * (2 * i + 1);
  return sum;
}

bool romBootloaderFits() {
  return kc_rom_boot_sum == 0 || romBootloaderSum() == kc_rom_boot_sum;
}

/* Everything quiet before the chip changes hands: no interrupts, no
   watchdog (or it resets the next owner 2 s in), the matrix dark, the
   piezo's ends low. */
static void quiet() {
  irqOff();
  watchdogEnable(false);
  R8_TMR0_CTRL_MOD = RB_TMR_ALL_CLEAR;
  R8_TMR1_CTRL_MOD = RB_TMR_ALL_CLEAR;
  R8_TMR0_INTER_EN = 0;
  R8_TMR1_INTER_EN = 0;
  NVIC_DisableIRQ(TMR0_IRQn);
  NVIC_DisableIRQ(TMR1_IRQn);
  NVIC_DisableIRQ(GPIOA_IRQn);
  NVIC_DisableIRQ(GPIOB_IRQn);
  R32_PA_DIR &= ~LINE_A_MASK;  // matrix dark
  R32_PB_DIR &= ~LINE_B_MASK;
  R32_PB_CLR = PIEZO_B_MASK;
}

void enterRomBootloader() {
  quiet();
  R32_PB_PD_DRV &= ~USB_B_MASK;  // hand D+/D- over clean
  kcrom::jump();  // the copy, its patches, the bootloader's start-up (kcrom.h)
  for (;;) {
  }
}

void enterDrive() {
  quiet();
  R8_GLOB_RESET_KEEP = KCBOOT_KEEP_DRIVE;  // a software reset leaves it; the bootloader reads it
  SYS_SAFE_ACCESS(R8_RST_WDOG_CTRL |= RB_SOFTWARE_RESET;);
  for (;;) {
  }
}

void restart() {
  quiet();  // the watchdog's reset off with it: a software reset happens only then (datasheet, RB_RESET_FLAG)
  NVIC_DisableIRQ(USB_IRQn);
  R8_GLOB_RESET_KEEP = 0;  // nothing asked of the bootloader: it starts the games
  SYS_SAFE_ACCESS(R8_RST_WDOG_CTRL |= RB_SOFTWARE_RESET;);
  for (;;) {
  }
}

#if KC_BOOT && KC_USB_LINK
/* The updater (updater/updater.h), in flash: src/updater_blob.S (word-aligned). */
extern "C" const uint32_t kc_updater[], kc_updater_end[];

static const KcUpdHeader& updHeader() { return *(const KcUpdHeader*)kc_updater; }

bool updaterReady() {
  const KcUpdHeader& h = updHeader();
  uint32_t sp;
  asm volatile("mv %0, sp" : "=r"(sp));
  return h.magic == KCUPD_MAGIC && h.imageEnd - KCUPD_BASE == 4 * (uint32_t)(kc_updater_end - kc_updater) &&
         h.ramEnd <= KCUPD_RAM_MAX && sp > h.ramEnd + 1024;  // the copy and the USB block's writes stay under the stack
}

void runUpdater(uint32_t length, uint32_t sum, uint32_t family) {
  const KcUpdHeader& h = updHeader();
  quiet();  // no interrupts, no watchdog (the updater starts its own), the matrix dark, the piezo low
  NVIC_DisableIRQ(USB_IRQn);  // the port stays on the bus: the updater polls it
  R16_UEP0_DMA = (uint16_t)h.ep0;  // a packet landing during the copy goes where the updater will look
  R16_UEP2_DMA = (uint16_t)h.ep2;
  /* A plain loop, here in flash: memcpy and everything else in .highcode live in the RAM this overwrites. */
  const uint32_t* s = kc_updater;
  volatile uint32_t* d = (volatile uint32_t*)KCUPD_BASE;
  const uint32_t n = (h.imageEnd - KCUPD_BASE) / 4;
  for (uint32_t i = 0; i < n; i++) d[i] = s[i];
  asm volatile("fence.i" ::: "memory");
  ((void (*)(uint32_t, uint32_t, uint32_t))h.entry)(length, sum, family);
  for (;;) {
  }
}
#endif

void uid(uint8_t out[8]) {
  const volatile uint8_t* u = (const volatile uint8_t*)0x7F018;  // plain loads read it (kcrom.h, patch 2)
  for (uint8_t i = 0; i < 8; i++) out[i] = u[i];
}

uint32_t imageSum() {
#if KC_BOOT
  const volatile KcAppHeader* h = (const volatile KcAppHeader*)KCAPP_HEADER;
  return h->magic == KCAPP_MAGIC ? h->sum : 0;
#else
  return 0;
#endif
}

}  // namespace hw
