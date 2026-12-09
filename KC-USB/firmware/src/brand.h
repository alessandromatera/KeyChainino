/*
 * brand.h — the KC smile face, the brand, greeting and saying goodbye.
 *
 *   hello()    at power-on and after every wake: the face's dot fades in,
 *              winks, the smile draws itself out from the middle, with the
 *              hello jingle, twinkles rising to a high D (about 0.9 s; any
 *              new press skips it)
 *   goodbye()  before the board sleeps: the face appears, winks, and fades
 *              out with twinkles falling further apart (about 0.8 s), so
 *              you see it switching off, not dying
 *   The sounds are jingle_tables.h, generated from docs/jingles.html.
 *   wake()     sleep until Left + A or USB, then hello(). (Until
 *              2026-11-11 it also measured the cell and showed its level;
 *              the measurement lights a matrix line, seen as a flash of
 *              the first column, so it stayed on the BATTERY card
 *              only: battery.h.)
 *   sleep()    goodbye(), wake()
 *
 * The face is the KeyChainino's own drawing (icons.cpp): a dot over a
 * smile, as on the 8x8 and the KC144.
 */
#ifndef KC_BRAND_H
#define KC_BRAND_H

#include "board.h"

namespace brand {

bool hello();  // true if a press skipped it
void goodbye();
void wake();
void sleep();

}  // namespace brand

#endif
