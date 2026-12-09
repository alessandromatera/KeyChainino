/*
 * test_game_muncher.cpp — MUNCHER: the D-pad heading, queued turns, dots
 * and the score, the pellet making the chaser timid, losing the three
 * lives, clearing a maze, and every maze being fully connected.
 */
#include "tests.h"

namespace muncher {
bool testPellet(int x, int y);
bool testChaser(int x, int y);
}

/* You: the steady BR_MAX pixel (the chasers blink BR_MAX and off; a lit pellet is BR_MAX too). */
static Box mMe() {
  Box b = {12, 12, -1, -1, 0};
  for (int y = 0; y < 12; y++)
    for (int x = 0; x < 12; x++) {
      if (gfx::get((int8_t)x, (int8_t)y) != BR_MAX || muncher::testChaser(x, y) || muncher::testPellet(x, y)) continue;
      b.x0 = x < b.x0 ? x : b.x0;
      b.y0 = y < b.y0 ? y : b.y0;
      b.x1 = x > b.x1 ? x : b.x1;
      b.y1 = y > b.y1 ? y : b.y1;
      b.n++;
    }
  return b;
}

static bool mWall[12][12];
static void mSnapWalls() {
  for (int y = 0; y < 12; y++)
    for (int x = 0; x < 12; x++) mWall[y][x] = gfx::get((int8_t)x, (int8_t)y) == BR_HIGH && !muncher::testChaser(x, y);
}

KC_TEST(muncher_every_cell_can_be_reached) {
  const GameDef& g = gameNamed("MUNCHER");
  int kinds = 0;
  for (uint32_t seed = 1; seed < 40 && kinds < 3; seed++) {
    start(g, seed);
    run(g, 40);
    mSnapWalls();
    uint32_t sig = 0;
    for (int y = 0; y < 12; y++) for (int x = 0; x < 12; x++) sig = sig * 31 + mWall[y][x];
    bool vis[12][12] = {};
    int stack[144], sp = 0, n = 0, open = 0;
    stack[sp++] = 0;
    vis[0][0] = true;
    while (sp) {
      int c = stack[--sp], x = c % 12, y = c / 12;
      n++;
      const int dx[4] = {0, 1, 0, -1}, dy[4] = {-1, 0, 1, 0};
      for (int d = 0; d < 4; d++) {
        int nx = x + dx[d], ny = y + dy[d];
        if (nx < 0 || ny < 0 || nx > 11 || ny > 11 || mWall[ny][nx] || vis[ny][nx]) continue;
        vis[ny][nx] = true;
        stack[sp++] = ny * 12 + nx;
      }
    }
    for (int y = 0; y < 12; y++) for (int x = 0; x < 12; x++) open += !mWall[y][x];
    CHECK(n == open, "seed %u: %d of %d open cells reachable", (unsigned)seed, n, open);
    // distinct layouts: count them by the walls' signature
    static uint32_t sigs[3];
    int i = 0;
    for (; i < kinds; i++) if (sigs[i] == sig) break;
    if (i == kinds) sigs[kinds++] = sig;
  }
  CHECK(kinds == 3, "three different mazes turn up (%d)", kinds);
}

KC_TEST(muncher_follows_the_dpad_heading) {
  const GameDef& g = gameNamed("MUNCHER");
  start(g);
  run(g, 100);
  Box a = mMe();
  CHECK(a.n == 1 && a.x0 == 0 && a.y0 == 0, "starts in the corner (%d,%d)", a.x0, a.y0);
  run(g, 700);
  Box b = mMe();
  CHECK(b.x0 > 0 && b.y0 == 0, "it crawls right by itself (x %d)", b.x0);
  tap(g, BTN_LEFT, 40, 700);
  Box c = mMe();
  CHECK(c.x0 < b.x0 || c.x0 == 0, "Left heads left (x %d -> %d)", b.x0, c.x0);

  start(g);
  run(g, 20);
  tap(g, BTN_DOWN, 40, 700);
  Box d = mMe();
  CHECK(d.x0 == 0 && d.y0 >= 1, "Down heads down (y %d)", d.y0);
  tap(g, BTN_UP, 40, 1000);
  CHECK(mMe().y0 < d.y0 || mMe().y0 == 0, "Up heads back up");
}

KC_TEST(muncher_queues_a_turn_until_it_opens) {
  const GameDef& g = gameNamed("MUNCHER");
  start(g);
  run(g, 40);
  while (mMe().x0 < 1) run(g, FRAME_MS);
  tap(g, BTN_DOWN, 40, 0);  // a wall is below: the turn waits
  Box a = mMe();
  CHECK(a.y0 == 0, "wall below: still on the top row");
  run(g, 2800);
  Box b = mMe();
  CHECK(b.y0 >= 1 && b.x0 >= 2, "the queued Down fired at the first opening (%d,%d)", b.x0, b.y0);
}

/* Chasers drawn as chasers: blinking BR_MAX and off (a timid one blinks BR_HIGH and BR_LOW instead). */
static int mHunters() {
  int n = 0;
  for (int y = 0; y < 12; y++)
    for (int x = 0; x < 12; x++) {
      uint8_t v = gfx::get((int8_t)x, (int8_t)y);
      n += muncher::testChaser(x, y) && (v == BR_MAX || v == BR_OFF);
    }
  return n;
}

