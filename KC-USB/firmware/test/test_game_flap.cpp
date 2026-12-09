/*
 * test_game_flap.cpp — FLAP: A and Up flap (nothing else does), gravity
 * and the ground, a held button doesn't hover, a bot flies the gaps, the
 * gaps narrow and the pipes speed up with the score.
 */
#include "tests.h"

/* run(g, 20) steps two frames; 19 ms is exactly one. */
static uint8_t fFrame(const GameDef& g) { return run(g, 19); }

static Box fBird() { return box(BR_MAX, BR_MAX); }

static uint8_t fTap(const GameDef& g, uint8_t btn) {
  thumb = btn;
  uint8_t r = fFrame(g);
  thumb = 0;
  return r != GAME_ON ? r : fFrame(g);
}

/* The nearest pipe column at or after x = 2: its first column, and the gap
   as rows [top, bot] (rows with no pixel there). */
struct Gap {
  int col, top, bot;
};
static Gap fNext() {
  Gap g = {-1, 0, 0};
  for (int x = 2; x < MATRIX_W && g.col < 0; x++) {
    int lit = 0;
    for (int y = 0; y < MATRIX_H; y++) lit += gfx::get((int8_t)x, (int8_t)y) >= BR_LOW && gfx::get((int8_t)x, (int8_t)y) < BR_MAX;
    if (lit) g.col = x;
  }
  if (g.col < 0) return g;
  g.top = -1;
  g.bot = -1;
  for (int y = 0; y < MATRIX_H; y++) {
    if (gfx::get((int8_t)g.col, (int8_t)y) == 0) {
      if (g.top < 0) g.top = y;
      g.bot = y;
    }
  }
  return g;
}

/* One frame of the bot: flap when below the middle of the next gap. */
static bool first_ = true;
static uint8_t fBot(const GameDef& g) {
  if (first_) {
    first_ = false;
    return fTap(g, BTN_A);  // the first flap starts the world
  }
  Box b = fBird();
  Gap n = fNext();
  int target = n.col < 0 ? 6 : (n.top + n.bot + 1) / 2;
  if (b.n == 1 && b.y0 > target) return fTap(g, BTN_A);
  return fFrame(g);
}

KC_TEST(flap_hovers_until_a_or_up) {
  const GameDef& g = gameNamed("FLAP");
  start(g);
  fFrame(g);
  Box b0 = fBird();
  CHECK(b0.n == 1 && b0.x0 == 2, "the bird is one pixel at x=2 (n %d, x %d)", b0.n, b0.x0);
  for (uint8_t b : {BTN_B, BTN_DOWN, BTN_LEFT, BTN_RIGHT}) {
    thumb = b;
    run(g, 150);
    thumb = 0;
    run(g, 150);
  }
  run(g, 800);
  CHECK(fBird().y0 == b0.y0, "B, Down, Left, Right do nothing: it hovers (y %d)", fBird().y0);
  fTap(g, BTN_A);
  run(g, 250);
  CHECK(fBird().y0 < b0.y0, "A flaps up (y %d -> %d)", b0.y0, fBird().y0);
  start(g);
  fFrame(g);
  fTap(g, BTN_UP);
  run(g, 250);
  CHECK(fBird().y0 < b0.y0, "Up flaps too (y %d -> %d)", b0.y0, fBird().y0);
}

KC_TEST(flap_gravity_and_ground_lose) {
  const GameDef& g = gameNamed("FLAP");
  start(g);
  fFrame(g);
  fTap(g, BTN_A);
  int top = 99;
  uint8_t r = GAME_ON;
  for (int i = 0; i < 400 && r == GAME_ON; i++) {
    r = fFrame(g);
    if (r == GAME_ON && fBird().n && fBird().y0 < top) top = fBird().y0;
  }
  CHECK(top <= 3, "a flap lifts it a few rows (top y %d)", top);
  CHECK(r == GAME_LOSE, "with no more flaps it falls and the round is lost (result %u)", r);
}

KC_TEST(flap_a_held_button_does_not_hover) {
  const GameDef& g = gameNamed("FLAP");
  start(g);
  fFrame(g);
  thumb = BTN_A;
  uint8_t r = run(g, 6000);
  thumb = 0;
  CHECK(r == GAME_LOSE, "holding A flaps once: it still falls (result %u)", r);
}

KC_TEST(flap_scores_pipes_narrows_gaps_and_speeds_up) {
  const GameDef& g = gameNamed("FLAP");
  start(g, 2);
  first_ = true;
  fFrame(g);
  Gap first = {-1, 0, 0};
  int period0 = 0, period1 = 0;
  int lastCol = -1, lastF = 0, f = 0;
  int maxScore = 0, narrow = 99;
  uint8_t r = GAME_ON;
  for (; f < 9000 && r == GAME_ON && engine::score < 16; f++) {
    Gap n = fNext();
    if (first.col < 0 && n.col >= 0) first = n;
    if (n.col >= 0 && n.col != lastCol) {
      if (n.col == lastCol - 1) {  // the pipe moved one column
        int p = f - lastF;
        if (engine::score == 0 && period0 == 0) period0 = p;
        if (engine::score >= 10) period1 = p;
      }
      lastCol = n.col;
      lastF = f;
    }
    if (n.col >= 3 && n.col <= 10 && engine::score >= 10 && n.bot - n.top + 1 < narrow) narrow = n.bot - n.top + 1;
    r = fBot(g);
    if ((int)engine::score > maxScore) maxScore = engine::score;
  }
  CHECK(engine::score >= 8, "the bot passes pipes and the score counts them (%u)", engine::score);
  CHECK(first.bot - first.top + 1 == 5, "the first gap is 5 rows (%d)", first.bot - first.top + 1);
  CHECK(narrow < 5, "later gaps are narrower (%d rows by score 10)", narrow);
  CHECK(period0 > 0 && period1 > 0 && period1 < period0, "the pipes speed up (%d -> %d frames per column)",
        period0, period1);
}
