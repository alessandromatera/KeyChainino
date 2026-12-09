/*
 * selftest.h — the factory self-test: every LED on while a button is down.
 *
 * It starts only when Up alone is held while the chip starts from power (a
 * cell slid in, or USB plugged into a board with no cell), and never after a
 * watchdog reset. Up alone (Up + Down was hard to
 * hold while plugging in USB); Up with another
 * button is not it. With USB, Up also keeps the bootloader's drive shut
 * (boot/main.cpp). Nothing is stored: without those buttons
 * a new cell behaves as ever (the board sleeps until Left + A).
 *
 * First a text scrolls once with the board's IDs, as the link's INFO gives
 * them: "FW" and the firmware image's sum (image=), then "ID" and the
 * chip's 16-digit unique ID in fours (uid=; its first four are the board's
 * name). It tracks which board went to whom. A new press skips it.
 *
 * Then all it does: while any button is down (one or several), all 144 LEDs
 * are on at full level; with none down, all are off. So each button is
 * checked by pressing it, and every LED by eye each time. Nothing else:
 * no sound, no steps, B + A has no meaning in it.
 *
 * It ends after SELFTEST_IDLE_MS with no button down (so a board left in
 * it doesn't run its cell down), or when the power goes. main() then
 * carries on as a normal start would: sleep on battery, the menu on USB.
 */
#ifndef KC_SELFTEST_H
#define KC_SELFTEST_H

#include "board.h"

#define SELFTEST_IDLE_MS 60000  // no button down this long: it ends

namespace selftest {

/* At power-on, right after hw::init(): Up alone held (twice, 30 ms apart,
   so a contact bouncing at start-up doesn't count) and not a watchdog
   reset. */
bool requested(bool watchdogReset);

/* Run it. The display must be started. */
void run();

}  // namespace selftest

#endif
