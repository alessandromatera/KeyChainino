/*
 * test_game_bricks.cpp — BRICKS: paddle, launch and aim, the B catch,
 * hitting bricks, losing the three balls, clearing the four walls.
 */
#include "tests.h"

static Box bPaddle() { return box(BR_MAX, BR_MAX, 11, 11); }
static Box bBall() { return box(BR_MAX, BR_MAX, 0, 10); }  // in play it is never on the paddle's row

static int bBricks() {  // whole (never hit) bricks in the wall rows: BR_HIGH
  int n = 0;
  for (int y = 0; y <= 4; y++)
    for (int x = 0; x < MATRIX_W; x++) n += gfx::get((int8_t)x, (int8_t)y) == BR_HIGH;
  return n;
}

/* Follow the ball with the paddle; pulse A to launch. extra = buttons
   held on top (B to catch). */
static uint8_t bTrack(const GameDef& g, uint32_t ms, uint8_t extra) {
  static int px = -1, py = -1, vx = 0, vy = 0;
  for (uint32_t t = 0; t < ms; t += FRAME_MS) {
    Box b = bBall(), p = bPaddle();
    uint8_t keys = extra;
    if (b.n == 1 && p.n) {
      if (b.x0 != px || b.y0 != py) {  // the ball stepped: its heading
        if (py >= 0 && abs(b.x0 - px) <= 1 && abs(b.y0 - py) <= 1) { vx = b.x0 - px; vy = b.y0 - py; }
        px = b.x0;
        py = b.y0;
      }
      if (vx == 0 && b.x0 == 0) vx = 1;  // a wall turns it before it moves
      if (vx == 0 && b.x0 == 11) vx = -1;
      int tx = b.x0;  // where it will meet the paddle row
      if (vy > 0) {
        int dx = vx;
        for (int y = b.y0; y < 11; y++) {
          tx += dx;
          if (tx < 0) { tx = 0; dx = 1; }
          if (tx > 11) { tx = 11; dx = -1; }
        }
      }
      if (2 * tx <= p.x0 + p.x1 - 2) keys |= BTN_LEFT;
      else if (2 * tx >= p.x0 + p.x1 + 2) keys |= BTN_RIGHT;
    }
    if ((t / FRAME_MS) % 12 == 0 && !(extra & BTN_B)) keys |= BTN_A;
    thumb = keys;
    uint8_t r = run(g, FRAME_MS);
    if (r != GAME_ON) { thumb = 0; px = py = -1; return r; }
  }
  thumb = 0;
  return GAME_ON;
}

KC_TEST(bricks_paddle_moves_and_stays_on_screen) {
  const GameDef& g = gameNamed("BRICKS");
  start(g);
  run(g, 100);
  Box p0 = bPaddle();
  CHECK(p0.n == 3 && p0.y0 == 11, "paddle: %d px", p0.n);
  tap(g, BTN_RIGHT, 300);
  Box p1 = bPaddle();
  CHECK(p1.x0 > p0.x0, "Right moves it right (%d -> %d)", p0.x0, p1.x0);
  tap(g, BTN_LEFT, 500);
  Box p2 = bPaddle();
  CHECK(p2.x0 < p1.x0, "Left moves it left (%d -> %d)", p1.x0, p2.x0);
  tap(g, BTN_LEFT, 2000);
  CHECK(bPaddle().x0 == 0, "stops at the left wall");
  tap(g, BTN_RIGHT, 3000);
  CHECK(bPaddle().x1 == 11, "stops at the right wall");
}

/* A tap is one pixel, however long a finger's tap lasts (engine::slide); held, it runs. */
KC_TEST(bricks_a_tap_moves_the_paddle_one_pixel) {
  const GameDef& g = gameNamed("BRICKS");
  for (uint32_t ms : {20u, 60u, 100u}) {
    start(g);
    run(g, 100);
    int x0 = bPaddle().x0;
    tap(g, BTN_RIGHT, ms, 200);
    CHECK(bPaddle().x0 == x0 + 1, "a %u ms tap: %d -> %d", (unsigned)ms, x0, bPaddle().x0);
    tap(g, BTN_LEFT, ms, 200);
    CHECK(bPaddle().x0 == x0, "and back: %d", bPaddle().x0);
  }
  start(g);
  run(g, 100);
  int x0 = bPaddle().x0;
  tap(g, BTN_LEFT, 280, 100);  // a step, 120 ms, then one each 40 ms: 1 + 1 + 3 = 5 by 280 ms
  CHECK(x0 - bPaddle().x0 >= 4, "held, it runs (%d -> %d)", x0, bPaddle().x0);
  /* rolling from Left onto Right: the newer press goes on once Left is up */
  start(g);
  run(g, 100);
  x0 = bPaddle().x0;
  thumb = BTN_LEFT;
  run(g, 60);
  thumb = BTN_LEFT | BTN_RIGHT;
  run(g, 40);
  thumb = BTN_RIGHT;
  run(g, 300);
  thumb = 0;
  run(g, 60);
  CHECK(bPaddle().x0 >= x0 + 4, "rolled onto Right, it runs right (%d -> %d)", x0, bPaddle().x0);
}

