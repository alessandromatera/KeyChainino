/*
 * test_game_pinball.cpp — PINBALL: the flippers, the plunger, the flip, the
 * bumpers and targets, no trap on the table, nudge and tilt, losing the
 * three balls, the view following the ball.
 */
#include "tests.h"

namespace pinball {
void testPlace(int32_t x, int32_t y, int32_t vx, int32_t vy);
int32_t testBallX();
int32_t testBallY();
int32_t testVx();
int32_t testVy();
int testView();
int testBalls();
bool testTilt();
bool testDrained();
}  // namespace pinball

/* a point in the table, in 1/256 px */
static int32_t pq(double v) { return (int32_t)(v * 256); }
static void pPlace(const GameDef& g, double x, double y, double vx = 0, double vy = 0) {
  (void)g;
  pinball::testPlace(pq(x), pq(y), pq(vx), pq(vy));
}
static int pRow() { return pinball::testBallY() >> 8; }

/* The pixel of a flipper's tip on the screen (table row 19 up, 22 down). */
static uint8_t pTip(int side, bool up) {
  int x = side == 0 ? 3 : 6;
  return gfx::get((int8_t)x, (int8_t)((up ? 19 : 22) - pinball::testView()));
}

KC_TEST(pinball_each_flipper_rises_only_with_its_button) {
  const GameDef& g = gameNamed("PINBALL");
  start(g);
  run(g, 100);
  CHECK(pinball::testView() == 12, "the view rests at the bottom (%d)", pinball::testView());
  CHECK(pTip(0, false) == BR_HIGH && pTip(1, false) == BR_HIGH, "both flippers rest down");
  static const uint8_t none[] = {BTN_UP, BTN_RIGHT, BTN_B};
  for (uint8_t b : none) {
    thumb = b;
    run(g, 100);
    CHECK(pTip(0, false) == BR_HIGH && pTip(1, false) == BR_HIGH, "button %02x raises nothing", b);
  }
  thumb = BTN_LEFT;
  run(g, 100);
  CHECK(pTip(0, true) == BR_HIGH && pTip(1, false) == BR_HIGH, "Left raises the left flipper only");
  thumb = 0;
  run(g, 100);
  CHECK(pTip(0, false) == BR_HIGH, "...and it drops when let go");
  thumb = BTN_A;
  run(g, 100);
  CHECK(pTip(1, true) == BR_HIGH && pTip(0, false) == BR_HIGH, "A raises the right flipper only");
  thumb = BTN_LEFT | BTN_A;
  run(g, 100);
  CHECK(pTip(0, true) == BR_HIGH && pTip(1, true) == BR_HIGH, "both together");
  thumb = 0;
}

/* The highest row (smallest) the ball reaches in ms. */
static int pPeak(const GameDef& g, uint32_t ms) {
  int top = pRow();
  for (uint32_t t = 0; t < ms; t += FRAME_MS) {
    run(g, FRAME_MS);
    if (pRow() < top) top = pRow();
  }
  return top;
}

KC_TEST(pinball_plunger_launches_harder_after_a_longer_hold) {
  const GameDef& g = gameNamed("PINBALL");
  int32_t speed[2];
  int holds[2] = {40, 600};
  for (int k = 0; k < 2; k++) {
    start(g);
    run(g, 100);
    CHECK(pRow() == 19 && (pinball::testBallX() >> 8) == 11, "the ball waits in the lane");
    thumb = BTN_DOWN;
    run(g, holds[k]);
    CHECK(pRow() == 19, "it isn't launched while the plunger is held (row %d)", pRow());
    if (k == 1) {
      CHECK(gfx::get(11, (int8_t)(21 - pinball::testView())) >= BR_LOW, "the charge shows under the lane");
    }
    thumb = 0;
    run(g, 40);
    speed[k] = -pinball::testVy();
  }
  CHECK(speed[0] > 0, "a short hold launches it (%d)", (int)speed[0]);
  CHECK(speed[1] > speed[0] + 50, "a long hold launches it harder (%d vs %d)", (int)speed[1], (int)speed[0]);
}

KC_TEST(pinball_a_flip_sends_the_ball_up_to_the_top) {
  const GameDef& g = gameNamed("PINBALL");
  for (int side = 0; side < 2; side++) {
    for (int i = 0; i < 3; i++) {
      start(g);
      int col = side == 0 ? 1 + i : 8 - i;
      pPlace(g, col + 0.5, 21.0);
      run(g, 40);  // it settles on the flipper
      int y0 = pRow();
      thumb = side == 0 ? BTN_LEFT : BTN_A;
      run(g, 60);
      int y1 = pRow();
      CHECK(y1 < y0 - 1 || pinball::testVy() < 0, "side %d spot %d: the ball goes up (%d -> %d)",
            side, i, y0, y1);
      int top = pPeak(g, 1500);
      if (i == 2) CHECK(top <= 11, "side %d: a flip from the tip reaches the upper half (%d)", side, top);
      CHECK(top < 17, "side %d spot %d: peak %d", side, i, top);
      thumb = 0;
    }
  }
}

