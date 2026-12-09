/*
 * test_game_invaders.cpp — INVADERS: the cannon moves and stays on screen,
 * A fires (held, at a limited rate) and nothing else does, B is a smart
 * bomb that clears the lowest row once a wave, the aliens shoot back
 * (their shots have a tail), a hit costs a life, the round can be lost,
 * and a bot that aims clears a wave.
 */
#include "tests.h"

static Box iNub() { return box(BR_MAX, BR_MAX, 10, 10); }
static Box iBase() { return box(BR_MAX, BR_MAX, 11, 11); }

static int iAliensOnRow(int y) {  // every alien is BR_HIGH, and nothing else is
  int n = 0;
  for (int x = 0; x < MATRIX_W; x++) n += gfx::get((int8_t)x, (int8_t)y) == BR_HIGH;
  return n;
}
static int iAllAliens() {
  int n = 0;
  for (int y = 0; y <= 9; y++) n += iAliensOnRow(y);
  return n;
}
static int iLowestAlienRow() {
  for (int y = 9; y >= 0; y--)
    if (iAliensOnRow(y)) return y;
  return -1;
}
static bool iNextToAlien(int x, int y) {  // an alien's feeler is BR_LOW too, beside its alien
  return gfx::get((int8_t)(x - 1), (int8_t)y) == BR_HIGH || gfx::get((int8_t)(x + 1), (int8_t)y) == BR_HIGH ||
         gfx::get((int8_t)x, (int8_t)(y - 1)) == BR_HIGH || gfx::get((int8_t)x, (int8_t)(y + 1)) == BR_HIGH;
}
static bool iEvil(int x, int y) {  // an alien's shot: BR_BRIGHT with a BR_LOW tail above it
  return gfx::get((int8_t)x, (int8_t)y) == BR_BRIGHT && gfx::get((int8_t)x, (int8_t)(y - 1)) == BR_LOW &&
         !iNextToAlien(x, y - 1);
}
static int iShots() {  // your shots: BR_BRIGHT above the cannon, with no tail
  int n = 0;
  for (int y = 0; y <= 9; y++)
    for (int x = 0; x < MATRIX_W; x++) n += gfx::get((int8_t)x, (int8_t)y) == BR_BRIGHT && !iEvil(x, y);
  return n;
}
static int iLives() {  // shown on the cannon's row while a wave starts and after a hit
  int n = 0;
  for (int x = 0; x < 3; x++) n += gfx::get((int8_t)x, 11) == BR_LOW;
  return n;
}

KC_TEST(invaders_cannon_moves_and_stays_on_screen) {
  const GameDef& g = gameNamed("INVADERS");
  start(g);
  run(g, 100);
  Box n0 = iNub(), b0 = iBase();
  CHECK(n0.n == 1 && b0.n == 3, "cannon: nub %d, base %d", n0.n, b0.n);
  CHECK(b0.x0 == n0.x0 - 1 && b0.x1 == n0.x0 + 1, "the base is centred under the nub");
  tap(g, BTN_RIGHT, 60);
  CHECK(iNub().x0 == n0.x0 + 1, "a tap on Right steps right (%d -> %d)", n0.x0, iNub().x0);
  tap(g, BTN_LEFT, 60);
  CHECK(iNub().x0 == n0.x0, "a tap on Left steps back");
  tap(g, BTN_LEFT, 700);
  CHECK(iBase().x0 == 0, "stops at the left wall (base x %d)", iBase().x0);
  tap(g, BTN_RIGHT, 1000);
  CHECK(iBase().x1 == 11, "stops at the right wall (base x %d)", iBase().x1);
}

KC_TEST(invaders_a_fires_and_nothing_else_does) {
  const GameDef& g = gameNamed("INVADERS");
  start(g);
  run(g, 100);
  tap(g, BTN_B, 60, 60);
  tap(g, BTN_UP, 60, 60);
  tap(g, BTN_DOWN, 60, 60);
  CHECK(iShots() == 0, "B, Up and Down don't fire");
  thumb = BTN_A;
  run(g, 60);
  thumb = 0;
  CHECK(iShots() == 1, "A fires one shot (%d)", iShots());
  Box s0 = box(BR_BRIGHT, BR_BRIGHT), cn = iNub();
  CHECK(s0.x0 == cn.x0 && s0.y0 < 10, "...from the cannon's column");
  run(g, 120);
  Box s1 = box(BR_BRIGHT, BR_BRIGHT);
  CHECK(s1.n == 1 && s1.y0 < s0.y0, "...and it climbs (y %d -> %d)", s0.y0, s1.y0);
}

