/*
 * display.cpp — compiled-slot charlieplex driver: 8 levels (off and five
 * lights), even brightness, no current cap. See display.h for the
 * design. TMR0 belongs to this file.
 *
 * Why the slots are lengthened, and by how much. All the LEDs lit on one
 * scanline hang off its anode pin. With no LED resistors on this board
 * the pin is the current limit: its 20 mA class driver gives a lone LED
 * about 23 mA, and saturates near 35 mA from 3-4 LEDs on, so a pixel
 * lit with 11 others got about 1/8 of a lone one's light on the KC144
 * and on the first port. Here each (line, plane) slot is lengthened by
 * LED_LOAD_Q8[n-1]/256 for its n lit LEDs, and every pixel of a level
 * gets the same light. The table is the simulator's model until the
 * prototype is measured (board.h).
 *
 * The levels (board.h) are 1, 4, 16, 80 and 512 units, shown in up to 10
 * slots a line weighted 1:2:4 ... 512; the table lights only 5 of them
 * (1, 4, 16, 64 and 512; 80 is 64 + 16). A lone full pixel shines 673 us a
 * frame (BRIGHT_SHARE), so a unit is 1.31 us (21 ticks): the faintest
 * level needs 1.31 us, the next 5.25 us, and less on a busy picture.
 * That is shorter than a timer interrupt can make a slot (the ISR itself
 * takes 8 us). So a slot shorter than SCAN_MIN_TICKS is a pulse: the ISR
 * lights the LEDs, waits on the timer's count, puts them out, and returns.
 * Timed by the timer, not by counting instructions, so it holds whatever
 * the core's speed.
 *
 * The light per unit, L (the on-time of a weight-1 slot with one LED, in
 * timer ticks), is BRIGHT_SHARE of the KC144's full line time (board.h),
 * whatever the picture: there is no current cap (taken out 2026-11-15, the
 * owner: the levels a picture is drawn at are the brightness control).
 * Each line keeps its own fixed window of the frame, as on the KC144: one
 * too busy for it has its bright planes shortened (LINE_TICKS, CAP_PLANE);
 * that window is what holds a full screen at BR_MAX to about 34 mA. The
 * fade (setFade) scales L after that. Pulses shorter than
 * SCAN_PULSE_MIN_TICKS (1 us) are stretched to it. A lone faint pixel is
 * 1.31 us, so once a fade dims a picture by a quarter the faint levels
 * stop at 1 us and look brighter than they should (and the 4-unit one
 * too, past a dimming of 5x). They stay visible, which is what they are
 * for. (Before 2026-11-15 a 12 mA budget dimmed busy pictures the same
 * way: tools/scan_probe.sh measured 1.5x to 13x there.) On a
 * static picture that is kept as it is (the same list repeats, so any
 * dithering would show); while a fade runs, the light a too-short slot
 * owes is carried from one list to the next, and the slot is shown at the
 * minimum only when it has saved up that much, so the fade goes on to
 * black instead of stalling.
 *
 * Ghosts: between slots every line is driven low for an instant, to dump
 * the charge parked on floating pins, and a line's anode is driven only
 * in slots where it has lit LEDs (empty slots are left out of the list).
 *
 * CH592 specifics:
 *  - The matrix shares both ports with other functions (buttons, VBUS
 *    sense, piezo, USB), so every write is a read-modify-write of the
 *    matrix bits only. On an input pin, OUT also selects the polarity of
 *    its wake interrupt, another reason to leave the other bits alone.
 *  - PD_DRV means "20 mA drive" on an output but "pull-down" on an input.
 *    A Hi-Z line with its pull-down on would light LEDs faintly, so each
 *    slot rewrites it: set on the driven lines (20 mA build), clear on the
 *    rest.
 *  - The ISR runs from RAM: no flash wait states, so its timing is steady.
 *  - The timer is always stopped and cleared before its end count is set,
 *    so nothing here depends on whether a CNT_END write resets the count.
 */
#include "display.h"

#include "keep.h"
#include "kcapi.h"  // KC_SHARED

#include "hw.h"
#include "sound.h"  // the early edge (KC_EARLY_EDGE)

