/*
 * power.h — sleep, the power-on gesture, and USB plug-in.
 *
 * Power on: press Left + A together (D-pad Left under the left thumb, A
 * under the right) and keep them down for 0.3 s, so a squeeze in a pocket
 * doesn't wake the board. Both are port A pins, which can always wake the
 * chip.
 * Asleep, every LED line is held at 0 V and the chip keeps its RAM
 * (datasheet: about 1.4 uA for the chip).
 *
 * USB: with a cell in, plugging in doesn't reset the chip, so WCH's ROM
 * never sees its boot pin. The firmware does it instead: plugging in with
 * B held hands the chip to the ROM bootloader (wch_flash.py), awake or
 * asleep, if it is the build the jump is written for
 * (hw::romBootloaderFits); with another one a cross shows for 1.5 s and
 * the board carries on. In a build behind our own bootloader (make BOOT=1,
 * src/kcboot.h), plugging in with Down held opens its drive instead
 * (hw::enterDrive). Plugging in with neither wakes the board.
 */
#ifndef KC_POWER_H
#define KC_POWER_H

#include "board.h"

namespace power {

/* At boot: USB present with B held -> ROM bootloader (with Down held, in a
   BOOT=1 build: our drive). */
void begin();

/* Blank the matrix and sleep until Left + A, or until USB is plugged in.
   Returns with the display scanning again. While asleep every button that can't wake the board has
   its pull-down on instead of its pull-up, so a pressed one draws
   nothing. */
void sleepUntilWake();

/* A wake nobody follows up (a squeeze in a pocket that managed Left + A):
   brand::wake() calls greeted() when the face is over, and from then
   leftAloneSinceWake() is true once WAKE_QUIET_MS have gone by on the cell
   with no press since the wake. The menu, and a pause woken back into,
   then sleep again at once instead of waiting out the sleep time (2026-11-15). Any press ends it for good:
   from there the sleep time counts from the last touch as ever. Never on
   USB, never before the first sleep (a start on USB, a watchdog reset). */
#define WAKE_QUIET_MS 5000
void greeted();
bool leftAloneSinceWake();
#ifdef KC_HOST
void hostReset();  // the host tests' boot(): as a fresh chip, never slept
extern uint32_t refusals;  // crosses shown for B + USB with a bootloader the jump doesn't fit
#endif

/* Called by input::poll(): USB plugged in with B held -> ROM bootloader. */
void service();

}  // namespace power

#endif