KC_TEST(invaders_held_a_autofires_at_a_limited_rate) {
  const GameDef& g = gameNamed("INVADERS");
  start(g);
  run(g, 100);
  int born = 0, prev = 0, most = 0;
  thumb = BTN_A;
  for (int i = 0; i < 100; i++) {  // 2 s
    run(g, FRAME_MS);
    int n = iShots();
    if (n > prev) born += n - prev;
    prev = n;
    if (n > most) most = n;
  }
  thumb = 0;
  CHECK(born >= 4, "held A keeps firing (%d shots in 2 s)", born);
  CHECK(born <= 8, "...at a limited rate (%d shots in 2 s)", born);
  CHECK(most <= 2, "no more than 2 shots in the air (%d)", most);
}

KC_TEST(invaders_aliens_are_three_bright_rows) {
  const GameDef& g = gameNamed("INVADERS");
  start(g);
  run(g, 100);
  int rows = 0, odd = 0;
  for (int y = 0; y <= 9; y++) {
    int n = iAliensOnRow(y);
    if (n == 4) rows++;
    else if (n) odd++;
  }
  CHECK(rows == 3 && odd == 0 && iAllAliens() == 12, "4 aliens in each of three rows, all BR_HIGH (%d rows, %d)",
        rows, iAllAliens());
  CHECK(iLives() == 3, "three lives shown as the wave starts (%d)", iLives());
  CHECK(box(BR_LOW, BR_MAX, 0, 0).n == 0, "nothing on the top row: what is lit up there is an alien");
  run(g, 2500);
  CHECK(iLives() == 0, "the lives pips go once the wave is under way");
}

KC_TEST(invaders_bomb_clears_the_lowest_row_once_a_wave) {
  const GameDef& g = gameNamed("INVADERS");
  start(g);
  run(g, 100);
  CHECK(gfx::get(11, 11) == BR_LOW, "the bomb is ready (a pip in the bottom right corner)");
  uint16_t s0 = engine::score;
  int low = iLowestAlienRow();
  tap(g, BTN_B, 60, 60);
  CHECK(iAliensOnRow(low) == 0 && iLowestAlienRow() < low, "B clears the lowest row (%d left on it)", iAliensOnRow(low));
  CHECK(iAllAliens() == 8, "...and only that row (%d left)", iAllAliens());
  CHECK(engine::score == s0 + 4, "...scoring each alien (%u -> %u)", s0, engine::score);
  CHECK(gfx::get(11, 11) == 0, "the pip is gone");
  tap(g, BTN_B, 60, 60);
  CHECK(iAllAliens() == 8, "a second bomb in the same wave does nothing");
}

KC_TEST(invaders_aliens_shoot_with_a_tail_and_a_hit_costs_a_life) {
  const GameDef& g = gameNamed("INVADERS");
  start(g, 3);
  bool dim = false;
  int lives = 3;
  run(g, 2500);  // past the wave's start, where the pips show three
  for (int i = 0; i < 1500 && lives == 3; i++) {
    run(g, FRAME_MS);
    for (int y = 1; y <= 10; y++)
      for (int x = 0; x < MATRIX_W; x++) dim = dim || iEvil(x, y);
    if (iLives()) lives = iLives();  // they come back when the cannon is hit
  }
  CHECK(dim, "the aliens' shots show (BR_LOW tails above the cannon's row)");
  CHECK(lives == 2, "standing still, a shot hits: a life is lost (%d)", lives);
}

KC_TEST(invaders_the_round_can_be_lost) {
  const GameDef& g = gameNamed("INVADERS");
  start(g);
  uint8_t r = GAME_ON;
  for (int i = 0; i < 4000 && r == GAME_ON; i++) r = run(g, 100);
  CHECK(r == GAME_LOSE, "doing nothing loses (result %u)", r);
}

