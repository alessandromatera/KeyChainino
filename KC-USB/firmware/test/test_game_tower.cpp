/*
 * test_game_tower.cpp — TOWER: the row slides and bounces, only A drops
 * it, the overhang is cut (and falls dimly), a perfect drop keeps the
 * width, two in a row give a pixel back, a miss loses, the top wins, the slide speeds up, the notes play.
 */
#include "tests.h"

/* run(g, 20) steps two frames; 19 ms is exactly one. */
static uint8_t tFrame(const GameDef& g) { return run(g, 19); }

/* The sliding row: the topmost row holding a BR_MAX pixel (a shimmering
   row of the tower lies below it). */
static Box tCur() {
  for (int y = 0; y < MATRIX_H; y++) {
    Box b = box(BR_MAX, BR_MAX, y, y);
    if (b.n) return b;
  }
  return Box{0, 0, 0, 0, 0};
}
/* Any lit tower pixel in row y (levels LOW and up). */
static Box tRow(int y) { return box(BR_MID, BR_MAX, y, y); }  // BR_LOW: the falling cut-off

static uint8_t tDrop(const GameDef& g) {
  thumb = BTN_A;
  uint8_t r = tFrame(g);
  thumb = 0;
  return r != GAME_ON ? r : tFrame(g);
}

/* Frames the sliding row takes to step 1 pixel, twice (the second step is
   a whole period). */
static int tPeriod(const GameDef& g) {
  int x = tCur().x0, steps = 0, f = 0, first = 0;
  for (int i = 0; i < 80 && steps < 2; i++) {
    tFrame(g);
    f++;
    if (tCur().x0 != x) {
      x = tCur().x0;
      if (++steps == 1) first = f;
    }
  }
  return f - first;
}

/* Drop when the row is over the one below. Returns the game result. */
static uint8_t tPerfect(const GameDef& g, int untilScore) {
  for (int i = 0; i < 4000 && engine::score < (unsigned)untilScore; i++) {
    Box c = tCur();
    if (!c.n) return tFrame(g);
    Box below = tRow(c.y0 + 1);
    uint8_t r = (c.x0 == below.x0) ? tDrop(g) : tFrame(g);
    if (r != GAME_ON) return r;
  }
  return GAME_ON;
}

KC_TEST(tower_row_slides_and_bounces) {
  const GameDef& g = gameNamed("TOWER");
  start(g);
  tFrame(g);
  Box c = tCur();
  CHECK(c.n == 6 && c.h() == 1 && c.y0 == 10, "a 6-wide row sits on the base (n %d, y %d)", c.n, c.y0);
  Box base = tRow(11);
  CHECK(base.n == 6, "the base is 6 wide (%d)", base.n);
  int lo = 99, hi = -1;
  for (int i = 0; i < 400; i++) {
    tFrame(g);
    Box b = tCur();
    CHECK(b.n == 6, "the row stays 6 wide (%d)", b.n);
    if (b.x0 < lo) lo = b.x0;
    if (b.x1 > hi) hi = b.x1;
  }
  CHECK(lo == 0 && hi == 11, "it slides wall to wall (%d..%d)", lo, hi);
}

KC_TEST(tower_only_a_drops_the_row) {
  const GameDef& g = gameNamed("TOWER");
  start(g);
  tFrame(g);
  for (uint8_t b : {BTN_UP, BTN_DOWN, BTN_LEFT, BTN_RIGHT, BTN_B}) {
    thumb = b;
    run(g, 100);
    thumb = 0;
    run(g, 100);
  }
  CHECK(tCur().y0 == 10 && engine::score == 0, "no other button drops it (y %d)", tCur().y0);
  tPerfect(g, 1);
  CHECK(tCur().y0 == 9, "A drops it: a new row starts above (y %d)", tCur().y0);
  CHECK(tRow(10).n > 0, "...and the dropped one is in the tower");
  CHECK(engine::score == 1, "score counts the row (%u)", engine::score);
  for (int i = 0; i < 100 && tCur().x0 != tRow(10).x0; i++) tFrame(g);
  thumb = BTN_A;  // aligned, and held: one drop per press
  run(g, 600);
  thumb = 0;
  CHECK(engine::score == 2 && tCur().y0 == 8, "a held A drops once (score %u, y %d)", engine::score,
        tCur().y0);
}

KC_TEST(tower_overhang_is_cut_and_falls_dimly) {
  const GameDef& g = gameNamed("TOWER");
  start(g);
  for (int i = 0; i < 600 && tCur().x0 != 0; i++) tFrame(g);
  CHECK(tCur().x0 == 0, "row at the left wall");
  tDrop(g);
  Box t = tRow(10);
  CHECK(t.n == 3 && t.x0 == 3 && t.x1 == 5, "only the 3 pixels over the base stay (%d px, x %d..%d)", t.n,
        t.x0, t.x1);
  Box d = box(BR_LOW, BR_LOW);
  CHECK(d.n > 0 && d.x1 <= 2, "the cut part is there, dim, outside the tower (%d px)", d.n);
  int y0 = d.y0;
  run(g, 300);
  Box d2 = box(BR_LOW, BR_LOW);
  CHECK(d2.n == 0 || d2.y0 > y0, "...and falls (y %d -> %d)", y0, d2.n ? d2.y0 : 12);
  run(g, 1200);
  CHECK(box(BR_LOW, BR_LOW).n == 0, "...and is gone");
  CHECK(tCur().n == 3, "the next row is as wide as what is left (%d)", tCur().n);
}

