/*
 * test_game_steroids.cpp — STEROIDS: Left/Right turn the ship through 8
 * headings (shown by the dim nose), Up thrusts and the ship keeps
 * drifting, the screen wraps, A fires along the heading, B is hyperspace,
 * rocks break big -> medium -> small at falling levels, the round can be
 * lost, and a bot that aims clears waves.
 */
#include "tests.h"

static const int SDX[8] = {0, 1, 1, 1, 0, -1, -1, -1};
static const int SDY[8] = {-1, -1, 0, 1, 1, 1, 0, -1};
static int sMod(int v) { return ((v % 12) + 12) % 12; }

static Box sShip() { return box(BR_MAX, BR_MAX); }

/* The heading shown by the nose (a BR_MID pixel next to the ship); the
   nose blinks while the ship is new, so give it a few frames. */
static int sHeading(const GameDef& g) {
  for (int tries = 0; tries < 10; tries++) {
    Box s = sShip();
    if (s.n == 1) {
      for (int h = 0; h < 8; h++)
        if (gfx::get((int8_t)sMod(s.x0 + SDX[h]), (int8_t)sMod(s.y0 + SDY[h])) == BR_MID) return h;
    }
    run(g, FRAME_MS);
  }
  return -1;
}

static int sCount(int lv) {
  int n = 0;
  for (int y = 0; y < MATRIX_H; y++)
    for (int x = 0; x < MATRIX_W; x++) n += gfx::get((int8_t)x, (int8_t)y) == lv;
  return n;
}
static int sLives() {
  int n = 0;
  for (int x = 0; x < 6; x++) n += gfx::get((int8_t)x, 0) == BR_LOW;
  return n;
}

/* Every rock is BR_HIGH, its size its shape: the pixels of each patch of
   touching BR_HIGH pixels (the screen wraps). sizes[n] counts the patches
   of n pixels (1 small, 2 medium, 4 big; rocks that touch make others). */
static void sPatches(int* sizes) {
  bool seen[MATRIX_W][MATRIX_H] = {};
  for (int y0 = 0; y0 < MATRIX_H; y0++)
    for (int x0 = 0; x0 < MATRIX_W; x0++) {
      if (seen[x0][y0] || gfx::get((int8_t)x0, (int8_t)y0) != BR_HIGH) continue;
      int stack[144][2], top = 0, n = 0;
      stack[top][0] = x0, stack[top][1] = y0, top++;
      seen[x0][y0] = true;
      while (top) {
        top--;
        int x = stack[top][0], y = stack[top][1];
        n++;
        for (int dy = -1; dy <= 1; dy++)
          for (int dx = -1; dx <= 1; dx++) {
            int nx = (x + dx + MATRIX_W) % MATRIX_W, ny = (y + dy + MATRIX_H) % MATRIX_H;
            if (seen[nx][ny] || gfx::get((int8_t)nx, (int8_t)ny) != BR_HIGH) continue;
            seen[nx][ny] = true;
            stack[top][0] = nx, stack[top][1] = ny, top++;
          }
      }
      if (n < 8) sizes[n]++;
    }
}

KC_TEST(steroids_left_right_turn_through_eight_headings) {
  const GameDef& g = gameNamed("STEROIDS");
  start(g);
  run(g, 100);
  Box s0 = sShip();
  CHECK(s0.n == 1 && sHeading(g) == 0, "the ship starts pointing up (nose heading %d)", sHeading(g));
  for (int i = 1; i <= 8; i++) {
    tap(g, BTN_RIGHT, 60, 40);
    CHECK(sHeading(g) == i % 8, "Right turns clockwise: step %d gives %d", i, sHeading(g));
  }
  tap(g, BTN_LEFT, 60, 40);
  CHECK(sHeading(g) == 7, "Left turns the other way (%d)", sHeading(g));
  tap(g, BTN_LEFT, 60, 40);
  CHECK(sHeading(g) == 6, "...step by step (%d)", sHeading(g));
  Box s1 = sShip();
  CHECK(s1.x0 == s0.x0 && s1.y0 == s0.y0, "turning doesn't move the ship");
  int h0 = sHeading(g);
  thumb = BTN_RIGHT;
  run(g, 1000);
  thumb = 0;
  CHECK(sHeading(g) != h0, "held, it keeps turning");
}

