/*
 * test_game_echo.cpp — ECHO: six pads, one per button, laid out like the
 * buttons; a bot that reads the playback from the framebuffer and repeats
 * it passes rounds; a wrong press (or silence) ends the round.
 */
#include "tests.h"

/* Up, Right, Down, Left, B, A: the pads' top-left and their buttons. */
static const int ePadX[6] = {2, 4, 2, 0, 7, 10};
static const int ePadY[6] = {1, 4, 7, 4, 6, 4};
static const uint8_t ePadBtn[6] = {BTN_UP, BTN_RIGHT, BTN_DOWN, BTN_LEFT, BTN_B, BTN_A};

static int eLit() {  // the pad lit at full level, or -1
  for (int p = 0; p < 6; p++)
    if (gfx::get(ePadX[p], ePadY[p]) == BR_MAX && gfx::get(ePadX[p] + 1, ePadY[p] + 1) == BR_MAX) return p;
  return -1;
}

static bool eYourTurn() {  // the pads rest at BR_MID while it's your turn
  for (int p = 0; p < 6; p++)
    if (gfx::get(ePadX[p], ePadY[p]) == BR_MID) return true;
  return false;
}

/* Watch one playback; fills seq, returns its length (-1: gave up). */
static int eWatch(const GameDef& g, int* seq) {
  int n = 0, prev = -1;
  bool armed = false;  // wait for a dark frame first (our own last press may still glow)
  for (int i = 0; i < 2000; i++) {
    if (run(g, FRAME_MS) != GAME_ON) return -1;
    int p = eLit();
    if (eYourTurn()) return n;
    if (p < 0) armed = true;
    if (armed && p >= 0 && p != prev && n < 40) seq[n++] = p;
    prev = p;
  }
  return -1;
}

static uint8_t ePlay(const GameDef& g, const int* seq, int n) {
  for (int i = 0; i < n; i++) {
    thumb = ePadBtn[seq[i]];
    uint8_t r = run(g, 2 * FRAME_MS);
    thumb = 0;
    if (r == GAME_ON) r = run(g, 2 * FRAME_MS);
    if (r != GAME_ON) return r;
  }
  return GAME_ON;
}

KC_TEST(echo_bot_passes_rounds_and_uses_all_six_pads) {
  const GameDef& g = gameNamed("ECHO");
  start(g, 5);
  bool seen[6] = {};
  int rounds = 0;
  for (int r = 1; r <= 14; r++) {
    int seq[40];
    int n = eWatch(g, seq);
    CHECK(n == r, "round %d plays %d steps", r, n);
    if (n != r) return;
    for (int i = 0; i < n; i++) seen[seq[i]] = true;
    uint8_t res = ePlay(g, seq, n);
    CHECK(res == GAME_ON, "round %d repeated correctly but the game ended (%u)", r, res);
    if (res != GAME_ON) return;
    run(g, 100);
    rounds = r;
    CHECK(engine::score == (uint16_t)r, "score counts rounds (%u after %d)", engine::score, r);
    bool all = true;
    for (int p = 0; p < 6; p++) all = all && seen[p];
    if (all && r >= 5) break;
  }
  for (int p = 0; p < 6; p++) CHECK(seen[p], "pad %d (button 0x%02X) was played and accepted", p, ePadBtn[p]);
  CHECK(rounds >= 5, "several rounds passed (%d)", rounds);
}

KC_TEST(echo_playback_speeds_up) {
  const GameDef& g = gameNamed("ECHO");
  start(g, 2);
  int seq[40];
  uint32_t firstLen = 0, lastLen = 0;
  for (int r = 1; r <= 20; r++) {
    uint32_t t0 = host::nowMs();
    int n = eWatch(g, seq);
    if (n != r) { CHECK(false, "round %d plays %d steps", r, n); return; }
    uint32_t len = (host::nowMs() - t0) / (uint32_t)n;
    if (r == 2) firstLen = len;
    if (r == 20) lastLen = len;
    if (ePlay(g, seq, n) != GAME_ON) { CHECK(false, "ended at round %d", r); return; }
    run(g, 100);
  }
  CHECK(lastLen < firstLen, "later playback is faster per step (%u ms -> %u ms)", firstLen, lastLen);
}

KC_TEST(echo_wrong_press_loses) {
  const GameDef& g = gameNamed("ECHO");
  for (int wrongPad = 0; wrongPad < 6; wrongPad++) {
    start(g, 7 + wrongPad);
    int seq[40];
    int n = eWatch(g, seq);
    CHECK(n == 1, "round 1 has one step");
    int bad = (seq[0] + 1 + wrongPad % 5) % 6;  // any pad but the right one
    thumb = ePadBtn[bad];
    uint8_t r = run(g, 2 * FRAME_MS);
    thumb = 0;
    if (r == GAME_ON) r = run(g, 3000);
    CHECK(r == GAME_LOSE, "pressing the wrong pad ends the round (result %u)", r);
    CHECK(engine::score == 0, "no round was completed");
  }
}

KC_TEST(echo_wrong_press_later_in_the_sequence_loses) {
  const GameDef& g = gameNamed("ECHO");
  start(g, 3);
  int seq[40];
  int n = eWatch(g, seq);
  ePlay(g, seq, n);
  run(g, 100);
  n = eWatch(g, seq);
  CHECK(n == 2, "round 2 has two steps");
  ePlay(g, seq, 1);  // the first right...
  thumb = ePadBtn[(seq[1] + 1) % 6];  // ...the second wrong
  uint8_t r = run(g, 2 * FRAME_MS);
  thumb = 0;
  if (r == GAME_ON) r = run(g, 3000);
  CHECK(r == GAME_LOSE, "a wrong second step loses (result %u)", r);
  CHECK(engine::score == 1, "the finished round counts (%u)", engine::score);
}

KC_TEST(echo_silence_loses) {
  const GameDef& g = gameNamed("ECHO");
  start(g);
  uint8_t r = run(g, 12000);
  CHECK(r == GAME_LOSE, "no press for five seconds ends the round (result %u)", r);
}

KC_TEST(echo_presses_during_playback_are_ignored) {
  const GameDef& g = gameNamed("ECHO");
  start(g, 4);
  uint8_t r = GAME_ON;
  for (int i = 0; i < 100 && !eYourTurn() && r == GAME_ON; i++) {
    thumb = ePadBtn[i % 6];
    r = run(g, FRAME_MS);
  }
  thumb = 0;
  CHECK(r == GAME_ON, "mashing during the playback doesn't lose (%u)", r);
}