namespace display {

KC_SHARED("fb") uint8_t fb[MATRIX_W * MATRIX_H];

/* ------------------------------------------------------------------ *
 *  Hardware map                                                       *
 * ------------------------------------------------------------------ */

namespace {

constexpr uint32_t LINE_PIN[N_LINES] = LINE_PINS;

constexpr uint32_t lineMask(bool portB) {
  uint32_t m = 0;
  for (int i = 0; i < N_LINES; i++) {
    if (PIN_IS_B(LINE_PIN[i]) == portB) m |= PIN_BIT(LINE_PIN[i]);
  }
  return m;
}

constexpr uint32_t MASK_A = lineMask(false);  // PA4,5,10..15 = 0xFC30
constexpr uint32_t MASK_B = lineMask(true);   // PB0,4,6,7,23 = 0x8000D1
static_assert(MASK_A == LINE_MASK_A_EXPECTED && MASK_B == LINE_MASK_B_EXPECTED,
              "the line map changed: board.h");

#if MATRIX_DRIVE_20MA
constexpr uint32_t DRV_A = MASK_A, DRV_B = MASK_B;
#else
constexpr uint32_t DRV_A = 0, DRV_B = 0;
#endif

}  // namespace

/* LED i lights when line .a sources current (high) and line .c sinks it
   (low). Table copied verbatim from the proven classic library; index i
   matches the framebuffer (fb[x*12+y] -> i = x*12+y). The KC-USB matrix
   copper is the KC144's, with the same line numbers (checked against the
   board by tools/check_pinmap.py). */
struct LedMap { uint8_t a, c; };

static const LedMap LED_MAP[MATRIX_W * MATRIX_H] PROGMEM = {
    {1, 0}, {0, 1}, {0, 2}, {0, 3}, {0, 4}, {0, 5}, {0, 6}, {0, 7}, {0, 8}, {0, 9}, {0, 10}, {0, 11},
    {2, 0}, {2, 1}, {1, 2}, {1, 3}, {1, 4}, {1, 5}, {1, 6}, {1, 7}, {1, 8}, {1, 9}, {1, 10}, {1, 11},
    {3, 0}, {3, 1}, {3, 2}, {2, 3}, {2, 4}, {2, 5}, {2, 6}, {2, 7}, {2, 8}, {2, 9}, {2, 10}, {2, 11},
    {4, 0}, {4, 1}, {4, 2}, {4, 3}, {3, 4}, {3, 5}, {3, 6}, {3, 7}, {3, 8}, {3, 9}, {3, 10}, {3, 11},
    {5, 0}, {5, 1}, {5, 2}, {5, 3}, {5, 4}, {4, 5}, {4, 6}, {4, 7}, {4, 8}, {4, 9}, {4, 10}, {4, 11},
    {6, 0}, {6, 1}, {6, 2}, {6, 3}, {6, 4}, {6, 5}, {5, 6}, {5, 7}, {5, 8}, {5, 9}, {5, 10}, {5, 11},
    {7, 0}, {7, 1}, {7, 2}, {7, 3}, {7, 4}, {7, 5}, {7, 6}, {6, 7}, {6, 8}, {6, 9}, {6, 10}, {6, 11},
    {8, 0}, {8, 1}, {8, 2}, {8, 3}, {8, 4}, {8, 5}, {8, 6}, {8, 7}, {7, 8}, {7, 9}, {7, 10}, {7, 11},
    {9, 0}, {9, 1}, {9, 2}, {9, 3}, {9, 4}, {9, 5}, {9, 6}, {9, 7}, {9, 8}, {8, 9}, {8, 10}, {8, 11},
    {10, 0}, {10, 1}, {10, 2}, {10, 3}, {10, 4}, {10, 5}, {10, 6}, {10, 7}, {10, 8}, {10, 9}, {9, 10}, {9, 11},
    {11, 0}, {11, 1}, {11, 2}, {11, 3}, {11, 4}, {11, 5}, {11, 6}, {11, 7}, {11, 8}, {11, 9}, {11, 10}, {10, 11},
    {12, 0}, {12, 1}, {12, 2}, {12, 3}, {12, 4}, {12, 5}, {12, 6}, {12, 7}, {12, 8}, {12, 9}, {12, 10}, {12, 11},
};

void ledLines(uint8_t i, uint8_t& anode, uint8_t& cathode) {
  anode = pgm_read_byte(&LED_MAP[i].a);
  cathode = pgm_read_byte(&LED_MAP[i].c);
}

/* ------------------------------------------------------------------ *
 *  Timing                                                             *
 * ------------------------------------------------------------------ */

#define TMR_TICKS_PER_US 16  // TMR0 counts at Fsys = 16 MHz (chip.h, KC_FSYS_HZ)
#ifndef KC_HOST
static_assert(KC_FSYS_HZ == TMR_TICKS_PER_US * 1000000, "clock changed");
#endif

/* Level -> on-time units, shown in planes weighted 1, 2, 4 ... (board.h). */
static constexpr uint16_t GAMMA[BR_LEVELS] = LEVEL_UNITS;
#define PLANES LEVEL_PLANES
#define UNITS LEVEL_FULL_UNITS

/* The planes the table lights (their weights OR-ed), and how many. */
static constexpr uint16_t planeMask() {
  uint16_t m = 0;
  for (uint16_t u : GAMMA) m |= u;
  return m;
}
static constexpr uint8_t planeCount(uint16_t m) { return m ? (uint8_t)((m & 1) + planeCount(m >> 1)) : 0; }
static_assert(planeMask() < (1 << PLANES), "a level's units need more planes");
static_assert(GAMMA[BR_MAX] == UNITS && GAMMA[BR_OFF] == 0, "LEVEL_FULL_UNITS is BR_MAX's units, and off is 0");

/* BR_MAX's plane, the only one its 512 units light: setTop() changes its
   weight (topW), so its slot shortens and no new plane (no list room) is
   needed. Every other plane weighs 1 << pl as before. */
static constexpr uint8_t topPlane(uint16_t u) { return u > 1 ? (uint8_t)(1 + topPlane(u >> 1)) : 0; }
#define TOP_PLANE topPlane(UNITS)
static_assert((1u << TOP_PLANE) == UNITS, "BR_MAX's units are one plane");
static_assert(((planeMask() & ~UNITS) >> TOP_PLANE) == 0, "no other level lights BR_MAX's plane");
static uint16_t topW = UNITS;
#define PLANE_LOAD(c, pl) ((uint32_t)LOAD_Q8[(c) - 1] * ((pl) == TOP_PLANE ? (uint32_t)topW : (uint32_t)1 << (pl)))

#if KC_LEVEL_LAB  /* the factory build as a light test */
/* The light test lets tools/matrix_remote.py change these at run time
   (diagSet). Elsewhere they're the constants. */
static uint16_t gammaNow[BR_LEVELS] = LEVEL_UNITS;  // up to (1 << PLANES) - 1
static uint16_t shareNow = BRIGHT_SHARE;
static uint16_t minSlotNow = 0;  // ticks: no lit slot shorter (240 = no pulses at all)
#define GAMMA_OF(lv) gammaNow[lv]
#define SHARE_NOW shareNow
#else
#define GAMMA_OF(lv) GAMMA[lv]
#define SHARE_NOW BRIGHT_SHARE
#endif

#define FRAME_TICKS (SCAN_FRAME_US * TMR_TICKS_PER_US)  // 160000: 100 Hz
/* A lone full pixel on for its whole line's time: the KC144's
   brightness, and a share of 256. In 1/256 tick, as every unit
   here: a unit can be a few ticks. */
#define FULL_UNIT_Q8 ((uint32_t)(((uint64_t)FRAME_TICKS << 8) / (N_LINES * UNITS)))  // 24.0 ticks
/* x BRIGHT_SHARE (224/256): a unit of 21.0 ticks = 1.31 us, so 512 units,
   a lone full pixel, shine 673 us a frame. */
static_assert(FULL_UNIT_Q8 < 65536, "lastUnitQ8 is 16 bits");
#define PAD_CHUNK_TICKS (1000 * TMR_TICKS_PER_US)  // wake the core at least every 1 ms (hw::idle looks at the time)
/* A list holds at most one slot per line and lit plane, then the dark
   pads (1 ms each, at most 10) and 2 spare. A plane no level
   uses never gets a slot, so the lists only need room for the planes the
   table lights: 4 of the 10 since the four lights (13 x 4 + 10 + 13 + 2 =
   77 slots of 12 bytes, three lists: 2.7 KB; 3.2 KB with five, 5.4 KB for
   all 10). The loops still walk all 10 planes, so any table works; this
   only sizes the lists. The light test
   can change the table at run time, so it keeps room for all 10. */
#if KC_LEVEL_LAB  /* the factory build as a light test */
#define LIST_PLANES PLANES
#else
#define LIST_PLANES planeCount(planeMask())
#endif
/* Each line owns a fixed window of the frame, as on the KC144 (its
   library gave every line the same 768 us, whatever was lit): 769 us,
   at the same time every frame. Its slots take at most LINE_ROOM of it;
   the rest is dark pad. A line whose light wouldn't fit (bright LEDs
   sharing it, lengthened for their load) has its bright planes, from
   CAP_PLANE (64 units) up, shortened together until it fits: those LEDs
   get less than a lone one's light, on that line only. That is the
   bright end, where the eye doesn't see the cut (above ~80 us a frame a
   lone LED looks full, board.h), and the KC144's busy lines were dimmer
   too. The dim planes are never cut. (build(), the layout.) */
#define LINE_TICKS (FRAME_TICKS / N_LINES)
#define LINE_ROOM (LINE_TICKS - SCAN_MIN_TICKS)
static_assert(LINE_ROOM < 65536, "a line's cap divides room << 16 in 32 bits");
#define CAP_PLANE 6
#define MAX_SLOTS (N_LINES * LIST_PLANES + FRAME_TICKS / PAD_CHUNK_TICKS + N_LINES + 2)  // + the gaps' pads
static_assert(MAX_SLOTS < 256, "list lengths and positions are bytes");

static constexpr uint16_t LOAD_Q8[MATRIX_W] = LED_LOAD_Q8;
static const uint16_t ANODE_MA10[MATRIX_W] = LED_ANODE_MA10;

/* ------------------------------------------------------------------ *
 *  Slot lists (triple-buffered)                                       *
 * ------------------------------------------------------------------ */

/* One slot, 12 bytes: the matrix bits of the two direction registers the
   ISR writes, and its end. The end's low 16 bits are the timer count that
   ends the slot (with SCAN_PULSE: the count that ends its pulse); the
   bits above them say which line is its anode, driven high: the line + 1,
   or 0 for none (a dark pad). The ISR takes that line's levels from
   anodeOut. Until 2026-11-28 a slot held both ports' levels too, 20 bytes
   (Q18 step 7a: 1,848 bytes of RAM back). */
struct Slot { uint32_t aDir, bDir, end; };
#define SLOT_COUNT 0xFFFFu   // an end's count
#define SLOT_ANODE_SHIFT 16  // an end's anode, line + 1 (0: a dark pad)
#define SLOT_ANODE_MASK 0xFu
static_assert(N_LINES + 1 <= SLOT_ANODE_MASK + 1 && (SCAN_PULSE >> SLOT_ANODE_SHIFT) > SLOT_ANODE_MASK,
              "an end's anode fits between its count and SCAN_PULSE");
/* Every count build() makes fits 16 bits: a pad's is under PAD_CHUNK_TICKS, a bright plane's under its line's
   room (its cap), a dim plane's under its 12 LEDs' load at the full unit. */
static_assert(PAD_CHUNK_TICKS <= SLOT_COUNT && LINE_ROOM <= SLOT_COUNT &&
                  (((uint64_t)LOAD_Q8[MATRIX_W - 1] << (CAP_PLANE - 1)) * FULL_UNIT_Q8 >> 16) < SLOT_COUNT,
              "a slot's count fits its 16 bits");

/* The anode's levels by the end's anode field: entry 0 none (a dark pad), entry l + 1 line l's pin. Made at
   compile time, kept in RAM (.data): the ISR reads it while the flash takes a command (tools/ram_calls.py). */
struct AnodeOut { uint32_t a, b; };  // the bits for R32_PA_SET, R32_PB_SET
struct AnodeOuts { AnodeOut at[N_LINES + 1]; };
static constexpr AnodeOuts anodeOuts() {
  AnodeOuts t{};
  for (uint8_t l = 0; l < N_LINES; l++) {
    const uint32_t p = LINE_PIN[l];
    t.at[l + 1] = {PIN_IS_B(p) ? 0 : PIN_BIT(p), PIN_IS_B(p) ? PIN_BIT(p) : 0};
  }
  return t;
}
#ifdef KC_HOST
static AnodeOuts anodeOut = anodeOuts();
#else
__attribute__((section(".data.display.anodeOut"))) static AnodeOuts anodeOut = anodeOuts();
#endif

#define NO_LIST 0xFF
static Slot lists[3][MAX_SLOTS];
static uint8_t lens[3];
static volatile uint8_t front;            // the list the ISR shows
static volatile uint8_t ready = NO_LIST;  // built, waiting for the next frame
static uint8_t pos;                       // slot being shown
static volatile uint32_t frameCount;

static uint16_t fadeNow = 256;
static volatile uint16_t lastMa10, lastUnitQ8;  // volatile: kept for the simulator to read

/* The light each (line, plane) slot still owes while it is too short to
   show (see build()), in 1/256 tick. Seeded spread out, so the slots of a
   fade don't all come due on the same frame. */
static uint16_t owed[N_LINES][PLANES];
#define OWED_FULL ((uint32_t)SCAN_PULSE_MIN_TICKS << 8)
static void seedOwed() {
  for (uint8_t l = 0; l < N_LINES; l++)
    for (uint8_t pl = 0; pl < PLANES; pl++)
      owed[l][pl] = (uint16_t)(((l * 5 + pl * 3) % 13) * OWED_FULL / 13);
}

#if KC_LEVEL_LAB  /* the factory build as a light test */
void diagSet(char what, const uint16_t* v, uint8_t n) {
  switch (what) {
    case 'U':  // clamped to what the planes can show
      for (uint8_t i = 0; i < BR_LEVELS && i < n; i++) gammaNow[i] = (uint16_t)(v[i] > (1 << PLANES) - 1 ? (1 << PLANES) - 1 : v[i]);
      break;
    case 'S': shareNow = n ? (v[0] > 256 ? 256 : v[0]) : BRIGHT_SHARE; break;
    case 'M': minSlotNow = n ? v[0] : 0; break;
    case 'R':
      memcpy(gammaNow, GAMMA, sizeof(gammaNow));
      shareNow = BRIGHT_SHARE;
      minSlotNow = 0;
      break;
  }
}
#endif

void setFade(uint16_t f) {
  fadeNow = f > 256 ? 256 : f;
  if (fadeNow == 256) seedOwed();  // a new fade starts from a spread-out state
}
uint16_t fade() { return fadeNow; }
void setTop(uint16_t units) { topW = units < 1 ? 1 : units > UNITS ? UNITS : units; }
uint16_t top() { return topW; }
uint32_t frames() { return frameCount; }
uint16_t estimateMa10() { return lastMa10; }
uint16_t unitQ8() { return lastUnitQ8; }

/* The count for a slot that should last t ticks (lit: shine t). */
static uint32_t litCount(uint32_t t) { return t - (SCAN_ISR_TICKS - SCAN_DARK_TICKS); }
static uint32_t padCount(uint32_t t) { return t - SCAN_ISR_TICKS; }
static_assert(SCAN_MIN_TICKS > SCAN_ISR_TICKS + 32, "minimum slot too short for the ISR");
static_assert(SCAN_LIT_MIN_TICKS - (SCAN_ISR_TICKS - SCAN_DARK_TICKS) - SCAN_WAKE_EARLY >= 32,
              "a lit slot's count must outlast the ISR that loads it");

/* The timer's count, as the ISR reads it to end a lit slot (the host
   tests model these two reads apart from a pulse's). */
#ifdef KC_HOST
#define SCAN_LATE_COUNT() hostTmr0Late()
#define SCAN_WAIT_COUNT() hostTmr0Wait()
#else
#define SCAN_LATE_COUNT() R32_TMR0_COUNT
#define SCAN_WAIT_COUNT() R32_TMR0_COUNT
#endif
static_assert(SCAN_PULSE_MIN_TICKS > SCAN_PULSE_BIAS, "the shortest pulse needs a count");

/* build() runs from RAM in every build on the chip (with src/libc.c's
   memset and memcpy): code in flash costs ~8 cycles a 32-bit word on the
   CH592 at 16 MHz, RAM code one an instruction (measured on the chip,
   2026-11-12). From flash, with byte-loop
   memsets, a redraw took ~15 ms for a light picture and ~23 ms with all
   LEDs lit: more than a 20 ms game frame. From RAM ~2-4 ms. A faster flash
   setting (R8_FLASH_CFG 0x50) made the core run off the rails. */

/* Build the list for the current fb into list b; returns its length.
   In the radio test the body is inlined into build() and into a flash copy
   for its bench (benchBuild() below); every other build declares build()
   directly. */
#define BUILD_DECL static KC_RAM uint8_t build(Slot* list)
BUILD_DECL {
  /* Pixel pass: each lit pixel adds its cathode (an output, low) to the
     planes its level's units select, on its anode's line. */
  uint32_t cathA[N_LINES][PLANES], cathB[N_LINES][PLANES];
  uint8_t count[N_LINES][PLANES];
  memset(cathA, 0, sizeof(cathA));
  memset(cathB, 0, sizeof(cathB));
  memset(count, 0, sizeof(count));
  for (uint8_t i = 0; i < MATRIX_W * MATRIX_H; i++) {
    uint16_t units = GAMMA_OF(fb[i] & 7);
    if (!units) continue;
    uint8_t a = pgm_read_byte(&LED_MAP[i].a);
    uint32_t p = LINE_PIN[pgm_read_byte(&LED_MAP[i].c)];
    for (uint8_t pl = 0; units; pl++, units >>= 1) {  // up to its highest plane only
      if (!(units & 1)) continue;
      if (PIN_IS_B(p)) cathB[a][pl] |= PIN_BIT(p);
      else cathA[a][pl] |= PIN_BIT(p);
      count[a][pl]++;
    }
  }

  /* The light per unit: the full share (no current cap; each line's own
     cap below shortens its bright planes). */
  uint32_t unitQ8 = FULL_UNIT_Q8 * SHARE_NOW / 256;  // on-time per unit in 1/256 tick

  /* Each line's cap (in 1/65536, on its planes from CAP_PLANE up): what
     fits its slots into LINE_ROOM at the full unit, counting each slot's
     dark time as the layout does. A bright slot is counted at a pulse's
     dark time (SCAN_PULSE_SLOT_TICKS, not SCAN_DARK_TICKS): the cap can cut
     it under SCAN_LIT_MIN_TICKS, and then it is one (a BR_HIGH pixel on a
     line of BR_MAX ones). Counted as a lit slot, such a line ran ~130
     ticks past its room and the next line started that early (found
     2026-11-15 when the 12 mA budget went: until then the budget dimmed
     busy pictures before any line needed its cap). It costs a cut line at
     most 2 % of its light. The fade only shortens slots, so the line
     still fits after it. */
  uint32_t cap[N_LINES];
  for (uint8_t l = 0; l < N_LINES; l++) {
    uint32_t low = 0, high = 0;
    for (uint8_t pl = 0; pl < PLANES; pl++) {
      uint8_t c = count[l][pl];
      if (!c) continue;
      uint32_t t = (uint32_t)((uint64_t)PLANE_LOAD(c, pl) * unitQ8 >> 16);
      if (pl >= CAP_PLANE) {
        high += t;
        low += SCAN_PULSE_SLOT_TICKS;  // lit or, once cut, a pulse: the longer of the two
      } else {
        if (t < SCAN_PULSE_MIN_TICKS) t = SCAN_PULSE_MIN_TICKS;
        low += t < SCAN_LIT_MIN_TICKS ? t + SCAN_PULSE_SLOT_TICKS : t + SCAN_DARK_TICKS;
      }
    }
    uint32_t room = low < LINE_ROOM ? LINE_ROOM - low : 0;
    cap[l] = high > room ? (room << 16) / high : 65536;  // 32 bits: room < 65536 (no 64-bit divide in flash)
  }
#define WL(l, pl, c) ((pl) >= CAP_PLANE ? (uint32_t)((uint64_t)PLANE_LOAD(c, pl) * cap[l] >> 16) \
                                         : (uint32_t)LOAD_Q8[(c) - 1] << (pl))