/* A ball over the paddle's end pixel, heading past it, takes the corner: the paddle is put
   each time so that the ball comes down over its end, heading out. */
KC_TEST(bricks_the_paddle_corner_catches) {
  const GameDef& g = gameNamed("BRICKS");
  start(g);
  run(g, 100);
  thumb = BTN_A;
  run(g, 40);
  thumb = 0;
  int px = -1, py = -1, vx = 0, vy = 0, corners = 0;
  bool wasOver = false;
  for (int t = 0; t < 60000 && corners < 10; t += FRAME_MS) {
    Box b = bBall(), p = bPaddle();
    uint8_t keys = 0;
    if (b.n == 1) {
      if (b.x0 != px || b.y0 != py) {
        if (py >= 0) { vx = b.x0 - px; vy = b.y0 - py; }
        px = b.x0;
        py = b.y0;
      }
      if (vx == 0 && b.x0 == 0) vx = 1;
      if (vx == 0 && b.x0 == 11) vx = -1;
      int tx = b.x0, dx = vx;  // where it will be on row 10, and its heading then
      if (vy > 0)
        for (int y = b.y0; y < 10; y++) {
          tx += dx;
          if (tx < 0) { tx = 0; dx = 1; }
          if (tx > 11) { tx = 11; dx = -1; }
        }
      if (tx + dx >= 0 && tx + dx <= 11) {  // a corner it can take (not one a wall turns)
        int want = dx < 0 ? tx : tx - p.w() + 1;  // its end under the ball, the rest away from the way it heads
        if (want < 0 || want > 11 - (p.w() - 1)) want = p.x0;
        if (p.x0 < want) keys = BTN_RIGHT;
        else if (p.x0 > want) keys = BTN_LEFT;
      }
      bool over = vy > 0 && b.y0 == 10 && (b.x0 == p.x0 || b.x0 == p.x1) && !(b.x0 + vx >= p.x0 && b.x0 + vx <= p.x1);
      if (wasOver && !over && b.y0 < 10) corners++;  // it went back up
      wasOver = over || (wasOver && b.y0 == 10);
    }
    thumb = keys;
    if (run(g, FRAME_MS) != GAME_ON) break;
    if (bBall().n == 0 || (t % 2000 == 0)) {  // a new serve: launch it
      thumb = BTN_A;
      run(g, 40);
    }
  }
  thumb = 0;
  CHECK(corners >= 10, "the corner turned the ball back up %d times", corners);
}

KC_TEST(bricks_ball_waits_for_a_then_aims) {
  const GameDef& g = gameNamed("BRICKS");
  start(g);
  run(g, 100);
  Box b = bBall(), p = bPaddle();
  CHECK(b.n == 1 && b.y0 == 10, "ball sits above the paddle");
  CHECK(b.x0 >= p.x0 && b.x0 <= p.x1, "...on it");
  run(g, 1500);
  CHECK(bBall().y0 == 10, "it waits");
  tap(g, BTN_B, 60);
  CHECK(bBall().y0 == 10, "B alone doesn't launch");
  tap(g, BTN_A, 60, 20);
  Box l = bBall();
  run(g, 400);
  Box f = bBall();
  CHECK(f.n == 1 && f.y0 < 10, "A launches (y %d -> %d)", l.y0, f.y0);

  for (int dir = -1; dir <= 1; dir += 2) {
    start(g);
    run(g, 100);
    thumb = BTN_A | (dir < 0 ? BTN_LEFT : BTN_RIGHT);
    run(g, 60);
    thumb = 0;
    Box s = bBall();
    run(g, 330);
    Box e = bBall();
    CHECK((e.x0 - s.x0) * dir > 0 && e.y0 < s.y0, "launch with %s goes that way (x %d -> %d)",
          dir < 0 ? "Left" : "Right", s.x0, e.x0);
  }
}

