/*
 * pictures/show.h — everything that moves on the matrix:
 *
 *   slide()    the swift push from one picture to the next (ease-out, a one-pixel overshoot, a dim motion
 *              smear), then the new picture plays its show and its tune
 *   wake()     the picture rises into view, then plays its show
 *   bedtime()  the picture sinks away to the sleep tune before the board sleeps
 *   animate()  A: a built-in plays its own show and tune; a child's drawing the next generic effect (hop,
 *              jelly, sparkle, wave, flip, beat, burst, spin) and that effect's tune
 *   speaker()  B: a speaker for SPEAKER_MS (waves: the sound on, with its chirp; an X: off, silent), then the
 *              picture again
 *
 * Slides and wake/bedtime take a fraction of a second but keep polling the buttons; shows run from tick(), so
 * any press cuts them short straight away.
 */
#ifndef KC_PICTURES_SHOW_H
#define KC_PICTURES_SHOW_H

#include <stdint.h>

namespace show {

void wake();
void bedtime();
void slide(int8_t dir, bool vertical);  // to the book's place shown; +1: comes from the right (from below)
void animate();
void speaker(bool on);
void tick();   // a show's next frame when it is due; every pass of the loop
void reset();  // a new book (after a link session): the drawings' effects from the first again

}  // namespace show

#endif