  uint64_t sumQ = 0;  // sum of weight x load (Q8, after the cap) x anode current: the estimate
  for (uint8_t l = 0; l < N_LINES; l++) {
    for (uint8_t pl = 0; pl < PLANES; pl++) {
      uint8_t c = count[l][pl];
      if (c) sumQ += (uint64_t)WL(l, pl, c) * ANODE_MA10[c - 1];
    }
  }
  /* The fade goes last, after the lines' caps, so a busy picture (its
     lines cut to their windows) fades from the first step. */
  unitQ8 = unitQ8 * fadeNow >> 8;
  lastUnitQ8 = (uint16_t)unitQ8;
  /* The estimate, for the tests and the simulator: divided in 32 bits (libgcc's 64-bit divide is in
     flash); over 2^32 it would be 2,684 mA, which no picture reaches: then it reads as many as fit. */
  const uint64_t ma10Ticks = (uint64_t)unitQ8 * sumQ >> 16;
  lastMa10 = (uint16_t)(ma10Ticks >> 32 ? 0xFFFFFFFFu / FRAME_TICKS : (uint32_t)ma10Ticks / FRAME_TICKS);

  /* Slot pass: lit slots in line order, plane by plane, each with its
     anode driven high. Each line's slots are counted and timed, for the
     layout below. */
  uint8_t n = 0;
  uint32_t total = 0;
  uint8_t lineFirst[N_LINES], lineCount[N_LINES];
  uint32_t lineTicks[N_LINES];
  for (uint8_t l = 0; l < N_LINES; l++) {
    uint32_t p = LINE_PIN[l];
    uint32_t anA = PIN_IS_B(p) ? 0 : PIN_BIT(p);
    uint32_t anB = PIN_IS_B(p) ? PIN_BIT(p) : 0;
    const uint32_t anode = (uint32_t)(l + 1) << SLOT_ANODE_SHIFT;  // the end's anode field: line l
    lineFirst[l] = n;
    uint32_t before = total;
    for (uint8_t pl = 0; pl < PLANES; pl++) {
      uint8_t c = count[l][pl];
      if (!c || !unitQ8) continue;
      uint32_t wl = WL(l, pl, c);
      uint32_t t = (uint32_t)((uint64_t)wl * unitQ8 >> 16);
      if (t < SCAN_PULSE_MIN_TICKS) {
        /* No pulse can be shorter than the minimum. On a static picture it
           is stretched to it, the same every frame. While a fade runs
           (flush() rebuilds about every frame) the slot owes the light it
           is short, and is shown at the full minimum only when it has
           saved up that much. */
        if (fadeNow < 256) {
          uint32_t o = owed[l][pl] + (uint32_t)((uint64_t)wl * unitQ8 >> 8);
          if (o < OWED_FULL) {
            owed[l][pl] = (uint16_t)o;
            continue;
          }
          owed[l][pl] = (uint16_t)(o - OWED_FULL);
        }
        t = SCAN_PULSE_MIN_TICKS;
      }
#if KC_LEVEL_LAB  /* the factory build as a light test */
      if (t < minSlotNow) t = minSlotNow;
#endif
      Slot& e = list[n++];
      e.aDir = cathA[l][pl] | anA;
      e.bDir = cathB[l][pl] | anB;
      if (t < SCAN_LIT_MIN_TICKS) {  // too short for the interrupt to end: a pulse inside the ISR
        e.end = SCAN_PULSE | anode | (t - SCAN_PULSE_BIAS);
        total += t + SCAN_PULSE_SLOT_TICKS;
      } else {
        e.end = anode | (litCount(t) - SCAN_WAKE_EARLY);  // the ISR comes back early and waits out the rest
        total += t + SCAN_DARK_TICKS;
      }
    }
    lineCount[l] = (uint8_t)(n - lineFirst[l]);
    lineTicks[l] = total - before;
  }
#undef WL