KC_TEST(bricks_b_catches_and_releases) {
  const GameDef& g = gameNamed("BRICKS");
  start(g, 3);
  run(g, 100);
  tap(g, BTN_A, 60, 20);
  bool caught = false;
  Box b = {0, 0, 0, 0, 0};
  int still = 0, lastX = -1;
  for (int i = 0; i < 3000 && !caught; i++) {  // B held, paddle under the ball
    CHECK(bTrack(g, FRAME_MS, BTN_B) == GAME_ON, "round ended while catching");
    b = bBall();
    still = (b.n == 1 && b.y0 == 10 && b.x0 == lastX) ? still + 1 : 0;
    lastX = b.n ? b.x0 : -1;
    caught = still >= 30;
  }
  CHECK(caught, "B held: the ball stays on the paddle");
  if (!caught) return;
  Box p = bPaddle();
  CHECK(b.x0 >= p.x0 && b.x0 <= p.x1, "...on the paddle");
  int dir = b.x0 <= 8 ? 1 : -1;
  thumb = dir > 0 ? BTN_RIGHT : BTN_LEFT;
  run(g, 20);
  Box s = bBall();
  CHECK(s.y0 == 10, "still held after the D-pad moves");
  thumb = (dir > 0 ? BTN_RIGHT : BTN_LEFT);  // B is up: throw it that way
  run(g, 20);
  run(g, 340);
  Box e = bBall();
  CHECK(e.n == 1 && e.y0 < 10, "letting go of B throws it (y %d)", e.y0);
  CHECK((e.x0 - b.x0) * dir > 0, "...the way the D-pad leans (x %d -> %d)", b.x0, e.x0);
}

KC_TEST(bricks_hits_count) {
  const GameDef& g = gameNamed("BRICKS");
  start(g);
  run(g, 100);
  CHECK(bBricks() == 60, "first wall: 60 one-hit bricks, from the top row down (%d)", bBricks());
  for (int i = 0; i < 40 && engine::score < 3; i++) bTrack(g, 500, 0);
  CHECK(engine::score >= 3, "bricks hit: score %u", engine::score);
  CHECK(bBricks() == 60 - (int)engine::score, "each hit removes a brick and scores 1 (%d left, score %u)",
        bBricks(), engine::score);
}

/* Each wall starts quicker than the one before. Until firmware 1.1 walls 2, 3 and 4 all started at 100 ms a pixel: the
   ball stepped on a whole number of 20 ms frames, and what was over was lost. The ball is timed on its first way up. */
KC_TEST(bricks_each_wall_starts_quicker) {
  const GameDef& g = gameNamed("BRICKS");
  start(g, 2);
  float ms[4] = {0, 0, 0, 0};
  uint8_t r = GAME_ON;
  for (int wall = 0; wall < 4 && r == GAME_ON; wall++) {
    for (int i = 0; i < 20000 && r == GAME_ON && !(box(BR_LOW, BR_LOW, 7, 7).n > 0 && box(BR_LOW, BR_LOW, 5, 6).n == 0); i++)
      r = bTrack(g, FRAME_MS, 0);  // to the serve
    if (r != GAME_ON) break;
    uint16_t before = engine::score;
    run(g, 19);  // the tracker's A up
    thumb = BTN_A;
    run(g, 19);
    thumb = 0;
    int f = 0, y0 = bBall().y0;
    while (bBall().n == 1 && bBall().y0 > 5 && f < 100) { run(g, 19); f++; }
    CHECK(y0 == 10 && engine::score == before, "wall %d: timed from the paddle, no brick on the way (y %d)", wall + 1, y0);
    ms[wall] = f * 20.0f / 5;
    for (int i = 0; i < 60000 && r == GAME_ON && box(BR_LOW, BR_LOW, 5, 5).n < 12; i++) r = bTrack(g, FRAME_MS, 0);  // the sweep
  }
  CHECK(ms[0] > ms[1] && ms[1] > ms[2] && ms[2] > ms[3] && ms[3] > 0, "ms a pixel: %.0f, %.0f, %.0f, %.0f", (double)ms[0],
        (double)ms[1], (double)ms[2], (double)ms[3]);
}

/* Every brick starts at BR_HIGH; each hit a tough one takes puts it a light down (BR_MID, then BR_LOW):
   walls 2 to 4 have two- and three-hit bricks. Rows 5 and 6 hold nothing lit at BR_LOW but the clear's
   sweep, which crosses the wall rows too. */