/* Aim at the lowest alien, dodge shots coming down. */
static uint8_t iBot(const GameDef& g, uint32_t ms, int* cleared) {
  for (uint32_t t = 0; t < ms; t += FRAME_MS) {
    Box cn = iNub();
    uint8_t keys = BTN_A;
    if (cn.n == 1) {
      int sx = cn.x0, tx = -1, ty = -1;
      for (int x = 0; x < MATRIX_W; x++)
        for (int y = 9; y >= 1; y--) {
          uint8_t v = gfx::get((int8_t)x, (int8_t)y);
          if (v == BR_HIGH) {  // an alien
            if (y > ty || (y == ty && abs(x - sx) < abs(tx - sx))) { ty = y; tx = x; }
            break;
          }
        }
      bool danger = false;
      for (int y = 7; y <= 10; y++)  // the shot; its tail in rows 6-9
        for (int x = sx - 1; x <= sx + 1; x++)  // a shot under a feeler counts too: the bot plays safe
          danger = danger || (gfx::get((int8_t)x, (int8_t)y) == BR_BRIGHT && gfx::get((int8_t)x, (int8_t)(y - 1)) == BR_LOW);
      if (danger) keys = BTN_A | (sx > 5 ? BTN_LEFT : BTN_RIGHT);
      else if (tx >= 0 && tx < sx) keys |= BTN_LEFT;
      else if (tx > sx) keys |= BTN_RIGHT;
    }
    thumb = keys;
    uint8_t r = run(g, FRAME_MS);
    if (iAllAliens() == 0) (*cleared)++;
    if (r != GAME_ON) { thumb = 0; return r; }
  }
  thumb = 0;
  return GAME_ON;
}

KC_TEST(invaders_a_bot_clears_a_wave_and_the_next_comes) {
  const GameDef& g = gameNamed("INVADERS");
  start(g, 2);
  int cleared = 0;
  uint8_t r = GAME_ON;
  for (int i = 0; i < 60 && r == GAME_ON && cleared == 0; i++) r = iBot(g, 1000, &cleared);
  CHECK(cleared > 0, "the bot clears the wave (result %u, score %u)", r, engine::score);
  CHECK(engine::score >= 34, "score counts the kills (3 + 2 + 1 per column) and the wave (%u)",
        engine::score);
  if (cleared == 0) return;
  run(g, 1100);
  CHECK(iAllAliens() == 12, "the next wave arrives (%d aliens)", iAllAliens());
}

/* An alien's shot takes at least FALL_MIN_MS (600 ms) from where it appears to the cannon's nub
   row, however low the aliens are: time to see it and step aside. */
KC_TEST(invaders_a_shot_gives_time_to_step_aside) {
  const GameDef& g = gameNamed("INVADERS");
  int measured = 0, quickest = 99999, lowest = 0;
  for (uint32_t seed = 1; seed <= 6; seed++) {
    start(g, seed);
    tap(g, BTN_LEFT, 1500);  // the cannon at the left edge: the shots that fall elsewhere fall freely
    int seenAt[MATRIX_W], seenY[MATRIX_W];
    for (int x = 0; x < MATRIX_W; x++) seenAt[x] = -1;
    for (int t = 0; t < 30000; t += FRAME_MS) {
      if (run(g, FRAME_MS) != GAME_ON) break;
      for (int x = 4; x < MATRIX_W; x++) {
        int top = -1;  // the column's alien shot: we never fire, so every BR_BRIGHT pixel is one
        for (int y = 1; y <= 10; y++)
          if (gfx::get((int8_t)x, (int8_t)y) == BR_BRIGHT) top = y;
        if (top < 0) { seenAt[x] = -1; continue; }
        if (seenAt[x] < 0 || top < seenY[x]) { seenAt[x] = t; seenY[x] = top; }
        if (top == 10 && seenY[x] < 10) {
          int ms = t - seenAt[x];
          if (seenY[x] > lowest) lowest = seenY[x];
          if (ms < quickest) quickest = ms;
          measured++;
          seenY[x] = 10;
        }
      }
    }
  }
  CHECK(measured >= 5, "shots measured: %d", measured);
  CHECK(lowest >= 8, "shots from low aliens were among them (the lowest start: row %d)", lowest);
  CHECK(quickest >= 600 - 2 * FRAME_MS, "the quickest shot reached the nub row %d ms after it appeared", quickest);
}