KC_TEST(tower_miss_loses) {
  const GameDef& g = gameNamed("TOWER");
  start(g);
  for (int i = 0; i < 600 && tCur().x0 != 0; i++) tFrame(g);
  tDrop(g);  // 3 left, over x 3..5
  for (int i = 0; i < 600 && tCur().x0 != 9; i++) tFrame(g);
  CHECK(tCur().x0 == 9, "row at the right wall");
  uint8_t r = tDrop(g);
  if (r == GAME_ON) r = run(g, 2000);
  CHECK(r == GAME_LOSE, "dropping past the tower loses (result %u)", r);
  CHECK(engine::score == 1, "score = rows that stood (%u)", engine::score);
}

KC_TEST(tower_perfect_drops_keep_width_and_win) {
  const GameDef& g = gameNamed("TOWER");
  start(g);
  tFrame(g);
  uint8_t r = tPerfect(g, 1);
  CHECK(r == GAME_ON && engine::score == 1, "first drop (score %u)", engine::score);
  Box row = tRow(10);
  CHECK(row.n == 6, "a perfect drop keeps the width (%d)", row.n);
  CHECK(box(BR_MID, BR_MAX, 10, 10).n >= 4, "...and sparkles");
  CHECK(sound::busy(), "...with a note");
  r = tPerfect(g, 11);
  for (int i = 0; i < 100 && r == GAME_ON; i++) r = tFrame(g);
  CHECK(r == GAME_WIN, "11 perfect rows reach the top and win (result %u)", r);
  CHECK(engine::score == 11, "score = 11 rows (%u)", engine::score);
  int ok = 0;
  for (int y = 0; y < 12; y++) ok += tRow(y).n == 6;
  CHECK(ok == 12, "a full-width tower (%d rows)", ok);
}

/* Two perfect drops in a row give back a pixel cut off before, on the side with more room, up to the first row's six;
   a drop that isn't perfect starts the count again. */
KC_TEST(tower_perfect_drops_give_pixels_back) {
  const GameDef& g = gameNamed("TOWER");
  for (int side : {0, 6}) {
    start(g);
    for (int i = 0; i < 600 && tCur().x0 != side; i++) tFrame(g);
    tDrop(g);  // three pixels off one side
    CHECK(tCur().n == 3, "three left (%d)", tCur().n);
    Box was = tRow(10);
    tPerfect(g, 2);
    CHECK(tCur().n == 3 && tRow(9).n == 3, "one perfect drop: still three (%d)", tCur().n);
    tPerfect(g, 3);
    Box t = tRow(8);
    CHECK(tCur().n == 4 && t.n == 4, "the second in a row: four (%d, row %d)", tCur().n, t.n);
    CHECK(side == 0 ? t.x0 == was.x0 && t.x1 == was.x1 + 1 : t.x0 == was.x0 - 1 && t.x1 == was.x1,
          "...a pixel on the side with more room (%d..%d over %d..%d)", t.x0, t.x1, was.x0, was.x1);
    tPerfect(g, 4);  // one perfect
    for (int i = 0; i < 600; i++) {  // then one that hangs over by a pixel
      if (abs(tCur().x0 - tRow(tCur().y0 + 1).x0) == 1) break;
      tFrame(g);
    }
    tDrop(g);
    CHECK(tCur().n == 3, "a pixel cut (%d)", tCur().n);
    tPerfect(g, 6);
    CHECK(tCur().n == 3, "the count starts again: one perfect gives nothing (%d)", tCur().n);
    tPerfect(g, 7);
    CHECK(tCur().n == 4, "two do (%d)", tCur().n);
  }
}

KC_TEST(tower_rows_slide_faster_as_it_climbs) {
  const GameDef& g = gameNamed("TOWER");
  start(g);
  tFrame(g);
  int p0 = tPeriod(g);
  tPerfect(g, 8);
  int p1 = tPeriod(g);
  CHECK(p0 >= 7 && p1 < p0 - 2, "the slide speeds up (%d -> %d frames per pixel)", p0, p1);
}

KC_TEST(tower_notes_rise) {
  /* The note of the first and the last drop: the ISR's half period shrinks. */
  const GameDef& g = gameNamed("TOWER");
  start(g);
  tFrame(g);
  tPerfect(g, 1);
  sound::timerStep();
  uint32_t first = sound::halfPeriod();
  tPerfect(g, 9);
  sound::timerStep();
  uint32_t later = sound::halfPeriod();
  CHECK(first && later && later < first, "later drops sound higher (%u -> %u ticks)", (unsigned)first,
        (unsigned)later);
}