KC_TEST(bricks_tough_bricks_crack) {
  const GameDef& g = gameNamed("BRICKS");
  start(g, 2);
  uint8_t r = GAME_ON;
  int mid = 0, low = 0, odd = 0;
  for (int i = 0; i < 20000 && r == GAME_ON && !(mid && low); i++) {
    r = bTrack(g, 100, 0);
    bool sweep = box(BR_LOW, BR_LOW, 5, 6).n > 0;
    for (int y = 0; y <= 4; y++)
      for (int x = 0; x < MATRIX_W; x++) {
        uint8_t v = gfx::get((int8_t)x, (int8_t)y);
        if (v == BR_MID) mid++;
        else if (v == BR_LOW && !sweep) low++;
        else if (v && v != BR_HIGH && v != BR_LOW && v != BR_MAX) odd++;  // BR_MAX: the ball
      }
  }
  CHECK(mid, "a two-hit brick hit once shows BR_MID");
  CHECK(low, "a three-hit brick hit twice shows BR_LOW");
  CHECK(odd == 0, "nothing else in the wall rows (%d)", odd);
}

KC_TEST(bricks_lose_all_balls) {
  const GameDef& g = gameNamed("BRICKS");
  start(g);
  tap(g, BTN_LEFT, 1500);
  uint8_t r = GAME_ON;
  for (int i = 0; i < 80 && r == GAME_ON; i++) r = tap(g, BTN_A, 60, 3000);
  CHECK(r == GAME_LOSE, "three lost balls end the round (result %u)", r);
}

KC_TEST(bricks_clear_the_walls_wins) {
  const GameDef& g = gameNamed("BRICKS");
  start(g, 2);
  uint8_t r = GAME_ON;
  for (int i = 0; i < 4000 && r == GAME_ON; i++) r = bTrack(g, 500, 0);
  CHECK(r == GAME_WIN, "tracking the ball clears the four walls (result %u, score %u)", r,
        engine::score);
  CHECK(engine::score >= 4 * 48 + 40, "score counts hits and clears (%u)", engine::score);
}

/* Whatever is lit in the wall's rows is a brick: the balls left are shown below it, and only between balls. */
KC_TEST(bricks_nothing_but_bricks_in_the_wall_rows) {
  const GameDef& g = gameNamed("BRICKS");
  start(g);
  run(g, 100);
  CHECK(box(BR_LOW, BR_LOW, 7, 7).n == 3, "three balls shown while the first waits (%d)", box(BR_LOW, BR_LOW, 7, 7).n);
  CHECK(box(BR_LOW, BR_LOW, 0, 4).n == 0, "no status pips among the bricks");
  tap(g, BTN_LEFT, 1500);
  tap(g, BTN_A, 60, 100);
  CHECK(box(BR_LOW, BR_LOW).n == 0, "the pips go when the ball flies");
  int before = bBricks(), lost = 0;
  for (int i = 0; i < 400 && !lost; i++) {  // nobody under it: it comes back and falls
    int was = bBricks();
    run(g, 20);
    if (box(BR_LOW, BR_LOW, 7, 7).n == 2) lost = 1;
    else before = was;
  }
  CHECK(lost, "a lost ball shows two left");
  CHECK(bBricks() >= before - 1, "losing a ball takes no brick away (%d -> %d)", before, bBricks());
}

/* Nobody at the paddle: A pressed now and then, nothing else. The balls must be lost, soon and for
   little: until 2026-11-22 a brick met on its corner sent the ball straight back along its path, to
   the very pixel of the paddle it had left from, and an idle round scored 40-50 until the board's
   idle time ended it. */
KC_TEST(bricks_an_idle_paddle_loses) {
  const GameDef& g = gameNamed("BRICKS");
  for (uint32_t seed = 1; seed <= 4; seed++) {
    start(g, seed);
    uint8_t r = GAME_ON;
    for (int t = 0; t < 90000 && r == GAME_ON; t += 4000) {
      thumb = BTN_A;
      r = run(g, 60);
      thumb = 0;
      if (r == GAME_ON) r = run(g, 3940);
    }
    CHECK(r == GAME_LOSE, "seed %u: an idle paddle lost its three balls within 90 s (result %u)", (unsigned)seed, r);
    CHECK(engine::score < 25, "seed %u: ...for %u points", (unsigned)seed, engine::score);
  }
}
