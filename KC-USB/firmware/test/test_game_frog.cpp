/*
 * test_game_frog.cpp — FROG: one hop per D-pad press, the edges, A and B
 * doing nothing, rows scoring, losing the lives, and going on past the four bays
 * to win.
 */
#include "tests.h"

static Box fFrog() { return box(BR_MAX, BR_MAX); }

/* A start whose first road lane has no car near the start column. */
static void fSafeStart(const GameDef& g) {
  for (uint32_t seed = 1; seed < 50; seed++) {
    start(g, seed);
    run(g, 20);
    bool clear = true;
    for (int x = 2; x <= 8; x++) clear = clear && gfx::get((int8_t)x, 10) != BR_HIGH;
    if (clear) return;
  }
}

KC_TEST(frog_hops_once_per_press) {
  const GameDef& g = gameNamed("FROG");
  fSafeStart(g);
  Box a = fFrog();
  CHECK(a.n == 1 && a.x0 == 5 && a.y0 == 11, "starts at the bottom middle (%d,%d)", a.x0, a.y0);
  tap(g, BTN_RIGHT, 40, 40);
  CHECK(fFrog().x0 == 6 && fFrog().y0 == 11, "Right hops right (%d)", fFrog().x0);
  tap(g, BTN_LEFT, 40, 40);
  tap(g, BTN_LEFT, 40, 40);
  CHECK(fFrog().x0 == 4, "Left hops left (%d)", fFrog().x0);
  tap(g, BTN_DOWN, 40, 40);
  CHECK(fFrog().y0 == 11, "Down at the bottom does nothing");
  tap(g, BTN_A, 40, 40);
  tap(g, BTN_B, 40, 40);
  CHECK(fFrog().x0 == 4 && fFrog().y0 == 11, "A and B do nothing");
  thumb = BTN_UP;  // held: still one hop
  run(g, 100);
  CHECK(fFrog().y0 == 10, "Up hops up (y %d)", fFrog().y0);
  run(g, 120);
  thumb = 0;
  CHECK(fFrog().y0 != 9, "...once even when held (y %d)", fFrog().y0);
  fSafeStart(g);
  tap(g, BTN_UP, 40, 20);
  tap(g, BTN_DOWN, 40, 20);
  CHECK(fFrog().y0 == 11, "Down hops back (y %d)", fFrog().y0);
  for (int i = 0; i < 8; i++) tap(g, BTN_LEFT, 30, 30);
  CHECK(fFrog().x0 == 0, "stops at the left edge");
  for (int i = 0; i < 14; i++) tap(g, BTN_RIGHT, 30, 30);
  CHECK(fFrog().x0 == 11, "stops at the right edge");
}

KC_TEST(frog_traffic_squashes_and_lives_run_out) {
  const GameDef& g = gameNamed("FROG");
  start(g, 3);
  uint8_t r = GAME_ON;
  for (int i = 0; i < 400 && r == GAME_ON; i++) r = tap(g, BTN_UP, 40, 200);
  CHECK(r == GAME_LOSE, "hopping blindly drowns or gets squashed three times (result %u)", r);
}

KC_TEST(frog_rows_score) {
  const GameDef& g = gameNamed("FROG");
  fSafeStart(g);
  tap(g, BTN_UP, 40, 40);
  CHECK(engine::score == 1 && fFrog().y0 == 10, "a new row scores 1 (score %u)", engine::score);
  tap(g, BTN_DOWN, 40, 40);
  tap(g, BTN_UP, 40, 40);
  CHECK(engine::score == 1, "the same row again doesn't (score %u)", engine::score);
}

/* The bot: hop on when the cell ahead is safe, ride the logs, enter the
   nearest free bay. Returns the game result after ms. */