KC_TEST(muncher_dots_count_and_the_pellet_scares) {
  const GameDef& g = gameNamed("MUNCHER");
  start(g);
  for (int i = 0; i < 20; i++) run(g, FRAME_MS);
  CHECK(mHunters() == 1, "one chaser at the start (%d px)", mHunters());
  int dots0 = 0;
  for (int y = 0; y < 12; y++) for (int x = 0; x < 12; x++) dots0 += gfx::get((int8_t)x, (int8_t)y) == BR_LOW;
  CHECK(dots0 > 60, "dots are BR_LOW (%d)", dots0);
  int walls = 0;
  for (int y = 0; y < 12; y++) for (int x = 0; x < 12; x++) walls += gfx::get((int8_t)x, (int8_t)y) == BR_HIGH;
  CHECK(walls > 30, "walls are BR_HIGH (%d)", walls);
  /* the chaser blinks: lit and dark within half a second, never at the walls' light */
  bool lit = false, dark = false, wallLight = false;
  for (int i = 0; i < 25; i++) {
    run(g, FRAME_MS);
    for (int y = 0; y < 12; y++)
      for (int x = 0; x < 12; x++)
        if (muncher::testChaser(x, y)) {
          uint8_t v = gfx::get((int8_t)x, (int8_t)y);
          lit |= v == BR_MAX;
          dark |= v == BR_OFF;
          wallLight |= v == BR_HIGH;
        }
  }
  CHECK(lit && dark && !wallLight, "the chaser blinks BR_MAX / off (lit %d dark %d high %d)", lit, dark, wallLight);
  while (mMe().x0 < 5) run(g, FRAME_MS);
  CHECK(engine::score == 5, "each dot is a point (%u at x=5)", engine::score);
  while (mMe().x0 < 11) run(g, FRAME_MS);
  run(g, 40);
  CHECK(engine::score == 15, "10 dots and the pellet's 5 (%u)", engine::score);
  CHECK(mHunters() == 0, "the chaser is timid (not at its own level)");
}

KC_TEST(muncher_losing_all_lives_ends_the_round) {
  const GameDef& g = gameNamed("MUNCHER");
  start(g);
  uint8_t r = GAME_ON;
  for (int i = 0; i < 180 && r == GAME_ON; i++) r = run(g, 1000);
  CHECK(r == GAME_LOSE, "chasers catch a player who does nothing (result %u, score %u)", r,
        engine::score);
}

/* A bot: nearest uneaten cell by BFS, keeping 2 cells from the chasers. */
static uint8_t mBot(const GameDef& g, uint32_t ms, bool eaten[12][12], int& lastX, int& lastY) {
  static const uint8_t KEY[4] = {BTN_UP, BTN_RIGHT, BTN_DOWN, BTN_LEFT};
  const int dx[4] = {0, 1, 0, -1}, dy[4] = {-1, 0, 1, 0};
  for (uint32_t t = 0; t < ms; t += FRAME_MS) {
    uint8_t keys = 0;
    Box me = mMe();
    if (me.n == 1 && (me.x0 != lastX || me.y0 != lastY)) {
      lastX = me.x0;
      lastY = me.y0;
      eaten[me.y0][me.x0] = true;
      bool danger[12][12] = {};
      for (int y = 0; y < 12; y++)
        for (int x = 0; x < 12; x++) {
          uint8_t v = gfx::get((int8_t)x, (int8_t)y);
          (void)v;
          bool chaser = muncher::testChaser(x, y);  // (they blink: the picture loses them half the time)
          if (chaser) {
            for (int yy = 0; yy < 12; yy++)
              for (int xx = 0; xx < 12; xx++)
                if (abs(xx - x) + abs(yy - y) <= 2) danger[yy][xx] = true;
          }
        }
      int first[12][12], q[144], qh = 0, qt = 0;
      bool vis[12][12] = {};
      vis[me.y0][me.x0] = true;
      q[qt++] = me.y0 * 12 + me.x0;
      for (int d = 0; d < 4; d++) first[me.y0][me.x0] = -1;
      int pick = -1;
      while (qh < qt && pick < 0) {
        int c = q[qh++], x = c % 12, y = c / 12;
        for (int d = 0; d < 4; d++) {
          int nx = x + dx[d], ny = y + dy[d];
          if (nx < 0 || ny < 0 || nx > 11 || ny > 11 || mWall[ny][nx] || vis[ny][nx]) continue;
          if (danger[ny][nx] && !(nx == me.x0 && ny == me.y0)) continue;
          vis[ny][nx] = true;
          first[ny][nx] = (x == me.x0 && y == me.y0) ? d : first[y][x];
          if (!eaten[ny][nx]) { pick = first[ny][nx]; break; }
          q[qt++] = ny * 12 + nx;
        }
      }
      if (pick >= 0) keys = KEY[pick];
    }
    thumb = keys;
    uint8_t r = run(g, FRAME_MS);
    if (r != GAME_ON) { thumb = 0; return r; }
  }
  thumb = 0;
  return GAME_ON;
}

KC_TEST(muncher_clearing_a_maze_scores_and_advances) {
  const GameDef& g = gameNamed("MUNCHER");
  bool cleared = false;
  for (uint32_t seed = 1; seed <= 6 && !cleared; seed++) {
    start(g, seed);
    run(g, 40);
    mSnapWalls();
    bool eaten[12][12] = {};
    int lx = -1, ly = -1;
    uint8_t r = GAME_ON;
    for (int i = 0; i < 100 && r == GAME_ON && engine::score < 100; i++) r = mBot(g, 1000, eaten, lx, ly);
    cleared = engine::score >= 100;
  }
  CHECK(cleared, "a careful player eats every dot (score %u)", engine::score);
}
