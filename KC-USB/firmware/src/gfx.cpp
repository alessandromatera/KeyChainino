#include "gfx.h"

namespace gfx {

void hline(int8_t x0, int8_t x1, int8_t y, uint8_t v) {
  if (x0 > x1) { int8_t t = x0; x0 = x1; x1 = t; }
  for (int8_t x = x0; x <= x1; x++) px(x, y, v);
}

void vline(int8_t x, int8_t y0, int8_t y1, uint8_t v) {
  if (y0 > y1) { int8_t t = y0; y0 = y1; y1 = t; }
  for (int8_t y = y0; y <= y1; y++) px(x, y, v);
}

/* Bresenham, sufficient for the few diagonals the games draw. */
void line(int8_t x0, int8_t y0, int8_t x1, int8_t y1, uint8_t v) {
  int8_t dx = abs(x1 - x0), dy = -abs(y1 - y0);
  int8_t sx = (x0 < x1) ? 1 : -1, sy = (y0 < y1) ? 1 : -1;
  int8_t err = dx + dy;
  for (;;) {
    px(x0, y0, v);
    if (x0 == x1 && y0 == y1) break;
    int8_t e2 = 2 * err;
    if (e2 >= dy) { err += dy; x0 += sx; }
    if (e2 <= dx) { err += dx; y0 += sy; }
  }
}

void rect(int8_t x, int8_t y, int8_t w, int8_t h, uint8_t v) {
  if (w <= 0 || h <= 0) return;
  hline(x, x + w - 1, y, v);
  hline(x, x + w - 1, y + h - 1, v);
  vline(x, y, y + h - 1, v);
  vline(x + w - 1, y, y + h - 1, v);
}

void fillRect(int8_t x, int8_t y, int8_t w, int8_t h, uint8_t v) {
  for (int8_t yy = y; yy < y + h; yy++) hline(x, x + w - 1, yy, v);
}

void circle(int8_t cx, int8_t cy, int8_t r, uint8_t v) {
  int8_t x = 0, y = r;
  int8_t f = 1 - r;
  px(cx, cy + r, v);
  px(cx, cy - r, v);
  px(cx + r, cy, v);
  px(cx - r, cy, v);
  while (x < y) {
    if (f >= 0) { y--; f += 2 - 2 * y; }
    x++;
    f += 1 + 2 * x;
    px(cx + x, cy + y, v); px(cx - x, cy + y, v);
    px(cx + x, cy - y, v); px(cx - x, cy - y, v);
    px(cx + y, cy + x, v); px(cx - y, cy + x, v);
    px(cx + y, cy - x, v); px(cx - y, cy - x, v);
  }
}

void drawIconP(const uint16_t* rows, uint8_t v, int8_t ox, int8_t oy) {
  for (uint8_t y = 0; y < MATRIX_H; y++) {
    uint16_t w = pgm_read_word(&rows[y]);
    for (uint8_t x = 0; x < MATRIX_W; x++) {
      if (w & ((uint16_t)1 << x)) px((int8_t)(x + ox), (int8_t)(y + oy), v);
    }
  }
}

/* 3x5 digits, one byte per row, bit 2 = left column. */
static const uint8_t DIGITS[10][5] PROGMEM = {
    {7, 5, 5, 5, 7}, {2, 6, 2, 2, 7}, {7, 1, 7, 4, 7}, {7, 1, 3, 1, 7}, {5, 5, 7, 1, 1},
    {7, 4, 7, 1, 7}, {7, 4, 7, 5, 7}, {7, 1, 2, 2, 2}, {7, 5, 7, 5, 7}, {7, 5, 7, 1, 7},
};

void digit(int8_t x, int8_t y, uint8_t d, uint8_t v) {
  if (d > 9) return;
  for (uint8_t r = 0; r < 5; r++) {
    uint8_t bits = pgm_read_byte(&DIGITS[d][r]);
    for (uint8_t c = 0; c < 3; c++) {
      if (bits & (4 >> c)) px((int8_t)(x + c), (int8_t)(y + r), v);
    }
  }
}

int8_t number(int8_t xRight, int8_t y, uint16_t n, uint8_t v) {
  int8_t x = (int8_t)(xRight - 2);
  do {
    digit(x, y, (uint8_t)(n % 10), v);
    n /= 10;
    x = (int8_t)(x - 4);
  } while (n);
  return (int8_t)(x + 4);
}

void invert() {
  for (uint8_t i = 0; i < MATRIX_W * MATRIX_H; i++) {
    uint8_t v = display::fb[i];
    if (v) display::fb[i] = (uint8_t)(8 - v);
  }
}

void dim(uint8_t num) {
  for (uint8_t i = 0; i < MATRIX_W * MATRIX_H; i++) {
    uint8_t v = display::fb[i];
    if (!v) continue;
    v = (uint8_t)(v * num / 8);
    display::fb[i] = v > BR_LOW ? v : BR_LOW;
  }
}

void shift(int8_t dx, int8_t dy) {
  uint8_t tmp[MATRIX_W * MATRIX_H];
  memcpy(tmp, display::fb, sizeof(tmp));
  memset(display::fb, 0, sizeof(tmp));
  for (int8_t x = 0; x < MATRIX_W; x++) {
    for (int8_t y = 0; y < MATRIX_H; y++) {
      px((int8_t)(x + dx), (int8_t)(y + dy), tmp[x * MATRIX_H + y]);
    }
  }
}

}  // namespace gfx
