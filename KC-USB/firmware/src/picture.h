/*
 * picture.h — a picture as DRAW keeps it: 12 x 12 pixels in PICTURE_BYTES
 * (72) bytes, row by row from the top left (index y * 12 + x), two pixels
 * to a byte, the even index in the low nibble, each a level 0..7 (BR_*,
 * board.h); a nibble of 8..15 reads as BR_MAX. The same bytes DRAW stores
 * in its slots (save.h, "Items") and later groups send and fetch.
 *
 * Nothing here touches the hardware: draw() writes the framebuffer, and
 * the caller flushes (or the engine does).
 */
#ifndef KC_PICTURE_H
#define KC_PICTURE_H

#include "board.h"
#include "save.h"

namespace picture {

/* The level at (x, y) (0 outside the picture): 0..7. */
uint8_t get(const uint8_t* pic, uint8_t x, uint8_t y);
/* Set it (v is masked to 0..7; outside: nothing). */
void set(uint8_t* pic, uint8_t x, uint8_t y, uint8_t v);
/* No pixel lit. */
bool blank(const uint8_t* pic);
/* All off. */
void clear(uint8_t* pic);
/* Draw the picture into the framebuffer with its left edge at column xoff
   (-11..11; what falls outside is clipped): every pixel in view is written,
   the dark ones too, and the rest of the screen is left as it is: a slide
   is draw(a, -k) then draw(b, 12 - k) on a cleared screen. */
void draw(const uint8_t* pic, int8_t xoff = 0);

}  // namespace picture

#endif