  /* Layout: each line starts at the start of its window, l x LINE_TICKS,
     after a dark pad, every frame. Packed back to back (as until
     2026-11-11), a line whose light changed moved every line after it in
     time, so on each change those lines got one flash late or early: the
     rig showed line-shaped flicker on anything moving (the BRICKS
     paddle). With the cap above no line runs past its window, so nothing
     a line shows moves another. (Should one still run over, as the
     bring-up build's own tables can make it, it pushes only the next
     line, and never so late that the lines left can't end by the frame's
     end.) Gaps under SCAN_MIN_TICKS are left out (no pad that short).
     The pads are inserted by moving the lines up, last line first. */
  uint32_t after[N_LINES + 1];  // the time the lines from l on take
  after[N_LINES] = 0;
  for (int8_t l = N_LINES - 1; l >= 0; l--) after[l] = after[l + 1] + lineTicks[l];
  uint32_t gap[N_LINES];
  uint8_t chunks[N_LINES];  // pads in a gap: none over PAD_CHUNK_TICKS (the core wakes every 1 ms)
  uint32_t now = 0;
  uint8_t pads = 0;
  for (uint8_t l = 0; l < N_LINES; l++) {
    gap[l] = 0;
    chunks[l] = 0;
    if (!lineCount[l]) continue;
    uint32_t start = l * LINE_TICKS;
    uint32_t latest = FRAME_TICKS > after[l] ? FRAME_TICKS - after[l] : 0;
    if (start > latest) start = latest;
    if (start >= now + SCAN_MIN_TICKS) {
      gap[l] = start - now;
      chunks[l] = (uint8_t)((gap[l] + PAD_CHUNK_TICKS - 1) / PAD_CHUNK_TICKS);
      pads = (uint8_t)(pads + chunks[l]);
      now = start;
    }
    now += lineTicks[l];
  }
  uint8_t shift = pads;  // pads before line l, its own included
  for (int8_t l = N_LINES - 1; l >= 0 && shift; l--) {
    if (!lineCount[l]) continue;
    uint8_t from = lineFirst[l], to = (uint8_t)(from + shift);
    for (int8_t i = (int8_t)lineCount[l] - 1; i >= 0; i--) list[to + i] = list[from + i];
    for (uint8_t c = 0; c < chunks[l]; c++) {  // even chunks, the last takes the remainder
      uint32_t t = gap[l] / chunks[l];
      if (c == chunks[l] - 1) t = gap[l] - t * (chunks[l] - 1);
      list[to - chunks[l] + c] = {0, 0, padCount(t)};
    }
    shift = (uint8_t)(shift - chunks[l]);
  }
  n = (uint8_t)(n + pads);
  total = now;

