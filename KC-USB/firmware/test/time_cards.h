/*
 * time_cards.h — helpers the time cards' tests share (CLOCK, TIMER,
 * ALARM; group 4, 2026-11-13).
 */
#ifndef KC_TIME_CARDS_H
#define KC_TIME_CARDS_H

#include <string.h>

#include "tests.h"
#include "timers.h"
#include "toolin.h"
#include "wall.h"

static inline uint32_t tcAt(uint16_t y, uint8_t mo, uint8_t d, uint8_t h, uint8_t mi, uint8_t s = 0) {
  wall::Date x = {y, mo, d, h, mi, s, 0};
  return wall::join(x);
}

/* Virtual time may run this long in a test. */
static inline void tcLong(uint32_t ms) { host::deadlineMs = ms + 3600000UL; }

/* The picture, saved and compared. */
struct TcPic {
  uint8_t px[MATRIX_W * MATRIX_H];
  void grab() { memcpy(px, display::fb, sizeof(px)); }
  bool same(const TcPic& o) const { return memcmp(px, o.px, sizeof(px)) == 0; }
  int count(uint8_t lv, int y0 = 0, int y1 = MATRIX_H - 1) const {
    int n = 0;
    for (int x = 0; x < MATRIX_W; x++)
      for (int y = y0; y <= y1; y++) n += px[x * MATRIX_H + y] == lv;
    return n;
  }
  uint8_t at(int x, int y) const { return px[x * MATRIX_H + y]; }
};

/* Two numbers as the cards draw them (toolNums), as a picture; 0 = not drawn. */
static inline TcPic tcNums(uint8_t a, uint8_t b, uint8_t va, uint8_t vb) {
  TcPic p, keep;
  keep.grab();  // the card's own picture stays as it was
  gfx::clear();
  toolNums(a, b, va, vb);
  p.grab();
  memcpy(display::fb, keep.px, sizeof(keep.px));
  return p;
}
/* The top 11 rows only (a card's row 11 is its own). */
static inline bool tcTopSame(const TcPic& a, const TcPic& b) {
  for (int x = 0; x < MATRIX_W; x++)
    for (int y = 0; y < 11; y++)
      if (a.px[x * MATRIX_H + y] != b.px[x * MATRIX_H + y]) return false;
  return true;
}
static inline TcPic tcNow() {
  TcPic p;
  p.grab();
  return p;
}

#endif
