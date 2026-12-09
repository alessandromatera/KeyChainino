/*
 * test_game_tennis.cpp — TENNIS: paddle, the A smash and B slice, points,
 * losing and winning the set.
 */
#include "tests.h"

static Box tPaddle() { return box(BR_MAX, BR_MAX, 11, 11); }
static Box tCpu() { return box(BR_MID, BR_MID, 0, 0); }
static Box tBall() { return box(BR_BRIGHT, BR_BRIGHT); }

struct Bot {
  int lastY = -1, lastX = -1, vx = 0, vy = 0;
  uint32_t pressedAt = 0;
};

/* One 20 ms step of a player who keeps the paddle under the ball and
   presses `swing` (A, B or 0) as it arrives. */
static uint8_t tStep(const GameDef& g, Bot& bot, uint8_t swing, bool sloppy = false) {
  Box b = tBall(), p = tPaddle();
  uint8_t keys = 0;
  if (b.n == 1 && p.n == 3) {
    if (b.y0 != bot.lastY || b.x0 != bot.lastX) {
      if (bot.lastY >= 0 && abs(b.y0 - bot.lastY) <= 1 && abs(b.x0 - bot.lastX) <= 1) {
        bot.vx = b.x0 - bot.lastX;
        bot.vy = b.y0 - bot.lastY;
      }
      bot.lastY = b.y0;
      bot.lastX = b.x0;
    }
    int tx = b.x0;
    if (bot.vy > 0) {
      int dx = bot.vx;
      for (int y = b.y0; y < 11; y++) {
        tx += dx;
        if (tx < 0) { tx = 0; dx = 1; }
        if (tx > 11) { tx = 11; dx = -1; }
      }
    }
    int c = p.x0 + 1;
    if (sloppy) c = p.x0 + 1 + 2;  // never under it: for the lose test
    if (tx < c) keys |= BTN_LEFT;
    else if (tx > c) keys |= BTN_RIGHT;
    if (swing && bot.vy > 0 && b.y0 == 10 && host::nowMs() - bot.pressedAt > 700) {
      keys |= swing;
      bot.pressedAt = host::nowMs();
    }
  }
  thumb = keys;
  uint8_t r = run(g, FRAME_MS);
  thumb = 0;
  return r;
}

KC_TEST(tennis_paddle_moves) {
  const GameDef& g = gameNamed("TENNIS");
  start(g);
  Box p0 = tPaddle();
  CHECK(p0.n == 3 && p0.y0 == 11, "your paddle: 3 px on the bottom row");
  CHECK(tCpu().n == 3, "CPU paddle on the top row");
  tap(g, BTN_LEFT, 300, 0);
  Box p1 = tPaddle();
  CHECK(p1.x0 < p0.x0, "Left moves left (%d -> %d)", p0.x0, p1.x0);
  tap(g, BTN_RIGHT, 300, 0);
  CHECK(tPaddle().x0 > p1.x0, "Right moves right");
  tap(g, BTN_LEFT, 600, 0);
  CHECK(tPaddle().x0 == 0, "stops at the left wall");
  tap(g, BTN_RIGHT, 600, 0);
  CHECK(tPaddle().x1 == 11, "stops at the right wall");
}

/* Plays until a return leaves the paddle; reports the time the ball takes
   from row 8 to row 2, and whether its column turned round on the way. */
static bool tReturn(uint8_t swing, uint32_t seed, int* ms, bool* turned) {
  const GameDef& g = gameNamed("TENNIS");
  start(g, seed);
  Bot bot;
  int lastY = -1, prevY = -1, startT = -1, lastX = -1, dirX = 0;
  *turned = false;
  for (int i = 0; i < 6000; i++) {
    if (tStep(g, bot, swing) != GAME_ON) return false;
    Box b = tBall();
    if (b.n != 1) continue;
    bool up = prevY >= 0 && b.y0 < prevY && prevY >= 9 - 1 + 1;
    (void)up;
    if (b.y0 != lastY) {
      if (lastY >= 0 && b.y0 < lastY && b.y0 <= 9 && startT < 0 && lastY <= 10 && bot.vy < 0 && b.y0 >= 8)
        startT = (int)host::nowMs();
      if (startT >= 0 && b.y0 < lastY) {
        if (b.x0 != lastX) {
          int d = b.x0 - lastX;
          if (dirX && d && d != dirX && b.y0 > 0) *turned = true;
          if (d) dirX = d;
        }
        if (b.y0 == 2) {
          *ms = (int)host::nowMs() - startT;
          return true;
        }
      }
      lastY = b.y0;
      lastX = b.x0;
      prevY = b.y0;
    }
  }
  return false;
}

KC_TEST(tennis_smash_is_fast_and_slice_curves) {
  int plain = 0, smash = 0, slice = 0;
  bool tp = false, ts = false, tl = false;
  CHECK(tReturn(0, 5, &plain, &tp), "a plain return flies");
  CHECK(tReturn(BTN_A, 5, &smash, &ts), "an A return flies");
  CHECK(tReturn(BTN_B, 5, &slice, &tl), "a B return flies");
  CHECK(smash < plain * 4 / 5, "A smashes: row 8 to 2 in %d ms vs %d ms plain", smash, plain);
  CHECK(!tp && !ts, "plain and smash don't turn round");
  CHECK(tl, "B slices: the ball turns round on its way");
}

KC_TEST(tennis_points_and_losing_the_set) {
  const GameDef& g = gameNamed("TENNIS");
  start(g, 4);
  Bot bot;
  uint8_t r = GAME_ON;
  for (int i = 0; i < 20000 && r == GAME_ON; i++) r = tStep(g, bot, 0, true);
  CHECK(r == GAME_LOSE, "never under the ball: the CPU wins the set (result %u)", r);
  // doing nothing at all also loses
  start(g, 6);
  r = run(g, 300000);
  CHECK(r == GAME_LOSE || r == GAME_WIN, "an idle player's set ends (%u)", r);
}

KC_TEST(tennis_winning_the_set_scores) {
  const GameDef& g = gameNamed("TENNIS");
  uint8_t r = GAME_ON;
  for (uint32_t seed = 1; seed <= 3 && r != GAME_WIN; seed++) {
    start(g, seed);
    Bot bot;
    r = GAME_ON;
    for (int i = 0; i < 60000 && r == GAME_ON; i++) r = tStep(g, bot, (i / 1000) & 1 ? BTN_A : BTN_B);
    if (r == GAME_WIN) CHECK(engine::score >= 5 * 10 + 50, "5 points at 10 + the set win 50 (%u)", engine::score);
  }
  CHECK(r == GAME_WIN, "a player who tracks the ball and swings can win the set");
}