  /* Dark pad to the end of the frame, in chunks, so the core (whose idle
     waits for interrupts) still wakes every millisecond: the main loop's
     pass comes at the first wake HW_IDLE_US after the last (hw.h). */
  int32_t rest = (int32_t)FRAME_TICKS - (int32_t)total;
  while (rest > 0 || n == 0) {
    uint32_t t = rest > PAD_CHUNK_TICKS ? PAD_CHUNK_TICKS : (uint32_t)rest;
    if (t < SCAN_MIN_TICKS) t = SCAN_MIN_TICKS;
    list[n++] = {0, 0, padCount(t)};
    rest -= (int32_t)t;
  }
  return n;
}

#ifdef KC_HOST
FILE* hostListDump;
/* A record a list: its length, the estimate and the unit, then each slot as the ISR reads it: port A's
   direction and levels, port B's, and its end (SCAN_PULSE and the pulse's count, or the timer's count). The
   same 20 bytes a slot as before Q18 step 7a, when a slot held exactly these. */
static void dumpList(const Slot* list, uint8_t n) {
  if (!hostListDump) return;
  const uint32_t head[3] = {n, lastMa10, lastUnitQ8};
  fwrite(head, sizeof head, 1, hostListDump);
  for (uint8_t i = 0; i < n; i++) {
    const Slot& e = list[i];
    const AnodeOut& an = anodeOut.at[(e.end >> SLOT_ANODE_SHIFT) & SLOT_ANODE_MASK];
    const uint32_t s[5] = {e.aDir, an.a, e.bDir, an.b, (e.end & SCAN_PULSE) | (e.end & SLOT_COUNT)};
    fwrite(s, sizeof s, 1, hostListDump);
  }
}
#else
#define dumpList(list, n)
#endif

