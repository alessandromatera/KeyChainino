/*
 * text.h — the scroller, rethought: zero heap, zero copies.
 *
 * The classic library malloc()ed a rendered buffer of the whole string
 * (freed from inside the Timer2 ISR!). This one keeps three pointers and
 * streams glyph columns straight out of PROGMEM as it scrolls, so any
 * length works, PROGMEM strings scroll without a RAM copy, and there is
 * no allocation anywhere in the firmware.
 *
 * A message is up to two segments so "SCORE " (flash) + "123" (RAM digit
 * buffer) needs no string assembly. Text is drawn 7 rows tall, vertically
 * centered (rows 2..8), at full brightness.
 *
 * Non-blocking: start*() then call step() every TEXT_STEP_MS (the caller
 * paces it — menu and engine both do). step() shifts the framebuffer one
 * column left and feeds the next column in; it returns false when the
 * message has fully left the screen.
 *
 * The scroller draws at full brightness (BR_MAX) unless startR() is given
 * a level (BADGE's name scrolls at BR_HIGH). 0x7F is a heart.
 */
#ifndef RETHINK_TEXT_H
#define RETHINK_TEXT_H

#include "board.h"

#define TEXT_STEP_MS 50

namespace text {

void startP(const char* msgP);                     // one PROGMEM string
void startP2(const char* msgP, const char* ram);   // PROGMEM + RAM suffix
void startR(const char* ram, uint8_t level);       // one RAM string (NUL-ended), drawn at this level
/* After a start*(): the scroll moves only its own rows (2..8); what is
   drawn above and below stays where it is (the menu's position bar under
   a card's name). Every start*() goes back to moving the whole picture. */
void bandOnly();
/* After a start*(): the level the glyphs are drawn at (the menu's names
   at BR_HIGH). Every start*() but startR() goes back to BR_MAX. */
void level(uint8_t v);
void stop();                                       // abort (leaves fb as-is)
bool active();
bool step();  // advance one column; false = finished (and auto-stopped)

/* One character, standing still: centred across, rows 2..8 (the scroller's
   rows), at level v; the picture is not cleared or flushed. */
void drawChar(char c, uint8_t v);

/* The same with the glyph's left column at x0 (any column, clipped: a
   sliver of a neighbour at the edge), and a glyph's width (0: none). */
void drawCharAt(char c, int8_t x0, uint8_t v);
uint8_t charWidth(char c);
/* A glyph as the font keeps it: its width, then a byte a column (bit 0 the top row), or NULL. */
const uint8_t* glyphOf(char c);

}  // namespace text

#endif
