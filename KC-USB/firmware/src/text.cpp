#include "text.h"

#include "display.h"
#include "font_data.h"  // include from this file ONLY (see its header)

namespace text {

#define N_GLYPHS (sizeof(char_table) / sizeof(char_table[0]))
#define TEXT_TOP_ROW 2  // glyphs are 7 rows tall: rows 2..8 centers them

static const char* seg0;  // PROGMEM segment (or NULL)
static const char* seg1;  // RAM segment (or NULL)

static const unsigned char* glyph;  // current glyph (PROGMEM), NULL if none
static uint8_t glyphW, glyphCol;
static uint8_t gapCols;  // blank columns still owed after the current glyph
static uint8_t endCols;  // blank columns after the last glyph (full screen)
static bool run;
static bool band;  // only the glyphs' rows move (bandOnly())
static uint8_t lvl = BR_MAX;  // the level the scroller draws at (startR() sets it, the others reset it)

static void startCommon() {
  glyph = NULL;
  glyphW = glyphCol = 0;
  gapCols = 0;
  endCols = MATRIX_W;
  band = false;
  run = true;
}

static void startStock() { lvl = BR_MAX; }

void startP(const char* msgP) {
  startStock();
  seg0 = msgP;
  seg1 = NULL;
  startCommon();
}

void startP2(const char* msgP, const char* ram) {
  startStock();
  seg0 = msgP;
  seg1 = ram;
  startCommon();
}

void startR(const char* ram, uint8_t level) {
  seg0 = NULL;
  seg1 = ram;
  startCommon();
  lvl = level;
}

void bandOnly() { band = true; }

void level(uint8_t v) { lvl = v; }

void stop() { run = false; }

bool active() { return run; }

static char nextChar() {
  if (seg0) {
    char c = (char)pgm_read_byte(seg0);
    if (c) { seg0++; return c; }
    seg0 = NULL;
  }
  if (seg1) {
    char c = *seg1;
    if (c) { seg1++; return c; }
    seg1 = NULL;
  }
  return 0;
}

/* Produce the next 7-bit column of the message (bit 0 = top row). */
static uint8_t nextColumn() {
  for (;;) {
    if (glyphCol < glyphW) {
      return pgm_read_byte(glyph + 1 + glyphCol++);
    }
    if (gapCols) {
      gapCols--;
      return 0;
    }
    char c = nextChar();
    if (c) {
      uint8_t idx = (uint8_t)c - 0x20;
      if (idx >= N_GLYPHS) continue;  // unprintable: skip
      glyph = (const unsigned char*)pgm_read_ptr(&char_table[idx]);  // 32-bit pointers
      glyphW = pgm_read_byte(glyph);
      glyphCol = 0;
      gapCols = 1;  // one blank column between glyphs
      continue;
    }
    if (endCols) {
      endCols--;
      return 0;
    }
    run = false;
    return 0;
  }
}

/* A glyph with its left column at x0 (clipped), rows 2..8, at level v. */
void drawCharAt(char c, int8_t x0, uint8_t v) {
  uint8_t idx = (uint8_t)c - 0x20;
  if (idx >= N_GLYPHS) return;
  const unsigned char* g = (const unsigned char*)pgm_read_ptr(&char_table[idx]);
  uint8_t w = pgm_read_byte(g);
  for (uint8_t col = 0; col < w; col++) {
    uint8_t bits = pgm_read_byte(g + 1 + col);
    int8_t x = (int8_t)(x0 + col);
    if ((uint8_t)x >= MATRIX_W) continue;
    for (uint8_t b = 0; b < 7; b++) {
      if (bits & (1 << b)) display::fb[x * MATRIX_H + TEXT_TOP_ROW + b] = v;
    }
  }
}

const uint8_t* glyphOf(char c) {
  uint8_t idx = (uint8_t)c - 0x20;
  if (idx >= N_GLYPHS) return nullptr;
  return (const uint8_t*)pgm_read_ptr(&char_table[idx]);
}

uint8_t charWidth(char c) {
  uint8_t idx = (uint8_t)c - 0x20;
  if (idx >= N_GLYPHS) return 0;
  return pgm_read_byte(pgm_read_ptr(&char_table[idx]));
}

void drawChar(char c, uint8_t v) {
  uint8_t w = charWidth(c);
  if (w) drawCharAt(c, (int8_t)((MATRIX_W - w) / 2), v);
}

bool step() {
  if (!run) return false;

  /* Shift the whole framebuffer one column left (fb is column-major)... */
  if (band) {  // ...or only the glyphs' rows of it (bandOnly())
    for (uint8_t x = 0; x < MATRIX_W - 1; x++)
      memcpy(display::fb + x * MATRIX_H + TEXT_TOP_ROW, display::fb + (x + 1) * MATRIX_H + TEXT_TOP_ROW, 7);
    memset(display::fb + (MATRIX_W - 1) * MATRIX_H + TEXT_TOP_ROW, 0, 7);
  } else {
    memmove(display::fb, display::fb + MATRIX_H, (MATRIX_W - 1) * MATRIX_H);
    memset(display::fb + (MATRIX_W - 1) * MATRIX_H, 0, MATRIX_H);
  }

  /* ...and stream the next column in on the right. */
  uint8_t col = nextColumn();
  for (uint8_t b = 0; b < 7; b++) {
    if (col & (1 << b)) {
      display::fb[(MATRIX_W - 1) * MATRIX_H + TEXT_TOP_ROW + b] = lvl;
    }
  }
  display::flush();
  return run;
}

}  // namespace text
