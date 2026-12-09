/*
 * test_game_snake.cpp — SNAKE: steering to a heading, no reversal into the
 * neck, queued quick turns, A sprint, eating and scoring, losing on the
 * own body, the body's gradient.
 */
#include "tests.h"

static Box sHead() { return box(BR_MAX, BR_MAX); }

/* A bot that steers to the food (the level-6 pixel, remembered while it
   blinks). keepA: hold A (sprint). Stops steering after `eat` points and
   turns in tight circles instead, which kills a long snake. */
struct SnakeBot {
  int heading = 1, fx = -1, fy = -1;
  uint32_t scoreSeen = 0;
};

static uint8_t sBot(const GameDef& g, SnakeBot& b, uint32_t ms, bool keepA, int eat) {
  static const uint8_t KEY[4] = {BTN_UP, BTN_RIGHT, BTN_DOWN, BTN_LEFT};
  for (uint32_t t = 0; t < ms; t += FRAME_MS) {
    Box h = sHead(), f = box(BR_BRIGHT, BR_BRIGHT);
    if (engine::score != b.scoreSeen) { b.scoreSeen = engine::score; b.fx = b.fy = -1; }
    if (f.n == 1) { b.fx = f.x0; b.fy = f.y0; }
    int want = b.heading;
    if ((int)engine::score >= eat) {
      want = (b.heading + 1) & 3;  // circle
    } else if (h.n == 1 && b.fx >= 0) {
      int dx = (b.fx - h.x0 + 18) % 12 - 6, dy = (b.fy - h.y0 + 18) % 12 - 6;
      if (b.heading & 1) {  // going sideways
        if (dx == 0 || (dx > 0) != (b.heading == 1)) want = dy > 0 || dy == 0 ? 2 : 0;
      } else {              // going up or down
        if (dy == 0 || (dy > 0) != (b.heading == 2)) want = dx > 0 || dx == 0 ? 1 : 3;
      }
    }
    uint8_t keys = keepA ? BTN_A : 0;
    if (want != b.heading && want != ((b.heading + 2) & 3)) {
      keys |= KEY[want];
      b.heading = want;
    }
    thumb = keys;
    uint8_t r = run(g, FRAME_MS);
    if (r != GAME_ON) { thumb = 0; return r; }
  }
  thumb = 0;
  return GAME_ON;
}

KC_TEST(snake_starts_with_head_and_gradient_body) {
  const GameDef& g = gameNamed("SNAKE");
  start(g);
  run(g, 100);
  Box h = sHead();
  CHECK(h.n == 1 && h.x0 == 6 && h.y0 == 6, "one bright head at (6,6): %d px", h.n);
  CHECK(gfx::get(5, 6) > gfx::get(4, 6) && gfx::get(5, 6) < BR_MAX && gfx::get(4, 6) >= BR_LOW,
        "body fades from the head to the tail (%d, %d)", gfx::get(5, 6), gfx::get(4, 6));
}

KC_TEST(snake_steers_to_a_heading) {
  const GameDef& g = gameNamed("SNAKE");
  start(g);
  run(g, 100);
  Box a = sHead();
  run(g, 300);
  Box b = sHead();
  CHECK(b.x0 > a.x0 && b.y0 == a.y0, "it starts going right (%d -> %d)", a.x0, b.x0);
  tap(g, BTN_DOWN, 40, 0);
  Box c = sHead();
  run(g, 560);
  Box d = sHead();
  CHECK(d.y0 > c.y0 && d.x0 <= c.x0 + 1, "Down turns it down (y %d -> %d)", c.y0, d.y0);
  tap(g, BTN_LEFT, 40, 0);
  Box e = sHead();
  run(g, 560);
  Box f = sHead();
  CHECK(f.x0 < e.x0 && f.y0 == e.y0, "Left turns it left (x %d -> %d)", e.x0, f.x0);
  tap(g, BTN_UP, 40, 0);
  Box u = sHead();
  run(g, 560);
  CHECK(sHead().y0 < u.y0, "Up turns it up");
}

KC_TEST(snake_ignores_a_reversal_into_the_neck) {
  const GameDef& g = gameNamed("SNAKE");
  start(g);
  run(g, 100);
  uint8_t r = tap(g, BTN_LEFT, 40, 0);
  Box a = sHead();
  r |= run(g, 800);
  Box b = sHead();
  CHECK(r == GAME_ON, "still alive");
  CHECK(b.x0 > a.x0 && b.y0 == a.y0, "Left while going right does nothing (%d -> %d)", a.x0, b.x0);
}

KC_TEST(snake_queues_a_quick_u_turn) {
  const GameDef& g = gameNamed("SNAKE");
  start(g);
  run(g, 100);
  Box a = sHead();
  tap(g, BTN_UP, 20, 0);    // two presses inside one step
  tap(g, BTN_LEFT, 20, 0);
  uint8_t r = run(g, 640);
  Box b = sHead();
  CHECK(r == GAME_ON, "the U-turn doesn't kill it");
  CHECK(b.y0 == a.y0 - 1 && b.x0 < a.x0, "Up then Left both counted: (%d,%d) -> (%d,%d)", a.x0,
        a.y0, b.x0, b.y0);
}

KC_TEST(snake_a_sprints_at_double_speed) {
  const GameDef& g = gameNamed("SNAKE");
  start(g);
  run(g, 100);
  Box a = sHead();
  run(g, 520);
  int normal = abs(sHead().x0 - a.x0);
  start(g);
  run(g, 100);
  a = sHead();
  thumb = BTN_A;
  run(g, 520);
  thumb = 0;
  int fast = abs(sHead().x0 - a.x0);
  CHECK(normal == 2 && fast == 4, "steps in 520 ms: %d walking, %d sprinting", normal, fast);
}

KC_TEST(snake_eating_grows_and_scores) {
  const GameDef& g = gameNamed("SNAKE");
  start(g, 5);
  SnakeBot b;
  int px0 = 0;
  for (int y = 0; y < 12; y++) for (int x = 0; x < 12; x++) px0 += gfx::get(x, y) >= BR_LOW && gfx::get(x, y) <= BR_HIGH;
  uint8_t r = GAME_ON;
  for (int i = 0; i < 400 && r == GAME_ON && engine::score < 1; i++) r = sBot(g, b, 100, false, 99);
  CHECK(engine::score == 1, "walking, a food is worth 1 (score %u)", engine::score);
  run(g, 40);
  int body = 0;
  for (int y = 0; y < 12; y++) for (int x = 0; x < 12; x++) body += gfx::get(x, y) >= BR_LOW && gfx::get(x, y) <= BR_HIGH;
  CHECK(body == px0 + 1, "the snake is one longer (%d -> %d)", px0, body);

  start(g, 5);
  SnakeBot s;
  r = GAME_ON;
  for (int i = 0; i < 400 && r == GAME_ON && engine::score < 2; i++) r = sBot(g, s, 100, true, 99);
  CHECK(engine::score == 2, "sprinting, a food is worth 2 (score %u)", engine::score);
}

KC_TEST(snake_biting_itself_loses) {
  const GameDef& g = gameNamed("SNAKE");
  start(g, 5);
  SnakeBot b;
  uint8_t r = GAME_ON;
  for (int i = 0; i < 800 && r == GAME_ON; i++) r = sBot(g, b, 100, true, 4);
  CHECK(r == GAME_LOSE, "a long snake turning in circles bites itself (result %u, score %u)", r,
        engine::score);
  CHECK(engine::score >= 4, "the score counted (%u)", engine::score);
}