void flush() {
  uint8_t b = 0;
  /* front and ready are changed by the ISR: pick with it held off, or it
     could take the list between the test and the use. */
  hw::irqOff();
  while (b == front || b == ready) b++;  // neither shown nor queued
  hw::irqOn();
  lens[b] = build(lists[b]);
  dumpList(lists[b], lens[b]);
  /* Publish: the stores to the list land before the hand-over. */
  asm volatile("" ::: "memory");
  hw::irqOff();
  ready = b;
  hw::irqOn();
}

/* ------------------------------------------------------------------ *
 *  TMR0 scan ISR                                                      *
 * ------------------------------------------------------------------ */

static bool litLong;  // the slot showing is lit and ended by the interrupt, SCAN_WAKE_EARLY early

#if KC_EARLY_EDGE
/* The early edge (sound.h edgeMask): the piezo's edge armed and its count over, made here, now, instead of
   when this interrupt returns. Toggled through OUT, as the sound's interrupt does; the scan's own lines go
   through CLR, SET and DIR, which leave the piezo's pins alone. */
static inline __attribute__((always_inline)) void edgeNow() {
  uint32_t m = sound::edgeMask;
  if (m && (R8_TMR1_INT_FLAG & RB_TMR_IF_CYC_END)) {
    if (m & EDGE_END) R32_PB_CLR = m & ~EDGE_END;  // the note's end
    else R32_PB_OUT ^= m;
    sound::edgeMade = m;
    sound::edgeMask = 0;
  }
}
#define EDGE_SPIN_ROOM 32  // ticks: what lighting the pulse takes after the test (2 us), so an edge there is made first too
#else
#define edgeNow()
#endif

