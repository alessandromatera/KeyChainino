/*
 * input.h — the KC-USB's 6 buttons: a D-pad on the left thumb, B and A
 * on the right.
 *
 * Every button is its own key: no button stands in for another. All
 * events come from levels debounced in poll():
 *
 *   held(m)      level: any button in m is down
 *   pressed(m)   consume: a button in m went down (once per press)
 *   released(m)  consume: a button in m came up
 *   repeated(m)  consume: like pressed(), and again while held
 *                (300 ms, then every 120 ms): menus, cursors, steps
 *   heldMs(btn)  how long one button has been down (0 if up): charge
 *                mechanics, a plunger, a long jump
 *   dx(), dy()   the D-pad as -1/0/+1 (Up is -1: screen rows grow down)
 *
 * Presses are delivered at once, the same poll they're seen in: nothing
 * is held back.
 *
 * The exit gesture: hold B + A, in every game and screen. Once both have
 * been down EXIT_FREEZE_MS the engine freezes the game and draws a ring
 * round the edge that fills over EXIT_HOLD_MS (engine::drawExitRing); exitHold() fires when it's full. Let go
 * before that and the engine pauses the round instead. Games shouldn't
 * give B + A held together a meaning.
 *
 * poll() once per loop. It also waits for the next interrupt first (the
 * core idles meanwhile), feeds the watchdog and watches for USB being
 * plugged in.
 */
#ifndef KC_INPUT_H
#define KC_INPUT_H

#include "board.h"

#define EXIT_FREEZE_MS 200  // B + A this long: the game freezes, the bar shows
#define EXIT_HOLD_MS 1200   // B + A this long: leave

namespace input {

void poll();
void flush();  // swallow what is down now: each must be lifted to count again (not activity)

uint8_t buttons();          // the 6 levels as BTN_* bits, as of the last poll()
bool held(uint8_t mask);    // any in mask down
bool pressed(uint8_t mask);
bool released(uint8_t mask);
bool repeated(uint8_t mask);
uint16_t heldMs(uint8_t btn);  // one BTN_* bit
int8_t dx();
int8_t dy();

/* The newest D-pad press as a heading, 0 up, 1 right, 2 down, 3 left, or
   -1: consumes the D-pad's presses. */
int8_t heading();

/* The exit gesture. */
bool exitHold();          // consume: B + A held to the end
uint8_t exitProgress();   // 0 = not holding; 1..255 while the ring fills
bool exitFrozen();        // B + A down for EXIT_FREEZE_MS or more

uint32_t lastActivity();   // millis() of the last press or release, or of a button held (up to 60 s after its edge)
void markActivity();       // now counts as activity: the wake gesture (seen asleep, not by poll())
uint32_t pressCount();     // changes with every press: compare it with an earlier value

#if KC_TWO_TEST || defined(KC_HOST)
/* The two-player test firmware (twotest/) and the host tests: a call at
   every poll() (after the idle, before the buttons are read), and button
   levels from elsewhere (the Mac, a bot) added to the board's own, some of
   whose can be left out. */
extern void (*passHook)();
extern uint32_t idleUs;  // with a hook: the time poll() spent idle, us (a busy % from it)
void inject(uint8_t held);
void ignore(uint8_t mask);
uint8_t injected();
#endif
#ifdef KC_HOST
/* The host tests' boot(): everything back to a fresh chip's zeroed RAM (a
   press latched by the previous test must not reach the next one). */
void hostReset();
#endif

}  // namespace input

#endif