static uint8_t fBot(const GameDef& g, uint32_t ms) {
  for (uint32_t t = 0; t < ms; t += 100) {
    Box f = fFrog();
    uint8_t key = 0;
    if (f.n == 1) {
      int x = f.x0, y = f.y0;
      auto car = [](int cx, int cy) { return gfx::get((int8_t)cx, (int8_t)cy) == BR_HIGH; };
      auto log = [](int cx, int cy) { return cx >= 0 && cx <= 11 && gfx::get((int8_t)cx, (int8_t)cy) == BR_MID; };
      int drift = (y % 2 == 0) ? 1 : -1;  // the row's direction (even rows go right)
      bool edge = x + 2 * drift < 0 || x + 2 * drift > 11;
      if (y == 1) {
        int bx[4] = {1, 4, 7, 10}, best = -1;
        for (int i = 0; i < 4; i++)
          if (gfx::get((int8_t)bx[i], 0) == BR_OFF && (best < 0 || abs(bx[i] - x) < abs(best - x))) best = bx[i];
        if (x == best) key = BTN_UP;
        else if (edge && log(x - drift, 1)) key = drift > 0 ? BTN_LEFT : BTN_RIGHT;
        else if (edge && log(x, 2)) key = BTN_DOWN;
        else if (x < best && log(x + 1, 1)) key = BTN_RIGHT;
        else if (x > best && log(x - 1, 1)) key = BTN_LEFT;
      } else if (y >= 2 && y <= 5) {
        if (log(x, y - 1)) key = BTN_UP;
        else if (edge && log(x - drift, y)) key = drift > 0 ? BTN_LEFT : BTN_RIGHT;
        else if (edge && y < 5 && log(x, y + 1)) key = BTN_DOWN;
      } else {
        int st = (y % 2 == 0) ? -1 : 1;  // own row: cars come from this side
        bool threat = car(x + st, y) || car(x + 2 * st, y);
        bool free = !car(x, y - 1);
        if (y == 6) free = log(x, 5) && x > 1;  // row 5 drifts left
        if (y > 6 && y < 11 && y - 1 >= 7) free = free && !car(x + ((y - 1) % 2 == 0 ? -1 : 1), y - 1);
        if (free) key = BTN_UP;
        else if (threat && y != 6) {
          if (!car(x - st, y)) key = st > 0 ? BTN_LEFT : BTN_RIGHT;
          else if (y < 11 && !car(x, y + 1)) key = BTN_DOWN;
        }
      }
    }
    thumb = key;
    uint8_t r = run(g, 40);
    thumb = 0;
    if (r != GAME_ON) return r;
    r = run(g, 60);
    if (r != GAME_ON) return r;
  }
  return GAME_ON;
}

/* Plays a round to its end (or `ms`) and checks the score at each bay: twenty more, whatever it took to get there.
   Until firmware 1.1 a lost life made the rows new again, and a round with lives lost beat a perfect one. */
static uint8_t fPlay(const GameDef& g, uint32_t seed, int& bays, uint32_t ms = 400000) {
  start(g, seed);
  bays = 0;
  bool home = false;
  uint8_t r = GAME_ON;
  for (uint32_t t = 0; t < ms && r == GAME_ON; t += 100) {
    r = fBot(g, 100);
    bool now = fFrog().n == 1 && fFrog().y0 == 0;
    if (now && !home) {
      bays++;
      CHECK((int)engine::score == 20 * bays, "seed %u: bay %d at %u points", seed, bays, engine::score);
    }
    home = now;
  }
  return r;
}

KC_TEST(frog_goes_on_past_four_bays) {
  const GameDef& g = gameNamed("FROG");
  int most = 0, past = 0;
  for (uint32_t seed = 1; seed <= 40; seed++) {
    int bays;
    uint8_t r = fPlay(g, seed, bays);
    CHECK(r == GAME_LOSE, "seed %u: a round ends when the lives do (result %u, %d bays)", seed, r, bays);
    if (bays > most) most = bays;
    past += bays > 4;
  }
  CHECK(past >= 5, "past the first four bays in %d rounds of 40 (the most: %d)", past, most);
}

/* Lane 7 (400 ms a cell) timed at the start of the first and of the second crossing: the bays are open again,
   and it is quicker. */