KC_TEST(steroids_thrust_gives_inertia_and_the_screen_wraps) {
  const GameDef& g = gameNamed("STEROIDS");
  start(g);
  run(g, 100);
  Box s0 = sShip();
  thumb = BTN_UP;
  run(g, 300);
  thumb = 0;
  Box s1 = sShip();
  CHECK(s1.x0 == s0.x0 && s1.y0 < s0.y0, "Up thrusts along the heading (y %d -> %d)", s0.y0, s1.y0);
  run(g, 60);
  Box a = sShip();
  run(g, 200);
  Box b = sShip();
  CHECK(a.y0 != b.y0 || a.x0 != b.x0, "let go of Up and it keeps drifting (y %d -> %d)", a.y0, b.y0);
  /* keep drifting past the top edge: the ship comes back at the bottom */
  int prev = b.y0, wraps = 0;
  for (int i = 0; i < 100; i++) {
    run(g, FRAME_MS);
    Box c = sShip();
    if (c.n != 1) continue;
    if (c.y0 - prev >= 8) wraps++;
    prev = c.y0;
  }
  CHECK(wraps >= 1, "it wraps from the top to the bottom");
}

KC_TEST(steroids_drag_is_slow) {
  const GameDef& g = gameNamed("STEROIDS");
  int d1 = 0, d2 = 0;
  for (uint32_t seed = 1; seed <= 10; seed++) {  // a seed where no rock gets in the way
    start(g, seed);
    run(g, 100);
    thumb = BTN_UP;
    run(g, 500);
    thumb = 0;
    d1 = d2 = 0;
    int prev = sShip().y0;
    for (int i = 0; i < 25; i++) { run(g, FRAME_MS); int y = sShip().y0; d1 += sMod(prev - y); prev = y; }
    for (int i = 0; i < 50; i++) run(g, FRAME_MS);
    prev = sShip().y0;
    for (int i = 0; i < 25; i++) { run(g, FRAME_MS); int y = sShip().y0; d2 += sMod(prev - y); prev = y; }
    if (sLives() == 3) break;
  }
  /* the speed 0.5 s after the thrust, and 1.5 s later: lower but not zero */
  CHECK(d1 > 0, "moving at first (%d px in 0.5 s)", d1);
  CHECK(d2 < d1 && d2 > 0, "slower later but still drifting (%d -> %d px)", d1, d2);
}

KC_TEST(steroids_a_fires_along_the_heading) {
  const GameDef& g = gameNamed("STEROIDS");
  start(g);
  run(g, 100);
  tap(g, BTN_RIGHT, 60, 40);
  tap(g, BTN_RIGHT, 60, 40);  // heading 2: right
  CHECK(sHeading(g) == 2, "pointing right");
  int shots = 0;
  for (int y = 1; y < 12; y++)
    for (int x = 0; x < 12; x++) shots += gfx::get((int8_t)x, (int8_t)y) == BR_BRIGHT;
  CHECK(shots == 0, "nothing fires without A");
  Box p = sShip();
  thumb = BTN_A;
  run(g, 40);
  thumb = 0;
  Box b0 = box(BR_BRIGHT, BR_BRIGHT, 1, 11);
  CHECK(b0.n == 1 && b0.y0 == p.y0 && (b0.x0 == sMod(p.x0 + 1) || b0.x0 == sMod(p.x0 + 2)), "A fires from the nose, along the heading");
  run(g, 100);
  Box b1 = box(BR_BRIGHT, BR_BRIGHT, 1, 11);
  CHECK(b1.n == 1 && b1.y0 == p.y0 && sMod(b1.x0 - b0.x0) >= 1, "...and the shot flies on (x %d -> %d)", b0.x0, b1.x0);
  /* a diagonal heading fires diagonally */
  start(g);
  run(g, 100);
  tap(g, BTN_RIGHT, 60, 40);  // heading 1: up-right
  p = sShip();
  thumb = BTN_A;
  run(g, 40);
  thumb = 0;
  b0 = box(BR_BRIGHT, BR_BRIGHT, 1, 11);
  CHECK(b0.n == 1 && b0.x0 - p.x0 == p.y0 - b0.y0 && sMod(b0.x0 - p.x0) >= 1 && sMod(b0.x0 - p.x0) <= 2, "diagonal heading, diagonal shot");
}

KC_TEST(steroids_hyperspace_moves_the_ship) {
  const GameDef& g = gameNamed("STEROIDS");
  start(g, 5);
  run(g, 100);
  Box s0 = sShip();
  int moved = 0;
  for (int i = 0; i < 6; i++) {
    Box before = sShip();
    tap(g, BTN_B, 60, 700);
    Box after = sShip();
    if (after.n == 1 && (after.x0 != before.x0 || after.y0 != before.y0)) moved++;
  }
  CHECK(moved >= 3, "B jumps the ship to a new spot (%d of 6 jumps moved it; start %d,%d)", moved, s0.x0, s0.y0);
}

/* A bot: turn toward the heading with a rock in line and fire; thrust
   never; step aside with hyperspace if a rock is on the ship. */
