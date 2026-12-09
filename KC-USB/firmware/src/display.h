/*
 * display.h — the 12x12 charlieplexed matrix: 8 levels (off and five
 * lights), even brightness, no current cap. TMR0 belongs to this driver.
 *
 *  - Pixels hold levels 0..7 (BR_OFF..BR_MAX in board.h). They give five
 *    lights, 1, 4, 16, 80 and 512 units of 1.31 us a frame (FAINT and DIM
 *    share the first, HIGH and BRIGHT the fourth): steps of 4x or more,
 *    since the eye doesn't see a 2x step (board.h). The scan shows them in
 *    up to 10 slots a line, weighted 1:2:4 ... 512 (a level lights its
 *    pixel in the slots its units select; this table uses 5 of them).
 *
 *  - Two kinds of slot. A long one is ended by TMR0's interrupt. One
 *    shorter than the interrupt can do (SCAN_MIN_TICKS, 15 us) is a pulse
 *    timed inside the ISR against the timer's count, down to 1 us: that
 *    is how the faint levels get their true light (1.31 and 5.25 us).
 *
 *  - Even brightness: the LEDs lit together on one anode line share that
 *    pin's current, so on its own a pixel next to 11 others would get
 *    about 1/8 of the light of a lone one. Every slot is lengthened by the
 *    load table in board.h for its number of LEDs, so a level looks the
 *    same anywhere on the screen.
 *
 *  - Brightness and battery: the light per level is fixed (board.h: no
 *    setting) and nothing caps the current:
 *    the levels a picture is drawn at, and the fade, are the brightness
 *    control. Each line has its own fixed 769 us of
 *    the frame, as on the KC144; on a line too busy for it the bright
 *    levels are shortened, on that line only (display.cpp, LINE_TICKS).
 *    Unused time is a dark pad, so the frame stays 10 ms (100 Hz).
 *
 *  - The ISR does no work. flush() compiles the framebuffer into a list of
 *    ready-made slots (the directions' register images, the anode's line
 *    and the slot's length, 12 bytes); the
 *    TMR0 ISR, which runs from RAM, blanks the matrix and loads the next
 *    one. Lists are triple-buffered and change only between frames, so a
 *    frame is never shown half-built.
 *
 * The framebuffer is column-major like the classic library: fb[x*12 + y].
 * Draw with gfx.h; games never touch fb directly.
 */
#ifndef KC_DISPLAY_H
#define KC_DISPLAY_H

#include "board.h"

/* Scan timing, in TMR0 ticks (16 per us). */
#define SCAN_FRAME_US 10000  // one frame of all 13 lines: 100 Hz
#define SCAN_MIN_TICKS 240   // 15 us: no interrupt-ended slot shorter (the ISR itself takes ~9 us)
/* The ISR's own timing, measured on the simulator's core with
   simulator/tools/scan_timing.mjs (2026-11-10; again 2026-11-27, when the
   levels went through the ports' CLR and SET: 9 ticks off the ISR, 16 off
   a pulse's slot; and 2026-11-28, when the step became one function for
   the interrupt and service(): the interrupt saves 16 registers round the
   call, 7 ticks on a pulse's slot, 1 on the dark; and 2026-11-28 again,
   when a slot went to 12 bytes and the anode's levels come from a table:
   5 ticks on the ISR, 8 on a pulse's slot, the dark 5 shorter (the
   compiler now finds the slot before blanking); to check on a scope).
   A long slot: the timer restarts SCAN_ISR_TICKS after a slot's count
   ends, and the matrix is dark for SCAN_DARK_TICKS of that (blanked, then
   loaded). So a lit slot meant to shine t ticks is given the count
   t - (SCAN_ISR_TICKS - SCAN_DARK_TICKS) and lasts t + SCAN_DARK_TICKS; a
   dark pad of t gets t - SCAN_ISR_TICKS.
   A pulse: the ISR lights the LEDs, waits until the timer's count reaches
   n, and puts them out. They shine n + SCAN_PULSE_BIAS ticks (give or take
   one turn of the waiting loop), and the whole slot, to the next one's
   start, lasts SCAN_PULSE_SLOT_TICKS more than they shine. */
#define SCAN_ISR_TICKS 126
#define SCAN_DARK_TICKS 48
#define SCAN_PULSE_MIN_TICKS 16   // 1 us: the shortest pulse
#define SCAN_PULSE_BIAS (-2)
#define SCAN_PULSE_SLOT_TICKS 185
#define SCAN_PULSE_REST 16        // the count that ends a pulse's slot (the ISR returns, and comes straight back)
#define SCAN_PULSE 0x80000000u    // in a slot's end: a pulse, of its count (the low 16 bits)
/* A lit slot the interrupt ends: its count runs out SCAN_WAKE_EARLY ticks
   before its light should end, and the ISR waits out the rest on the
   timer, less the time it was held up. So another interrupt (the sound's)
   or the main loop with interrupts off, holding the scan's up by less than
   this, doesn't lengthen the light. Until 2026-11-11 it did: on a board
   the dim bricks flickered whenever the sound played, its ISR making a
   17-70 us slot up to twice as long now and then. Its count is
   t - (SCAN_ISR_TICKS - SCAN_DARK_TICKS) - SCAN_WAKE_EARLY, and it shines
   and lasts as before; SCAN_WAKE_BIAS is the waiting's own time, measured
   like the rest. Lit slots shorter than SCAN_LIT_MIN_TICKS are pulses. */
