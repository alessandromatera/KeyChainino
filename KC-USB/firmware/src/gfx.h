/*
 * gfx.h — drawing on the greyscale framebuffer. Every routine takes a
 * level 0..7 (BR_OFF..BR_MAX, board.h); nothing here touches the
 * hardware: call display::flush() (or let the engine do it) to show the
 * result. Coordinates may be off screen: what falls outside is clipped.
 */
#ifndef RETHINK_GFX_H
#define RETHINK_GFX_H

#include "board.h"
#include "display.h"

namespace gfx {

inline void px(int8_t x, int8_t y, uint8_t v) {
  if ((uint8_t)x < MATRIX_W && (uint8_t)y < MATRIX_H) {
    display::fb[(uint8_t)x * MATRIX_H + (uint8_t)y] = v;
  }
}

inline uint8_t get(int8_t x, int8_t y) {
  if ((uint8_t)x < MATRIX_W && (uint8_t)y < MATRIX_H) {
    return display::fb[(uint8_t)x * MATRIX_H + (uint8_t)y];
  }
  return 0;
}

inline void clear() { memset(display::fb, 0, MATRIX_W * MATRIX_H); }
inline void fillAll(uint8_t v) { memset(display::fb, v, MATRIX_W * MATRIX_H); }

/* Draw only where it's brighter than what's there (overlays, glows). */
inline void lighten(int8_t x, int8_t y, uint8_t v) {
  if (get(x, y) < v) px(x, y, v);
}

/* Every lit pixel v becomes 8 - v (1<->7, 2<->6, 3<->5): a hit or death
   flash that keeps the scenery readable. Levels 1 and 2 show BR_LOW's
   light, so on the board BR_MAX and BR_BRIGHT flash down to BR_LOW and
   back. Flush to show. */
void invert();

/* Every pixel scaled by num/8 (levels round down, but a lit pixel stays
   at least BR_LOW, the dimmest light): a "paused" or background look. */
void dim(uint8_t num);

/* Move the whole picture by (dx, dy); what comes in is dark. */
void shift(int8_t dx, int8_t dy);

void hline(int8_t x0, int8_t x1, int8_t y, uint8_t v);
void vline(int8_t x, int8_t y0, int8_t y1, uint8_t v);
void line(int8_t x0, int8_t y0, int8_t x1, int8_t y1, uint8_t v);
void rect(int8_t x, int8_t y, int8_t w, int8_t h, uint8_t v);
void fillRect(int8_t x, int8_t y, int8_t w, int8_t h, uint8_t v);
void circle(int8_t cx, int8_t cy, int8_t r, uint8_t v);

/* Draw a packed 12-row PROGMEM bitmap (bit x of word y = pixel x,y),
   shifted by (ox, oy). */
void drawIconP(const uint16_t* rows, uint8_t v = BR_MAX, int8_t ox = 0, int8_t oy = 0);

/* 3x5 digits. number() draws n right-aligned so its last digit ends at
   column xRight, and returns the leftmost column used. */
void digit(int8_t x, int8_t y, uint8_t d, uint8_t v);
int8_t number(int8_t xRight, int8_t y, uint16_t n, uint8_t v);

}  // namespace gfx

#endif