KC_TEST(frog_the_bays_open_again_and_the_lanes_are_quicker) {
  const GameDef& g = gameNamed("FROG");
  auto open = [] {
    int n = 0;
    for (int x : {1, 4, 7, 10}) n += gfx::get((int8_t)x, 0) == BR_OFF;
    return n;
  };
  auto period = [&] {  // frames for ten steps of row 7, the frog at the start row meanwhile
    auto row = [] { int m = 0; for (int x = 0; x < 12; x++) m |= (gfx::get((int8_t)x, 7) == BR_HIGH) << x; return m; };
    int was = row(), steps = 0, f = 0, from = 0;
    while (steps < 11 && f < 800) {
      run(g, 19);
      f++;
      if (row() != was) { was = row(); if (++steps == 1) from = f; }
    }
    return f - from;
  };
  start(g, 1);
  int p1 = period(), p2 = 0;
  for (uint32_t seed = 1; seed <= 40 && !p2; seed++) {
    start(g, seed);
    int fours = 0;
    for (int i = 0; i < 4000 && !fours; i++) {
      if (fBot(g, 100) != GAME_ON) break;
      fours = open() == 0;
    }
    if (!fours) continue;
    CHECK(engine::score == 80, "four bays: 80 (%u)", engine::score);
    int dark = 0;
    for (int i = 0; i < 90 && fFrog().y0 != 11; i++) { run(g, 19); dark += open() == 3; }  // (the frog sits in one)
    CHECK(dark > 10, "the four blink before they open (%d frames dark)", dark);
    CHECK(fFrog().y0 == 11 && open() == 4, "a new frog, the four bays open (%d)", open());
    p2 = period();
  }
  CHECK(p1 == 200, "row 7: ten steps of 400 ms (%d frames)", p1);
  CHECK(p2 >= 175 && p2 <= 180, "the second time 12 %% shorter, a frame at most over (%d frames)", p2);
}

KC_TEST(frog_dying_never_pays) {
  const GameDef& g = gameNamed("FROG");
  /* squashed on the first row, up again: no second point */
  fSafeStart(g);
  tap(g, BTN_UP, 40, 40);
  CHECK(engine::score == 1, "the first row: 1 (%u)", engine::score);
  for (int i = 0; i < 600 && fFrog().y0 != 11; i++) run(g, 20);
  CHECK(fFrog().y0 == 11, "a car got it: back at the start");
  tap(g, BTN_UP, 40, 40);
  CHECK(engine::score == 1, "the same row after a lost life: still 1 (%u)", engine::score);
}

/* The picture reads as two dark strips between dim banks: the river's logs (one a lane, 5 to 7
   cells, BR_MID) and the road's cars (BR_HIGH). Until 2026-11-22 the water and the wall were BR_LOW
   with two to four logs a lane one light above: six lit rows that couldn't be read. */
KC_TEST(frog_the_river_is_one_log_a_lane_on_dark_water) {
  const GameDef& g = gameNamed("FROG");
  fSafeStart(g);
  int seen = 0;
  for (int f = 0; f < 60; f++) {
    if (run(g, 100) != GAME_ON) break;
    seen++;
    Box fr = fFrog();
    auto frogAt = [&](int x, int y) { return fr.n == 1 && fr.x0 == x && fr.y0 == y; };
    for (int x = 0; x < 12; x++) {
      bool bay = x == 1 || x == 4 || x == 7 || x == 10;
      CHECK(bay || gfx::get((int8_t)x, 0) == BR_LOW, "the wall is BR_LOW (%d)", x);
      CHECK(frogAt(x, 6) || gfx::get((int8_t)x, 6) == BR_LOW, "the median is BR_LOW (%d)", x);
      CHECK(frogAt(x, 11) || gfx::get((int8_t)x, 11) == BR_LOW, "the start is BR_LOW (%d)", x);
    }
    for (int y = 1; y <= 5; y++) {
      int lit = 0, runs = 0;
      for (int x = 0; x < 12; x++) {
        uint8_t v = gfx::get((int8_t)x, (int8_t)y), prev = gfx::get((int8_t)((x + 11) % 12), (int8_t)y);
        if (frogAt(x, y)) v = BR_MID;  // the frog rides a log
        if (frogAt((x + 11) % 12, y)) prev = BR_MID;
        CHECK(v == BR_OFF || v == BR_MID, "river row %d is dark water and BR_MID logs (%d at %d)", y, v, x);
        if (v == BR_MID) lit++;
        if (v == BR_MID && prev != BR_MID) runs++;
      }
      CHECK(runs == 1 && lit >= 5 && lit <= 7, "row %d: one log of 5-7 cells (%d logs, %d cells)", y, runs, lit);
    }
    for (int y = 7; y <= 10; y++)
      for (int x = 0; x < 12; x++) {
        uint8_t v = gfx::get((int8_t)x, (int8_t)y);
        CHECK(frogAt(x, y) || v == BR_OFF || v == BR_HIGH, "the road is dark with BR_HIGH cars (%d at %d,%d)", v, x, y);
      }
    if (f % 6 == 0) tap(g, BTN_UP, 40, 0);  // hop on now and then, so the frog crosses the lanes
  }
  CHECK(seen >= 20, "looked at %d pictures", seen);
}
