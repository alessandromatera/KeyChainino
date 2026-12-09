/*
 * test_game_whack.cpp — WHACK: six holes, one per button; hits score, a
 * bomb (dim, blinking) costs a life, so does a target that burrows.
 */
#include "tests.h"

/* Up, Right, Down, Left, B, A: the holes' top-left and their buttons. */
static const int wX[6] = {2, 4, 2, 0, 7, 10};
static const int wY[6] = {1, 4, 7, 4, 6, 4};
static const uint8_t wBtn[6] = {BTN_UP, BTN_RIGHT, BTN_DOWN, BTN_LEFT, BTN_B, BTN_A};

static int wTarget() {  // a hole showing a target (full level), or -1
  for (int h = 0; h < 6; h++)
    if (gfx::get(wX[h], wY[h]) == BR_MAX && gfx::get(wX[h] + 1, wY[h] + 1) == BR_MAX) return h;
  return -1;
}

static int wBomb() {  // a hole showing a bomb in its lit phase, or -1
  for (int h = 0; h < 6; h++)
    if (gfx::get(wX[h], wY[h]) == BR_MID && gfx::get(wX[h] + 1, wY[h] + 1) == BR_MID) return h;
  return -1;
}

static int wLives() {
  int n = 0;
  for (int x = 9; x < 12; x++) n += gfx::get((int8_t)x, 0) > 0;
  return n;
}

/* Press hole h's button for two frames. */
static uint8_t wPress(const GameDef& g, int h) {
  thumb = wBtn[h];
  uint8_t r = run(g, 2 * FRAME_MS);
  thumb = 0;
  return r == GAME_ON ? run(g, 2 * FRAME_MS) : r;
}

KC_TEST(whack_each_button_hits_its_own_hole) {
  const GameDef& g = gameNamed("WHACK");
  start(g, 3);
  run(g, FRAME_MS);
  CHECK(wLives() == 3, "three lives show (%d)", wLives());
  bool hit[6] = {};
  bool wrongChecked = false;
  for (int i = 0; i < 6000; i++) {
    uint8_t r = run(g, FRAME_MS);
    CHECK(r == GAME_ON, "bot lost the round");
    if (r != GAME_ON) return;
    int h = wTarget();
    if (h < 0) continue;
    if (!wrongChecked) {  // another hole's button does nothing while its hole is empty
      int other = (h + 1) % 6;
      if (gfx::get(wX[other], wY[other]) == BR_LOW) {
        uint16_t s0 = engine::score;
        wPress(g, other);
        CHECK(engine::score == s0, "a button of an empty hole scores nothing");
        CHECK(wLives() == 3, "...and costs nothing");
        wrongChecked = true;
        continue;
      }
    }
    uint16_t s0 = engine::score;
    wPress(g, h);
    if (engine::score == s0 + 1) hit[h] = true;
    bool all = true;
    for (int k = 0; k < 6; k++) all = all && hit[k];
    if (all) break;
  }
  for (int h = 0; h < 6; h++) CHECK(hit[h], "hole %d is hit by its button (0x%02X)", h, wBtn[h]);
  CHECK(wrongChecked, "wrong-button check ran");
  CHECK(wLives() == 3, "no life lost by a hitting bot (%d)", wLives());
  CHECK(engine::score >= 6, "hits score (%u)", engine::score);
}

KC_TEST(whack_a_bomb_costs_a_life) {
  const GameDef& g = gameNamed("WHACK");
  start(g, 4);
  int b = -1;
  for (int i = 0; i < 6000 && b < 0; i++) {
    CHECK(run(g, FRAME_MS) == GAME_ON, "bot lost the round");
    int h = wTarget();
    if (h >= 0) { wPress(g, h); continue; }
    b = wBomb();
  }
  CHECK(b >= 0, "a bomb shows up");
  if (b < 0) return;
  uint16_t s0 = engine::score;
  wPress(g, b);
  run(g, 3 * FRAME_MS);
  run(g, 300);  // the red flash passes
  CHECK(engine::score == s0, "a bomb scores nothing");
  CHECK(wLives() == 2, "hitting a bomb costs a life (%d left)", wLives());
}

KC_TEST(whack_leaving_bombs_costs_nothing) {
  const GameDef& g = gameNamed("WHACK");
  start(g, 6);
  /* hit every target, never a bomb: lives stay at 3 for a long time */
  for (int i = 0; i < 9000; i++) {
    CHECK(run(g, FRAME_MS) == GAME_ON, "round ended");
    int h = wTarget();
    if (h >= 0) wPress(g, h);
  }
  CHECK(wLives() == 3, "ignored bombs burrow harmlessly (%d lives)", wLives());
  CHECK(engine::score > 20, "score kept rising (%u)", engine::score);
}

KC_TEST(whack_misses_lose_three_lives) {
  const GameDef& g = gameNamed("WHACK");
  start(g, 2);
  uint8_t r = GAME_ON;
  int minLives = 3;
  for (int i = 0; i < 1500 && r == GAME_ON; i++) {  // 30 s of doing nothing
    r = run(g, FRAME_MS);
    if (r == GAME_ON) minLives = wLives() < minLives ? wLives() : minLives;
  }
  CHECK(r == GAME_LOSE, "targets that burrow unhit end the round (result %u)", r);
  CHECK(minLives <= 1, "the pips counted down (%d)", minLives);
  CHECK(engine::score == 0, "no score");
}

KC_TEST(whack_speeds_up) {
  const GameDef& g = gameNamed("WHACK");
  start(g, 8);
  int early = 0, late = 0;  // targets appearing in 10 s windows
  bool was = false;
  for (int i = 0; i < 3000; i++) {
    CHECK(run(g, FRAME_MS) == GAME_ON, "round ended");
    int h = wTarget();
    if (h >= 0 && !was) { if (i < 500) early++; else if (i > 2500) late++; }
    was = h >= 0;
    if (h >= 0) wPress(g, h);
  }
  CHECK(late > early, "more targets per 10 s later on (%d -> %d)", early, late);
}

/* Past 25 points a target still stays up less and less, down to about 0.42 s: the round can't go on
   for good at one pace (until 2026-11-22 it stopped at 0.65 s, which a person's reaction always beat). */
static int wStayAt(const GameDef& g, uint16_t score) {
  start(g, 3);
  run(g, 100);
  engine::score = score;
  for (int t = 0; t < 20000; t += FRAME_MS) {  // wait for a target to pop, then time it (no press)
    run(g, FRAME_MS);
    engine::score = score;
    if (wTarget() < 0) continue;
    int h = wTarget(), ms = 0, lives = wLives();
    while (ms < 3000) {
      run(g, FRAME_MS);
      engine::score = score;
      ms += FRAME_MS;
      uint8_t v = gfx::get(wX[h], wY[h]);
      if ((v != BR_MAX && v != BR_HIGH) || wLives() != lives) break;  // burrowed: a life goes (it blinks to BR_HIGH first)
    }
    return ms;
  }
  return -1;
}

KC_TEST(whack_targets_keep_getting_quicker) {
  const GameDef& g = gameNamed("WHACK");
  int at25 = wStayAt(g, 25), at60 = wStayAt(g, 60), at200 = wStayAt(g, 200);
  CHECK(at25 > 560, "at 25 points a target stays %d ms", at25);
  CHECK(at60 < at25 - 100, "at 60 points less (%d ms)", at60);
  CHECK(at200 >= 380 && at200 <= 480, "at 200 points about 0.42 s (%d ms)", at200);
}
