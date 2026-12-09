#include "picture.h"

#include "display.h"
#include "gfx.h"

namespace picture {

uint8_t get(const uint8_t* pic, uint8_t x, uint8_t y) {
  if (x >= MATRIX_W || y >= MATRIX_H) return 0;
  uint8_t i = (uint8_t)(y * MATRIX_W + x);
  uint8_t n = (i & 1) ? (uint8_t)(pic[i >> 1] >> 4) : (uint8_t)(pic[i >> 1] & 15);
  return n >= BR_LEVELS ? BR_MAX : n;
}

void set(uint8_t* pic, uint8_t x, uint8_t y, uint8_t v) {
  if (x >= MATRIX_W || y >= MATRIX_H) return;
  uint8_t i = (uint8_t)(y * MATRIX_W + x);
  v &= 7;
  if (i & 1) pic[i >> 1] = (uint8_t)((pic[i >> 1] & 0x0F) | (v << 4));
  else pic[i >> 1] = (uint8_t)((pic[i >> 1] & 0xF0) | v);
}

bool blank(const uint8_t* pic) {
  for (uint8_t i = 0; i < PICTURE_BYTES; i++) {
    if (pic[i]) return false;
  }
  return true;
}

void clear(uint8_t* pic) { memset(pic, 0, PICTURE_BYTES); }

void draw(const uint8_t* pic, int8_t xoff) {
  for (uint8_t x = 0; x < MATRIX_W; x++) {
    int8_t sx = (int8_t)(x + xoff);
    if ((uint8_t)sx >= MATRIX_W) continue;
    for (uint8_t y = 0; y < MATRIX_H; y++) display::fb[sx * MATRIX_H + y] = get(pic, x, y);
  }
}

}  // namespace picture
