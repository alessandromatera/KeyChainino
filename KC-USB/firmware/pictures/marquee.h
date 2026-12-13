/*
 * pictures/marquee.h — a text card: a few words that scroll across the matrix, round and round, non-stop, for as
 * long as the card is shown. The KeyChainino 144 Pictures' marquee (KeyChainino-144/KeyChainino_v144_pictures),
 * with the KC-USB's own scroller font (src/text.h's glyphOf: font_data.h, 7 rows tall, drawn on rows 2..8, one blank
 * column between letters; 0x7F a heart).
 *
 * The text is laid out once into columns when the card is shown; a frame is then the 12 columns seen at offset p:
 *
 *   screen column x shows text column (x - home + p) mod period
 *
 * home: where the text starts, and the frame slides and wake show (centred when it fits in 12 columns, else one
 * column in from the left edge). period: the text's width plus a gap, at least 12, so the text leaves on the left
 * while it comes back in on the right, and frame(period) is frame(0) again. The show (show.cpp) moves one column
 * every MARQUEE_STEP_MS, non-stop. The Kids drawing board (web/src/kids.html) draws the same frames with the same
 * numbers: keep the two in step.
 */
#ifndef KC_PICTURES_MARQUEE_H
#define KC_PICTURES_MARQUEE_H

#include <stdint.h>

#include "pictures.h"

#define MARQUEE_GAP 6        // blank columns between the end and the next start
#define MARQUEE_STEP_MS 70   // one column

namespace marquee {

void set(const char* s, uint8_t n);        // lay out n characters (ones the font has not are left out)
uint8_t period();                          // columns in one lap (>= 12)
void frame(uint8_t p, uint16_t rows[12]);  // the screen at offset p (0 = home)

}  // namespace marquee

#endif
