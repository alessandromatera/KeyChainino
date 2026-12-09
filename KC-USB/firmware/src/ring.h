/*
 * ring.h — the alarm's ring, also the end of a timer
 * (group 4: beeps that speed up).
 *
 * Groups of four short beeps at the piezo's loudest pitch (4 kHz), the
 * gap between groups shrinking from 1 s to 0.15 s over the first 20 s; the
 * picture lit while a group sounds, dim between. Always at the high
 * volume, whatever the sound setting (an alarm that can be silenced by a
 * setting isn't one). It ends with:
 *
 *   PRESSED  any button but A pressed, or A let go before RING_HOLD_MS
 *   HELD     A held RING_HOLD_MS (the alarm: off)
 *   MISSED   RING_MS with no answer (timers.h snoozes, up to 3 times)
 *
 * What was on the screen, the fade and the tune (a game's, paused or not)
 * come back as they were. Blocking; input::poll() runs throughout (the
 * watchdog is fed).
 */
#ifndef KC_RING_H
#define KC_RING_H

#include "board.h"

#define RING_HZ 4000
#define RING_BEEP_MS 70
#define RING_MS 60000UL    // a minute, then MISSED
#define RING_HOLD_MS 1000  // A held this long: HELD
#define RING_FAST_MS 20000 // the gaps reach their shortest by then

namespace ring {

enum Answer : uint8_t { PRESSED, HELD, MISSED };

/* draw(lit): the picture, lit (a group sounding) or not; the screen is
   clear when it is called. after(answer), if given: runs once the ring
   has stopped, before the screen and the tune come back (a word to say
   what the answer did). */
Answer run(void (*draw)(bool lit), void (*after)(Answer) = nullptr);

/* The gap after a group, t ms into the ring. */
uint16_t gapMs(uint32_t t);

/* Pictures for draw(): a bell (the timer); HH over MM in
   the 3x5 digits (the alarm: the time now). */
void drawBell(uint8_t v);
void drawTime(uint8_t hour, uint8_t minute, uint8_t v);

#ifdef KC_HOST
extern uint32_t rung;          // the tests: rings so far,
extern Answer lastAnswer;      // the last one's answer,
extern uint32_t lastAtMs;      // and when it began (host::nowMs())
#endif

}  // namespace ring

#endif
