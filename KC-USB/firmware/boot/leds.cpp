/*
 * leds.cpp — the bootloader's pictures (see leds.h).
 *
 * One line at a time, as the games' display does, without its levels: the
 * line's anode driven high, the lit LEDs' cathodes driven low, the other
 * lines left floating with no pull-down (on an input PD_DRV is a pull-down,
 * which would light LEDs faintly). Between lines every line is driven low
 * for an instant to drain the charge left on floating pins (ghosts). The
 * driven lines use the 20 mA class, as the games do (board.h). The
 * bootloader shows pictures only on USB power, apart from a few seconds'
 * hint before it sleeps. In the bootloader it runs from RAM with the rest of
 * the drive (DRIVE, ram.h).
 */
#include "leds.h"

#include <string.h>

#include "board.h"
#include "ram.h"

namespace leds {

namespace {

/* Display.cpp's LED_MAP (the KC144's table): LED i = x * 12 + y lights
   with line .a high and line .c low. test/test_boot.cpp checks the two
   tables agree. */
struct LedMap {
  uint8_t a, c;
};
const LedMap LED_MAP[MATRIX_W * MATRIX_H] = {
    {1, 0},  {0, 1},  {0, 2},  {0, 3},  {0, 4},  {0, 5},  {0, 6},  {0, 7},  {0, 8},  {0, 9},  {0, 10},  {0, 11},
    {2, 0},  {2, 1},  {1, 2},  {1, 3},  {1, 4},  {1, 5},  {1, 6},  {1, 7},  {1, 8},  {1, 9},  {1, 10},  {1, 11},
    {3, 0},  {3, 1},  {3, 2},  {2, 3},  {2, 4},  {2, 5},  {2, 6},  {2, 7},  {2, 8},  {2, 9},  {2, 10},  {2, 11},
    {4, 0},  {4, 1},  {4, 2},  {4, 3},  {3, 4},  {3, 5},  {3, 6},  {3, 7},  {3, 8},  {3, 9},  {3, 10},  {3, 11},
    {5, 0},  {5, 1},  {5, 2},  {5, 3},  {5, 4},  {4, 5},  {4, 6},  {4, 7},  {4, 8},  {4, 9},  {4, 10},  {4, 11},
    {6, 0},  {6, 1},  {6, 2},  {6, 3},  {6, 4},  {6, 5},  {5, 6},  {5, 7},  {5, 8},  {5, 9},  {5, 10},  {5, 11},
    {7, 0},  {7, 1},  {7, 2},  {7, 3},  {7, 4},  {7, 5},  {7, 6},  {6, 7},  {6, 8},  {6, 9},  {6, 10},  {6, 11},
    {8, 0},  {8, 1},  {8, 2},  {8, 3},  {8, 4},  {8, 5},  {8, 6},  {8, 7},  {7, 8},  {7, 9},  {7, 10},  {7, 11},
    {9, 0},  {9, 1},  {9, 2},  {9, 3},  {9, 4},  {9, 5},  {9, 6},  {9, 7},  {9, 8},  {8, 9},  {8, 10},  {8, 11},
    {10, 0}, {10, 1}, {10, 2}, {10, 3}, {10, 4}, {10, 5}, {10, 6}, {10, 7}, {10, 8}, {10, 9}, {9, 10},  {9, 11},
    {11, 0}, {11, 1}, {11, 2}, {11, 3}, {11, 4}, {11, 5}, {11, 6}, {11, 7}, {11, 8}, {11, 9}, {11, 10}, {10, 11},
    {12, 0}, {12, 1}, {12, 2}, {12, 3}, {12, 4}, {12, 5}, {12, 6}, {12, 7}, {12, 8}, {12, 9}, {12, 10}, {12, 11},
};

constexpr uint16_t row(const char* s) {
  uint16_t r = 0;
  for (int x = 0; x < 12; x++)
    if (s[x] == '#') r |= (uint16_t)(1u << x);
  return r;
}

}  // namespace

/* An arrow down to the USB plug (the bottom edge): drop a file. */
const Picture WAIT = {
    row("............"), row(".....##....."), row(".....##....."), row(".....##....."),
    row(".....##....."), row(".##..##..##."), row("..##.##.##.."), row("...######..."),
    row("....####...."), row(".....##....."), row("............"), row(".##########."),
};

const Picture TICK = {
    row("............"), row("............"), row("..........#."), row(".........##."),
    row("........##.."), row(".......##..."), row(".#....##...."), row(".##..##....."),
    row("..####......"), row("...##......."), row("............"), row("............"),
};

/* The games' refusal cross (src/power.cpp): (2,2)-(9,9) and (9,2)-(2,9). */
const Picture CROSS = {
    row("............"), row("............"), row("..#......#.."), row("...#....#..."),
    row("....#..#...."), row(".....##....."), row(".....##....."), row("....#..#...."),
    row("...#....#..."), row("..#......#.."), row("............"), row("............"),
};

DRIVE void fromText(Picture out, const char* const rows[12]) {
  for (int y = 0; y < 12; y++) out[y] = row(rows[y]);
}

DRIVE uint32_t level(uint32_t done, uint32_t total) {
  if (!total) return 0;
  const uint32_t n = done < 0x1000000u ? done * 144 / total : 144;  // 32-bit: no library division
  return n < 144 ? n : 144;
}

/* Where pixel n of the pile goes: row 11 - n / 12, and in that row a column
   from ORDER, turned by 5 each row so no two rows fill alike. */
namespace {
const uint8_t ORDER[12] = {5, 9, 2, 7, 0, 11, 4, 8, 1, 10, 6, 3};
}

DRIVE void spot(uint32_t n, uint8_t& x, uint8_t& y) {
  const uint32_t r = n / 12;
  x = ORDER[(n % 12 + 5 * r) % 12];
  y = (uint8_t)(11 - r);
}

DRIVE void pile(Picture out, uint32_t n) {
  for (int y = 0; y < 12; y++) out[y] = 0;
  for (uint32_t k = 0; k < n && k < 144; k++) {
#if KC_UPDATER
    if (k % 12 == 0) service();  // the updater's scan is polled: the whole pile takes ~200 us
#endif
    uint8_t x, y;
    spot(k, x, y);
    out[y] |= (uint16_t)(1u << x);
  }
}

DRIVE bool drop(uint32_t n, uint32_t ms, uint8_t& x, uint8_t& y) {
  if (n >= 144) return false;
  uint8_t land;
  spot(n, x, land);
  const uint32_t fallen = ms / DROP_MS;
  y = (uint8_t)(fallen < land ? fallen : land);
  return true;
}

DRIVE void lines(uint8_t i, uint8_t& anode, uint8_t& cathode) {
  anode = LED_MAP[i].a;
  cathode = LED_MAP[i].c;
}

#ifndef KC_HOST

namespace {

constexpr uint32_t LINE_PIN[N_LINES] = LINE_PINS;
constexpr uint32_t mask(bool portB) {
  uint32_t m = 0;
  for (int i = 0; i < N_LINES; i++)
    if (PIN_IS_B(LINE_PIN[i]) == portB) m |= PIN_BIT(LINE_PIN[i]);
  return m;
}
constexpr uint32_t MASK_A = mask(false), MASK_B = mask(true);
static_assert(MASK_A == LINE_MASK_A_EXPECTED && MASK_B == LINE_MASK_B_EXPECTED, "the line map changed: board.h");

#define LINE_US 300  // 13 lines: 3.9 ms a frame, 256 frames a second
#define TMR_TICKS_PER_US 16  // TMR0 counts at Fsys, 16 MHz (chip.h, KC_FSYS_HZ)
static_assert(KC_FSYS_HZ == TMR_TICKS_PER_US * 1000000, "the clock changed");

/* For each anode line: the lines it drives (itself and its lit cathodes),
   and the anode's own bit, per port. Read by the interrupt (and service()),
   so in RAM, and changed only with interrupts off. */
uint32_t driveA[N_LINES], driveB[N_LINES], anodeA[N_LINES], anodeB[N_LINES];
uint8_t line;

DRIVE void dump() {
  R32_PA_OUT &= ~MASK_A;
  R32_PB_OUT &= ~MASK_B;
  R32_PA_DIR |= MASK_A;
  R32_PB_DIR |= MASK_B;
  R32_PA_DIR &= ~MASK_A;
  R32_PB_DIR &= ~MASK_B;
}

DRIVE void light(uint8_t a) {
  dump();
  const bool lit = ((driveA[a] & ~anodeA[a]) | (driveB[a] & ~anodeB[a])) != 0;
  R32_PA_PD_DRV = (R32_PA_PD_DRV & ~MASK_A) | (lit ? driveA[a] : 0);
  R32_PB_PD_DRV = (R32_PB_PD_DRV & ~MASK_B) | (lit ? driveB[a] : 0);
  if (!lit) return;  // nothing on this line: all of it floating, no pull-downs
  R32_PA_OUT |= anodeA[a];
  R32_PB_OUT |= anodeB[a];
  R32_PA_DIR |= driveA[a];
  R32_PB_DIR |= driveB[a];
}

DRIVE void next() {
  line = line + 1 >= N_LINES ? 0 : (uint8_t)(line + 1);
  light(line);
}

DRIVE void scanStop() {
  NVIC_DisableIRQ(TMR0_IRQn);
  R8_TMR0_INTER_EN = 0;
  R8_TMR0_CTRL_MOD = RB_TMR_ALL_CLEAR;
  R8_TMR0_INT_FLAG = RB_TMR_IF_CYC_END;
  NVIC_ClearPendingIRQ(TMR0_IRQn);
}

}  // namespace

DRIVE void begin() {
  R32_PA_PU &= ~MASK_A;
  R32_PB_PU &= ~MASK_B;
  R32_PA_PD_DRV &= ~MASK_A;
  R32_PB_PD_DRV &= ~MASK_B;
  dump();
  for (uint8_t a = 0; a < N_LINES; a++) driveA[a] = driveB[a] = anodeA[a] = anodeB[a] = 0;
  line = 0;
  scanStop();
  R32_TMR0_CNT_END = LINE_US * TMR_TICKS_PER_US;
  R8_TMR0_INTER_EN = RB_TMR_IE_CYC_END;
  R8_TMR0_CTRL_MOD = RB_TMR_COUNT_EN;
  NVIC_EnableIRQ(TMR0_IRQn);
}

DRIVE void show(const Picture p) {
  uint32_t dA[N_LINES], dB[N_LINES], aA[N_LINES], aB[N_LINES];
  for (uint8_t a = 0; a < N_LINES; a++) {
    const uint32_t pin = LINE_PIN[a];
    aA[a] = PIN_IS_B(pin) ? 0 : PIN_BIT(pin);
    aB[a] = PIN_IS_B(pin) ? PIN_BIT(pin) : 0;
    dA[a] = aA[a];
    dB[a] = aB[a];
  }
  for (uint8_t x = 0; x < MATRIX_W; x++) {
#if KC_UPDATER
    service();  // the updater's scan is polled
#endif
    for (uint8_t y = 0; y < MATRIX_H; y++) {
      if (!((p[y] >> x) & 1)) continue;
      const LedMap& m = LED_MAP[x * MATRIX_H + y];
      const uint32_t c = LINE_PIN[m.c];
      if (PIN_IS_B(c)) dB[m.a] |= PIN_BIT(c);
      else dA[m.a] |= PIN_BIT(c);
    }
  }
  /* In at once: no line lit from half a picture. */
  uint32_t ms;
  asm volatile("csrrc %0, mstatus, %1" : "=r"(ms) : "r"(0x8u) : "memory");
  for (uint8_t a = 0; a < N_LINES; a++) driveA[a] = dA[a], driveB[a] = dB[a], anodeA[a] = aA[a], anodeB[a] = aB[a];
  asm volatile("csrs mstatus, %0" ::"r"(ms & 0x8u) : "memory");
}

DRIVE void service() {
  if (!(R8_TMR0_INT_FLAG & RB_TMR_IF_CYC_END)) return;
  R8_TMR0_INT_FLAG = RB_TMR_IF_CYC_END;
  NVIC_ClearPendingIRQ(TMR0_IRQn);  // taken here: no second step when interrupts come back
  next();
}

DRIVE void off() {
  scanStop();
  dump();
  R32_PA_PD_DRV &= ~MASK_A;
  R32_PB_PD_DRV &= ~MASK_B;
}

DRIVE void park() {
  scanStop();
  R32_PA_PD_DRV &= ~MASK_A;
  R32_PB_PD_DRV &= ~MASK_B;
  R32_PA_OUT &= ~MASK_A;
  R32_PB_OUT &= ~MASK_B;
  R32_PA_DIR |= MASK_A;
  R32_PB_DIR |= MASK_B;
}

}  // namespace leds

/* The scan: one line each LINE_US. In RAM with the rest of leds.cpp (the
   .drive section): it touches only registers and RAM. */
KC_ISR DRIVE void TMR0_IRQHandler(void) {
  R8_TMR0_INT_FLAG = RB_TMR_IF_CYC_END;
  leds::next();
}

namespace leds {

#endif

}  // namespace leds
