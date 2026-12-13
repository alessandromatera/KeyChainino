/*
 * pictures/marquee.cpp — a text card's layout and frames (marquee.h).
 */
#include "marquee.h"

#include "board.h"
#include "text.h"

namespace marquee {

#define TOP_ROW 2                        // the scroller's rows: 2..8
#define COLS_MAX (PIC_TEXT_MAX * 6)      // the widest glyph is 5, plus its gap

static uint8_t cols[COLS_MAX];  // the text's columns, bit 0 = its top row
static uint8_t width;           // columns used (no gap after the last letter)
static uint8_t home;            // the home frame's first text column on screen
static uint8_t per;             // period()

void set(const char* s, uint8_t n) {
  width = 0;
  for (uint8_t i = 0; i < n; i++) {
    const uint8_t* g = text::glyphOf(s[i]);
    if (!g) continue;  // not in the font: left out
    uint8_t w = pgm_read_byte(g);
    if (width && width < COLS_MAX) cols[width++] = 0;  // the gap before every letter but the first
    for (uint8_t c = 0; c < w && width < COLS_MAX; c++) cols[width++] = pgm_read_byte(g + 1 + c);
  }
  home = (uint8_t)(width <= MATRIX_W ? (MATRIX_W - width) / 2 : 1);
  per = (uint8_t)(width + MARQUEE_GAP < MATRIX_W ? MATRIX_W : width + MARQUEE_GAP);
}

uint8_t period() { return per; }

void frame(uint8_t p, uint16_t rows[12]) {
  for (uint8_t y = 0; y < 12; y++) rows[y] = 0;
  for (uint8_t x = 0; x < MATRIX_W; x++) {
    int16_t c = (int16_t)((x - home + p) % per);
    if (c < 0) c = (int16_t)(c + per);
    if (c >= width) continue;
    uint8_t bits = cols[c];
    for (uint8_t b = 0; b < 7; b++) {
      if (bits & (1 << b)) rows[TOP_ROW + b] = (uint16_t)(rows[TOP_ROW + b] | (1u << x));
    }
  }
}

}  // namespace marquee