KC_TEST(pinball_a_held_flipper_cradles_the_ball) {
  const GameDef& g = gameNamed("PINBALL");
  start(g);
  thumb = BTN_LEFT;
  run(g, 300);
  pPlace(g, 3.5, 17.0);  // lands on the raised flipper's tip
  run(g, 2000);
  int x = pinball::testBallX() >> 8, y = pRow();
  CHECK(x == 1 && y == 20, "it rolls to the pivot and rests there (%d, %d)", x, y);
  /* The ball BR_MAX, the flipper under it BR_HIGH: it still shows there. */
  CHECK(gfx::get((int8_t)x, (int8_t)(y - pinball::testView())) == BR_MAX, "the ball on the flipper is BR_MAX");
  CHECK(gfx::get((int8_t)x, (int8_t)(y + 1 - pinball::testView())) == BR_HIGH, "...the flipper under it BR_HIGH (%u)",
        gfx::get((int8_t)x, (int8_t)(y + 1 - pinball::testView())));
  run(g, 5000);
  CHECK((pinball::testBallX() >> 8) == 1 && pRow() == 20 && !pinball::testDrained(),
        "...and stays (no auto kick on a cradle)");
  thumb = 0;
  run(g, 100);
  thumb = BTN_LEFT;  // let go and flip again: it goes up
  int top = pPeak(g, 1000);
  CHECK(top < 18, "flip from the cradle (%d)", top);
}

KC_TEST(pinball_bumpers_score_and_kick) {
  const GameDef& g = gameNamed("PINBALL");
  start(g);
  run(g, 100);
  for (int b = 0; b < 3; b++) {
    double bx = b == 0 ? 3 : b == 1 ? 7 : 5, by = b == 2 ? 5 : 9;
    uint16_t before = engine::score;
    pPlace(g, bx + 0.2, by - 2.0, 0, 1.0);
    for (int f = 0; f < 30 && engine::score == before; f++) run(g, FRAME_MS);
    CHECK(engine::score == before + 10, "bumper %d scores 10 (%u -> %u)", b, before, engine::score);
    int32_t sp = pinball::testVx() * pinball::testVx() + pinball::testVy() * pinball::testVy();
    CHECK(sp > 150 * 150, "bumper %d kicks the ball away (speed^2 %d)", b, (int)sp);
  }
}

KC_TEST(pinball_targets_light_and_a_full_set_pays) {
  const GameDef& g = gameNamed("PINBALL");
  start(g);
  run(g, 100);
  static const double ty[3] = {11, 13, 15};
  uint16_t s0 = engine::score;
  pPlace(g, 1.5, ty[0] + 0.5, -2.0, 0);
  run(g, 100);
  CHECK(engine::score == s0 + 25, "a target scores 25 (%u)", engine::score - s0);
  CHECK(gfx::get(0, (int8_t)(11 - pinball::testView())) == BR_BRIGHT, "...and lights");
  uint8_t other = gfx::get(0, (int8_t)(13 - pinball::testView()));
  CHECK(other == BR_MID || other == BR_LOW, "the others stay unlit (a slow blink, MID and LOW: %u)", other);
  s0 = engine::score;
  pPlace(g, 1.5, ty[0] + 0.5, -2.0, 0);
  run(g, 100);
  CHECK(engine::score == s0, "a lit target scores nothing again");
  pPlace(g, 1.5, ty[1] + 0.5, -2.0, 0);
  run(g, 100);
  s0 = engine::score;
  pPlace(g, 1.5, ty[2] + 0.5, -2.0, 0);
  run(g, 100);
  CHECK(engine::score == s0 + 25 + 200, "the third lights the set: 25 + 200 (%u)", engine::score - s0);
  CHECK(gfx::get(0, (int8_t)(11 - pinball::testView())) != BR_BRIGHT, "the set resets");
  s0 = engine::score;
  for (int i = 0; i < 3; i++) {
    pPlace(g, 1.5, ty[i] + 0.5, -2.0, 0);
    run(g, 100);
  }
  CHECK(engine::score == s0 + 75 + 400, "the next set pays double (%u)", engine::score - s0);
}

KC_TEST(pinball_the_table_has_no_trap) {
  const GameDef& g = gameNamed("PINBALL");
  start(g);
  run(g, 100);
  int worst = 0, bad = 0;
  for (int y = 2; y <= 21; y += 3) {
    for (int x = 1; x <= 10; x++) {
      for (int dx = 0; dx < 2; dx++) {
        pPlace(g, x + (dx ? 0.9 : 0.1), y + 0.5);
        int f = 0;
        while (!pinball::testDrained() && f < 40 * 50) {
          run(g, FRAME_MS);
          f++;
        }
        if (f > worst) worst = f;
        if (!pinball::testDrained()) {
          bad++;
          printf("  stuck from (%d, %d) at (%d, %d)\n", x, y, (int)(pinball::testBallX() >> 8), pRow());
        }
        run(g, 1000);  // the next ball is served
      }
    }
  }
  CHECK(bad == 0, "%d starts never drained", bad);
  printf("  (slowest drain %.1f s)\n", worst * 0.02);
}