static uint8_t sBot(const GameDef& g, uint32_t ms, int* sizeSeen, uint16_t* deltaSeen) {
  for (uint32_t t = 0; t < ms; t += FRAME_MS) {
    Box s = sShip();
    uint8_t keys = 0;
    int h = sHeading(g);
    if (s.n == 1 && h >= 0) {
      int best = -1, bestD = 99;
      for (int k = 0; k < 8; k++) {
        for (int d = 1; d <= 8; d++) {
          if (d == 1 && k == h) continue;  // the nose
          uint8_t v = gfx::get((int8_t)sMod(s.x0 + SDX[k] * d), (int8_t)sMod(s.y0 + SDY[k] * d));
          if (v == BR_HIGH) {  // a rock
            if (d < bestD) { bestD = d; best = k; }
            break;
          }
        }
      }
      if (best >= 0) {
        int diff = (best - h + 8) % 8;
        if (diff == 0) { if (t / FRAME_MS % 6 == 0) keys = BTN_A; }
        else keys = diff <= 4 ? BTN_RIGHT : BTN_LEFT;
      }
    }
    thumb = keys;
    uint16_t sc = engine::score;
    uint8_t r = run(g, FRAME_MS);
    thumb = 0;
    if (engine::score > sc) deltaSeen[engine::score - sc < 100 ? (engine::score - sc) : 99]++;
    int patch[8] = {0};
    sPatches(patch);
    if (patch[2]) sizeSeen[1]++;  // a medium rock: 2 pixels
    if (patch[1]) sizeSeen[2]++;  // a small one: 1
    if (r != GAME_ON) return r;
    if (keys & (BTN_LEFT | BTN_RIGHT)) run(g, 2 * FRAME_MS);
  }
  return GAME_ON;
}

KC_TEST(steroids_rocks_break_big_to_medium_to_small) {
  const GameDef& g = gameNamed("STEROIDS");
  start(g, 4);
  run(g, 100);
  CHECK(sCount(BR_HIGH) == 8, "two big rocks (2 x 2 pixels, high) at the start (%d px)", sCount(BR_HIGH));
  CHECK(sCount(BR_MID) <= 1, "the nose is the one mid pixel");
  CHECK(sLives() >= 2 && sLives() <= 3, "the lives show while the ship is new (a rock may cover one) (%d)", sLives());
  run(g, 2000);
  CHECK(sCount(BR_LOW) == 0, "...and nothing but rocks and the ship once it is flying");
  int size[3] = {0, 0, 0};
  uint16_t delta[100];
  memset(delta, 0, sizeof delta);
  uint8_t r = GAME_ON;
  for (int i = 0; i < 40 && r == GAME_ON; i++) r = sBot(g, 1000, size, delta);
  CHECK(delta[10] > 0, "a big rock is worth 10");
  CHECK(size[1] > 0, "medium rocks (2 pixels) appear when a big one breaks");
  CHECK(size[2] > 0, "small rocks (1 pixel) appear when a medium one breaks");
  CHECK(delta[20] > 0 && delta[50] > 0, "medium 20, small 50 (%u, %u)", delta[20], delta[50]);
  CHECK(engine::score >= 80, "the score counts (%u)", engine::score);
}

KC_TEST(steroids_a_bot_clears_a_wave_and_the_next_comes) {
  const GameDef& g = gameNamed("STEROIDS");
  start(g, 4);
  int size[3] = {0, 0, 0};
  uint16_t delta[100];
  memset(delta, 0, sizeof delta);
  uint8_t r = GAME_ON;
  int emptySeen = 0, bigs = 0;
  for (int i = 0; i < 6000 && r == GAME_ON && !(emptySeen && bigs); i++) {
    r = sBot(g, 100, size, delta);
    if (sCount(BR_HIGH) == 0) emptySeen = 1;  // rocks are BR_HIGH, nothing else is
    if (emptySeen && sCount(BR_HIGH) >= 12) bigs = 1;
  }
  CHECK(emptySeen, "the bot clears the screen (result %u, score %u)", r, engine::score);
  CHECK(bigs, "...and the next wave brings three big rocks");
}

KC_TEST(steroids_the_round_can_be_lost) {
  const GameDef& g = gameNamed("STEROIDS");
  start(g);
  uint8_t r = GAME_ON;
  int lives = 3, lost = 0;
  for (int i = 0; i < 6000 && r == GAME_ON; i++) {
    r = run(g, 100);
    int l = sLives();
    if (l == 0 || l > 3) continue;  // not shown in play; a wave-clear sweep covers the row
    if (l < lives) lost++;
    lives = l;
  }
  CHECK(lost >= 1, "a rock that hits the ship costs a life");
  CHECK(r == GAME_LOSE, "three lives lost end the round (result %u)", r);
}