static inline void scanBody() {
  edgeNow();
  if (litLong) {
    /* Its light ends on time whatever held this interrupt up (by less than
       SCAN_WAKE_EARLY): the count ended early, so wait out the rest on the
       timer, less how late this came. Restarted free first, so the count
       can't wrap while waiting. */
    uint32_t late = SCAN_LATE_COUNT();  // ticks since the count ended
    R8_TMR0_CTRL_MOD = RB_TMR_ALL_CLEAR;
    R32_TMR0_CNT_END = 0x03FFFFFF;
    R8_TMR0_CTRL_MOD = RB_TMR_COUNT_EN;
    uint32_t w = SCAN_WAKE_EARLY - SCAN_WAKE_BIAS;
    w = late < w ? w - late : 0;
    while (SCAN_WAIT_COUNT() < w) edgeNow();
  }
  /* Stop the timer first: it keeps running on the old CNT_END while the
     ISR works, and a short count could expire again inside the ISR. */
  R8_TMR0_CTRL_MOD = RB_TMR_ALL_CLEAR;  // stopped and cleared: it can't expire again inside the ISR
  R8_TMR0_INT_FLAG = RB_TMR_IF_CYC_END;

  /* Next slot; at the end of the frame, take the newest list. */
  if (++pos >= lens[front]) {
    pos = 0;
    frameCount++;
    if (ready != NO_LIST) {
      front = ready;
      ready = NO_LIST;
    }
  }
  const Slot& e = lists[front][pos];
  uint32_t end = e.end;
  const uint32_t anode = (end >> SLOT_ANODE_SHIFT) & SLOT_ANODE_MASK;  // 0: a dark pad
  const AnodeOut& an = anodeOut.at[anode];
  uint32_t da = R32_PA_DIR & ~MASK_A, db = R32_PB_DIR & ~MASK_B;

  /* Between slots: drive every line LOW for an instant to dump the charge
     parked on floating pins, then release to Hi-Z. All-low is safe: no
     potential difference, no LED conducts. The levels go through CLR and
     SET, which touch the matrix lines alone: the piezo's pins on port B
     keep whatever the sound's interrupt gave them. */
  R32_PA_CLR = MASK_A;
  R32_PB_CLR = MASK_B;
  R32_PA_DIR = da | MASK_A;
  R32_PB_DIR = db | MASK_B;
  R32_PA_DIR = da;
  R32_PB_DIR = db;

  /* Load the slot: drive strength first (and no pull-down on the lines
     left Hi-Z), then levels, then directions. */
  uint32_t pa = R32_PA_PD_DRV & ~MASK_A, pb = R32_PB_PD_DRV & ~MASK_B;
  R32_PA_PD_DRV = pa | (e.aDir & DRV_A);
  R32_PB_PD_DRV = pb | (e.bDir & DRV_B);
  R32_PA_SET = an.a;
  R32_PB_SET = an.b;

  if (end & SCAN_PULSE) {
    /* A pulse, too short for the interrupt to end: start the timer free,
       light the LEDs, wait for the count, put them out. Then leave the
       lines as a dark pad has them (Hi-Z, no pull-down), and end the slot
       with a short count: the ISR returns, so a waiting sound interrupt
       gets its turn, and comes straight back for the next slot. */
    uint32_t n = end & SLOT_COUNT;
#if KC_EARLY_EDGE
    /* An armed piezo edge due within the pulse is made first, then the pulse: its length stays exact, the slot
       starts that much later (at most the pulse, ~33 us). */
    edgeNow();
    if (sound::edgeMask) {
      /* The count first, then the flag: a count that ends between the two reads shows in the flag (the count
         read just before restarting is near its end), one that ends before the count is read shows in both.
         The other order missed an edge ending between them (the count read fresh after its restart). */
      uint32_t left = R32_TMR1_CNT_END - R32_TMR1_COUNT;
      if ((R8_TMR1_INT_FLAG & RB_TMR_IF_CYC_END) || left < n + EDGE_SPIN_ROOM) {
        while (!(R8_TMR1_INT_FLAG & RB_TMR_IF_CYC_END)) {}
        edgeNow();
      }
    }
#endif
    R32_TMR0_CNT_END = 0x03FFFFFF;
    R8_TMR0_CTRL_MOD = RB_TMR_COUNT_EN;
    R32_PA_DIR = da | e.aDir;
    R32_PB_DIR = db | e.bDir;
    while (R32_TMR0_COUNT < n) {}
    R32_PA_DIR = da;
    R32_PB_DIR = db;
    R32_PA_CLR = MASK_A;
    R32_PB_CLR = MASK_B;
    R32_PA_PD_DRV = pa;
    R32_PB_PD_DRV = pb;
    R8_TMR0_CTRL_MOD = RB_TMR_ALL_CLEAR;
    end = SCAN_PULSE_REST;
    litLong = false;
  } else {
    R32_PA_DIR = da | e.aDir;
    R32_PB_DIR = db | e.bDir;
    litLong = anode != 0;  // a dark pad's end can be late: nothing shines
    end &= SLOT_COUNT;
  }

  /* This slot's length, counted from now (the timer was stopped and cleared
     and restarts here, so it doesn't depend on whether CNT_END is
     buffered). */
  R32_TMR0_CNT_END = end;
  R8_TMR0_CTRL_MOD = RB_TMR_COUNT_EN;
  edgeNow();
}

#ifdef KC_HOST
void scanStep() { scanBody(); }
#else
/* One copy of the step, in RAM, for the timer's interrupt and for service() (the flash's waits): RAM is the
   games' scarcest memory, and the step is over 500 bytes. */
__attribute__((section(".highcode"), noinline)) void scanStep() { scanBody(); }

KC_ISR __attribute__((section(".highcode"))) void TMR0_IRQHandler(void) {
  scanStep();
  /* Where the program was: after a watchdog reset, where it hung (keep.h).
     After the scan's work, not before it: the dimmest light is a pulse
     timed from the interrupt's first instructions, and three cycles more
     in front of it made it an eighth longer (the simulator's level test). */
  uint32_t pc;
  asm volatile("csrr %0, mepc" : "=r"(pc));
  keep::notePc(pc);
}

/* The flag and the interrupt's enable, both: parked (no enable), or a timer some other program runs (the
   photo firmware's, never an interrupt), is no step. */
__attribute__((section(".highcode"), noinline)) void service() {
  if (!(R8_TMR0_INTER_EN & R8_TMR0_INT_FLAG & RB_TMR_IF_CYC_END)) return;
  scanStep();
  NVIC_ClearPendingIRQ(TMR0_IRQn);  // taken here: no second step when interrupts come back
}
#endif