KC_TEST(pinball_nudges_then_tilt) {
  const GameDef& g = gameNamed("PINBALL");
  start(g);
  run(g, 100);
  pPlace(g, 8.5, 3.0);
  run(g, 40);
  int32_t vx0 = pinball::testVx();
  tap(g, BTN_B, 60, 40);
  CHECK(abs(pinball::testVx() - vx0) >= 30 * 1, "a nudge kicks the ball (vx %d -> %d)", (int)vx0,
        (int)pinball::testVx());
  CHECK(!pinball::testTilt(), "one nudge is no tilt");
  tap(g, BTN_B, 60, 40);
  tap(g, BTN_B, 60, 40);
  CHECK(!pinball::testTilt(), "three nudges are no tilt");
  pPlace(g, 8.5, 3.0);
  tap(g, BTN_B, 60, 40);
  CHECK(pinball::testTilt(), "the fourth within 4 s is a TILT");
  pPlace(g, 7.5, 18.0);
  run(g, 400);
  thumb = BTN_LEFT | BTN_A;
  run(g, 100);
  CHECK(pTip(0, true) == 0 && pTip(1, true) == 0, "the flippers are dead: they don't rise");
  CHECK(pTip(0, false) != 0 && pTip(1, false) != 0, "...and stay down");
  thumb = 0;
  /* slow nudges never tilt */
  start(g);
  run(g, 100);
  for (int i = 0; i < 6; i++) {
    pPlace(g, 8.5, 3.0);
    tap(g, BTN_B, 60, 1500);
  }
  CHECK(!pinball::testTilt(), "slow nudges don't tilt");
  /* the tilt ends with the ball */
  start(g);
  run(g, 100);
  pPlace(g, 8.5, 3.0);
  for (int i = 0; i < 4; i++) tap(g, BTN_B, 60, 40);
  CHECK(pinball::testTilt(), "tilted again");
  for (int i = 0; i < 200 && !pinball::testDrained(); i++) run(g, 100);
  run(g, 1500);
  CHECK(!pinball::testTilt() && pinball::testBalls() == 2, "the next ball is clean (%d balls)",
        pinball::testBalls());
}

KC_TEST(pinball_three_lost_balls_end_the_game) {
  const GameDef& g = gameNamed("PINBALL");
  start(g);
  uint8_t r = GAME_ON;
  int minBalls = 3;
  for (int i = 0; i < 100 && r == GAME_ON; i++) {
    r = tap(g, BTN_DOWN, 300 + (i % 3) * 200, 5000);
    if (pinball::testBalls() < minBalls) minBalls = pinball::testBalls();
  }
  CHECK(r == GAME_LOSE, "three drained balls end the round (result %u)", r);
}

KC_TEST(pinball_the_view_follows_the_ball) {
  const GameDef& g = gameNamed("PINBALL");
  start(g);
  run(g, 100);
  CHECK(pinball::testView() == 12, "starts at the bottom");
  pPlace(g, 5.5, 3.0);
  run(g, 300);
  CHECK(pinball::testView() <= 6, "the ball is high: the view climbs (%d)", pinball::testView());
  int lost = 0;
  for (int f = 0; f < 150; f++) {  // down with the ball
    run(g, FRAME_MS);
    int row = pRow() - pinball::testView();
    if (!pinball::testDrained() && (row < 0 || row > 11)) lost++;
  }
  CHECK(lost == 0, "the ball stayed in view (%d frames out)", lost);
  CHECK(pinball::testView() == 12, "low near the flippers the view rests at the bottom (%d)",
        pinball::testView());
  /* it leads a rising ball */
  pPlace(g, 2.5, 20.0, 0, -4.0);
  run(g, 400);
  CHECK(pinball::testView() < 12, "a ball shot up pulls the view up (%d)", pinball::testView());
}

/* Any plunge, however short the hold, and the automatic launch after 6 s, take the ball out of the
   lane (until 2026-11-22 only a full 0.5 s charge did: the arc at the lane's top kept a quarter of
   the rise and met itself again, and the rest fell back down the lane, the automatic launch too). */
KC_TEST(pinball_every_plunge_leaves_the_lane) {
  const GameDef& g = gameNamed("PINBALL");
  for (uint32_t ms : {0u, 40u, 100u, 200u, 350u, 500u, 700u}) {
    start(g);
    run(g, 200);
    if (ms) tap(g, BTN_DOWN, ms, 20);
    bool out = false;
    for (int t = 0; t < 9000 && !out; t += FRAME_MS) {
      run(g, FRAME_MS);
      out = (pinball::testBallX() >> 8) < 11;
    }
    CHECK(out, "a %u ms plunge (0: none, the automatic launch): the ball left the lane", (unsigned)ms);
  }
}