#define SCAN_WAKE_EARLY 400       // 25 us
#define SCAN_WAKE_BIAS (-4)
#define SCAN_LIT_MIN_TICKS (SCAN_WAKE_EARLY + SCAN_ISR_TICKS)

namespace display {

extern uint8_t fb[MATRIX_W * MATRIX_H];  // pixel levels 0..7

void begin();  // start the scan (TMR0)
void flush();  // compile fb into the scan list (makes drawing visible)

/* A master dimmer over the whole picture, 0 (dark) .. 256 (as drawn), for
   fades: smooth, because it scales on-times rather than levels. It is
   applied after each line's cap to its window, so a busy picture fades
   too. A slot too short to show (SCAN_PULSE_MIN_TICKS) is stretched to the
   minimum on a static picture, and while fading its owed light is carried
   from one flush() to the next, so the fade reaches black. Setting 256
   restarts that carry. */
void setFade(uint16_t f);
uint16_t fade();

/* BR_MAX's light, in units (LEVEL_FULL_UNITS = as drawn, 512: a lone LED
   673 us a frame, in one slot). Lower, its slot is that much shorter and
   nothing else changes: the other levels, the fade, each line's window.
   For the radio on the cell (engine_two.cpp, RADIO_TOP_UNITS): a long
   bright slot is what pulls a coin cell down (2026-11-20). Takes effect at
   the next flush(). */
void setTop(uint16_t units);
uint16_t top();

/* Park the matrix (scan off, every line driven low: dark, and nothing
   floats while asleep) and resume. */
void park();
void resume();
bool running();  // the scan is on (not parked)
/* With interrupts off: the slot the timer is due for, if one is (its flag up), on time, as the interrupt
   would. The flash's commands run with interrupts off for up to 30 ms; their waits call this
   (src/flashctl.cpp), so the picture stays lit through every erase and write. Nothing on the host. */
void service();

/* With the display parked: light the 12 LEDs on line L1 together (on),
   or put the matrix back as park() left it (off). It's the heaviest load
   one scan slot can put on the cell; battery.cpp reads the supply under
   it. Keep it to a slot's length, under a millisecond. */
void loadTest(bool on);

/* With the display parked: single LEDs flashed one at a time, for a firmware that lights the matrix in short
   wakes with the chip asleep in between. LED leds[k] alone for halfUs[k] / 2 us, each of the n in turn, at the scan's drive (so
   a lone LED's light per us is a level slot's); then the matrix as park() left it. Nothing on the host. */
void pulse(const uint8_t* leds, const uint8_t* halfUs, uint8_t n);
/* The same in two halves, for a caller that pulses the same LEDs many times: prepare() once (the LEDs' pins),
   fire() each time (from RAM, the least work a wake can do). */
struct Pulse {
  uint32_t aA, aB, keepA, keepB, drvA, drvB;  // the anode's bits; the lines that stay outputs; their drive
  uint16_t half;                             // SysTick ticks (2 a us)
};
void pulsePrepare(Pulse& p, uint8_t led, uint16_t halfUs);
void pulseFire(const Pulse* p, uint8_t n);

/* The matrix lines of pixel i (fb's index, x*12 + y): its anode and its
   cathode, 0..12 (LINE_PINS). For the photo firmware's own scan. */
void ledLines(uint8_t i, uint8_t& anode, uint8_t& cathode);

/* Diagnostics, for the tests and the simulator. */
uint32_t frames();         // frames shown since begin()
uint16_t estimateMa10();   // the estimated average LED current of the last flush, mA x10
uint16_t unitQ8();         // the last flush's on-time per unit for a lone LED, in 1/256 timer tick

#if KC_LEVEL_LAB  /* the factory build as a light test */
/* The light test (factory.cpp, tools/matrix_remote.py): 'U' units per level
   (8 values, 0..1023), 'S' share (1..256), 'M' no
   lit slot shorter than this many ticks (530, SCAN_LIT_MIN_TICKS: no pulses), 'R' all back.
   Takes effect at the next flush(). */
void diagSet(char what, const uint16_t* v, uint8_t n);
#endif

/* One scan slot: the TMR0 ISR's body (and service()'s). Public for the host tests. */
void scanStep();

#ifdef KC_HOST
}  // namespace display
#include <stdio.h>
namespace display {
/* tools/list_dump.sh: when set, every list build() makes is written here, each slot as the ISR reads it
   (display.cpp, dumpList), so a change to the lists or to build() is checked on every list the host tests
   build, old dump against new. */
extern FILE* hostListDump;
#endif

}  // namespace display

#endif