/* ------------------------------------------------------------------ *
 *  Lifecycle                                                          *
 * ------------------------------------------------------------------ */

static void linesHiZ() {
  R32_PA_DIR &= ~MASK_A;
  R32_PB_DIR &= ~MASK_B;
  R32_PA_PD_DRV &= ~MASK_A;
  R32_PB_PD_DRV &= ~MASK_B;
  R32_PA_PU &= ~MASK_A;
  R32_PB_PU &= ~MASK_B;
}

static void timerStart() {
  litLong = false;  // the first slot comes after a dark pad
  R8_TMR0_CTRL_MOD = RB_TMR_ALL_CLEAR;
  R32_TMR0_CNT_END = padCount(SCAN_MIN_TICKS);
  R8_TMR0_INT_FLAG = RB_TMR_IF_CYC_END;  // a stale flag would cut the first slot short
  NVIC_ClearPendingIRQ(TMR0_IRQn);
  R8_TMR0_INTER_EN = RB_TMR_IE_CYC_END;
  NVIC_EnableIRQ(TMR0_IRQn);
  R8_TMR0_CTRL_MOD = RB_TMR_COUNT_EN;
}

void begin() {
  memset(fb, 0, sizeof(fb));
  hw::irqOff();
  front = 0;
  ready = NO_LIST;
  seedOwed();
  lens[0] = build(lists[0]);  // dark
  dumpList(lists[0], lens[0]);
  pos = lens[0] - 1;          // the first step wraps to slot 0
  frameCount = 0;
  linesHiZ();
  timerStart();
  hw::irqOn();
}

void park() {
  hw::irqOff();
  R8_TMR0_INTER_EN = 0;
  R8_TMR0_CTRL_MOD = RB_TMR_ALL_CLEAR;
  R8_TMR0_INT_FLAG = RB_TMR_IF_CYC_END;
  NVIC_ClearPendingIRQ(TMR0_IRQn);
  /* Every line an output at 0 V (5 mA class): dark, and no input left
     floating to draw current while the chip sleeps. */
  R32_PA_PD_DRV &= ~MASK_A;
  R32_PB_PD_DRV &= ~MASK_B;
  R32_PA_CLR = MASK_A;
  R32_PB_CLR = MASK_B;
  R32_PA_DIR |= MASK_A;
  R32_PB_DIR |= MASK_B;
  hw::irqOn();
}

bool running() { return (R8_TMR0_INTER_EN & RB_TMR_IE_CYC_END) != 0; }

void pulsePrepare(Pulse& p, uint8_t led, uint16_t halfUs) {
  p = Pulse();
  if (led >= MATRIX_W * MATRIX_H) return;
  const uint32_t a = LINE_PIN[pgm_read_byte(&LED_MAP[led].a)], c = LINE_PIN[pgm_read_byte(&LED_MAP[led].c)];
  const uint32_t aA = PIN_IS_B(a) ? 0 : PIN_BIT(a), aB = PIN_IS_B(a) ? PIN_BIT(a) : 0;
  const uint32_t cA = PIN_IS_B(c) ? 0 : PIN_BIT(c), cB = PIN_IS_B(c) ? PIN_BIT(c) : 0;
  p.aA = aA, p.aB = aB;
  p.keepA = aA | cA, p.keepB = aB | cB;
  p.drvA = (aA | cA) & DRV_A, p.drvB = (aB | cB) & DRV_B;
  p.half = halfUs;
}

/* Parked: every line an output at 0 V. Only the anode and the cathode stay outputs (the others Hi-Z, as a scan slot
   leaves them), both at the scan's drive; then the anode up for the pulse, and back as park() left it (every line
   an output at 0 V again: the floating ones' charge dumped). */
#ifndef KC_HOST
KC_RAM void pulseFire(const Pulse* p, uint8_t n) {
  hw::irqOff();
  for (uint8_t k = 0; k < n; k++, p++) {
    if (!p->half || !(p->aA | p->aB)) continue;
    R32_PA_DIR &= ~(MASK_A & ~p->keepA);
    R32_PB_DIR &= ~(MASK_B & ~p->keepB);
    R32_PA_PD_DRV |= p->drvA;
    R32_PB_PD_DRV |= p->drvB;
    uint32_t t0 = SysTick->CNTL;
    R32_PA_SET = p->aA;
    R32_PB_SET = p->aB;
    while ((uint32_t)(SysTick->CNTL - t0) < p->half) {
    }
    R32_PA_CLR = MASK_A;
    R32_PB_CLR = MASK_B;
    R32_PA_PD_DRV &= ~MASK_A;
    R32_PB_PD_DRV &= ~MASK_B;
    R32_PA_DIR |= MASK_A;
    R32_PB_DIR |= MASK_B;
  }
  hw::irqOn();
}
#else
void pulseFire(const Pulse*, uint8_t) {}
#endif

void pulse(const uint8_t* leds, const uint8_t* halfUs, uint8_t n) {
  for (uint8_t k = 0; k < n; k++) {
    Pulse p;
    pulsePrepare(p, leds[k], halfUs[k]);
    pulseFire(&p, 1);
  }
}

void loadTest(bool on) {
  const uint32_t bit = PIN_BIT(LINE_PIN[0]);
  hw::irqOff();
  if (on) {
    R32_PA_PD_DRV |= DRV_A;  // the scan's drive strength, on the anode and the 12 cathodes
    R32_PB_PD_DRV |= DRV_B;
    if (PIN_IS_B(LINE_PIN[0])) R32_PB_SET = bit;
    else R32_PA_SET = bit;
  } else {
    R32_PA_CLR = MASK_A;
    R32_PB_CLR = MASK_B;
    R32_PA_PD_DRV &= ~MASK_A;
    R32_PB_PD_DRV &= ~MASK_B;
  }
  hw::irqOn();
}

void resume() {
  hw::irqOff();
  linesHiZ();
  pos = lens[front] - 1;
  timerStart();
  hw::irqOn();
}

}  // namespace display
