/*
 * test_game_rally.cpp — RALLY: the countdown, speed (accelerate, coast,
 * brake), steering, the bending road, grass, rivals (bump, overtake),
 * checkpoints and the clock, and a bot that drives all three races.
 */
#include "tests.h"

namespace rally {
int testPhase();
int testRace();
int testSpeed();
int testTop();
int testLat();
int testCarPx();
int32_t testTimeMs();
int testLap();
int testNextCp();
int testRow();
int testLapRows();
int testCpEvery();
int testRoadCx(int row);
int testRoadW(int row);
bool testOffRoad();
int testRivals();
int testRank();
int testBumps();
int testOvertakes();
int testRivalD(int i);
int testRivalPx(int i);
int testRivalSpeed(int i);
void testSetSpeed(int s);
void testSetTime(int32_t ms);
void testSetLat(int l);
void testSetRow(int row);
void testPlaceRival(int i, int dRows, int lat, int spd);
void testParkRivals();
}  // namespace rally

using namespace rally;

enum { P_COUNT, P_RUN, P_FINISH, P_OUT, P_DNQ };
#define FR 20

static const GameDef& begin() {
  const GameDef& g = gameNamed("RALLY");
  start(g);
  return g;
}
static const GameDef& racing() {
  const GameDef& g = begin();
  run(g, 2300);
  testParkRivals();
  return g;
}
static uint8_t frames(const GameDef& g, int n) {
  uint8_t r = GAME_ON;
  for (int i = 0; i < n && r == GAME_ON; i++) r = run(g, FR);
  return r;
}
/* how many frames of n change the picture */
static int changes(const GameDef& g, int n) {
  uint8_t prev[MATRIX_W * MATRIX_H];
  int c = 0;
  memcpy(prev, display::fb, sizeof prev);
  for (int i = 0; i < n; i++) {
    run(g, FR);
    if (memcmp(prev, display::fb, sizeof prev)) c++;
    memcpy(prev, display::fb, sizeof prev);
  }
  return c;
}

KC_TEST(rally_listed) {
  const GameDef& g = gameNamed("RALLY");
  CHECK(g.intro && g.lose && g.win, "tunes wired");
}

KC_TEST(rally_countdown_holds) {
  const GameDef& g = begin();
  thumb = BTN_A;
  frames(g, 50);  // 1 s, still counting
  CHECK(testPhase() == P_COUNT, "still counting");
  CHECK(testSpeed() == 0 && testRow() == 0, "held at the start");
  frames(g, 80);
  CHECK(testPhase() == P_RUN, "GO");
  frames(g, 30);
  CHECK(testSpeed() > 0, "away after GO");
  thumb = 0;
}

KC_TEST(rally_accelerate_coast_brake) {
  const GameDef& g = racing();
  thumb = BTN_A;
  frames(g, 50);
  int s1 = testSpeed();
  frames(g, 100);
  int s2 = testSpeed();
  CHECK(s1 > 200 && s2 > s1, "A accelerates (%d -> %d)", s1, s2);
  CHECK(s2 <= testTop(), "capped");
  /* the curbs scroll faster when fast */
  int fast = changes(g, 25);
  thumb = 0;
  frames(g, 150);
  int s3 = testSpeed();
  CHECK(s3 < s2, "coasting slows (%d -> %d)", s2, s3);
  int slow = changes(g, 25);
  CHECK(fast > slow, "curbs scroll faster at speed (%d vs %d)", fast, slow);
  /* brake vs coast from the same speed */
  testSetSpeed(900);
  frames(g, 20);
  int coast = testSpeed();
  testSetSpeed(900);
  thumb = BTN_B;
  frames(g, 20);
  thumb = 0;
  CHECK(testSpeed() < coast - 100, "B slows faster (%d vs %d)", testSpeed(), coast);
}

KC_TEST(rally_steer_rate_grows_with_speed) {
  const GameDef& g = racing();
  testSetRow(0);
  testSetSpeed(100);
  testSetLat(0);
  thumb = BTN_RIGHT;
  frames(g, 10);
  int slow = testLat();
  thumb = 0;
  testSetLat(0);
  testSetSpeed(1000);
  thumb = BTN_RIGHT;
  frames(g, 10);
  int fast = testLat();
  thumb = 0;
  CHECK(slow > 0 && fast > slow * 2, "right moves, faster when fast (%d vs %d)", slow, fast);
  int px0 = testCarPx();
  testSetLat(0);
  testSetSpeed(1000);
  thumb = BTN_LEFT;
  frames(g, 10);
  thumb = 0;
  CHECK(testCarPx() < px0 && testLat() < 0, "left moves left");
}

KC_TEST(rally_road_bends) {
  const GameDef& g = racing();
  int lo = 99, hi = -99;
  for (int row = 0; row < testLapRows(); row += 4) {
    testSetRow(row);
    run(g, FR);
    int cx = testRoadCx(1);
    if (cx < lo) lo = cx;
    if (cx > hi) hi = cx;
  }
  CHECK(hi - lo >= 5, "the road's far end swings over %d..%d", lo, hi);
  /* the road drifts the car outward in a bend: find a bend and coast */
  int found = 0;
  for (int row = 0; row < testLapRows(); row += 2) {
    testSetRow(row);
    run(g, FR);
    if (testRoadCx(1) - 6 >= 2) { found = row; break; }
  }
  testSetRow(found + 10);
  testSetLat(0);
  testSetSpeed(1000);
  thumb = BTN_A;
  frames(g, 6);
  thumb = 0;
  CHECK(testRoadCx(1) > 6, "bending right");
  CHECK(testLat() < 0, "pushed left, outward (%d)", testLat());
}

KC_TEST(rally_grass_slows) {
  const GameDef& g = racing();
  thumb = BTN_A;
  testSetRow(0);
  testSetSpeed(900);
  testSetLat(1200);
  frames(g, 2);
  CHECK(testOffRoad(), "on the grass");
  int s0 = testSpeed();
  testSetLat(1200);
  frames(g, 30);
  CHECK(testSpeed() < s0 - 200, "grass slows (%d -> %d)", s0, testSpeed());
  CHECK(testPhase() == P_RUN, "no crash");
  thumb = 0;
}

KC_TEST(rally_bump_costs_speed) {
  const GameDef& g = racing();
  testSetRow(0);
  testSetLat(0);
  testSetSpeed(900);
  testPlaceRival(0, 3, 0, 300);
  thumb = BTN_A;
  int b0 = testBumps();
  int top = 0;
  for (int i = 0; i < 40 && testBumps() == b0; i++) { run(g, FR); top = testSpeed(); }
  thumb = 0;
  CHECK(testBumps() == b0 + 1, "bumped");
  CHECK(top < 700, "speed lost (%d)", top);
  run(g, FR);
  CHECK(testLat() != 0, "knocked sideways");
}

KC_TEST(rally_overtake_scores) {
  const GameDef& g = racing();
  testSetRow(0);
  testSetLat(0);
  testSetSpeed(900);
  testPlaceRival(0, 4, 600, 300);
  int s0 = engine::score;
  thumb = BTN_A;
  frames(g, 60);
  thumb = 0;
  CHECK(testOvertakes() >= 1, "overtook");
  CHECK(engine::score >= s0 + 100, "100 for it (%d -> %d)", s0, engine::score);
  CHECK(testRank() >= 1 && testRank() <= testRivals() + 1, "rank sane");
}

KC_TEST(rally_checkpoints_and_clock) {
  const GameDef& g = racing();
  int t0 = testTimeMs();
  CHECK(t0 > 33000 && t0 <= 35000, "35 s start (%d)", t0);
  testSetRow(testCpEvery() - 3);
  testSetSpeed(900);
  int before = 0;
  thumb = BTN_A;
  for (int i = 0; i < 30 && testNextCp() == 1; i++) { before = testTimeMs(); run(g, FR); }
  thumb = 0;
  CHECK(testNextCp() == 2, "checkpoint passed");
  CHECK(testTimeMs() > before + 4000, "time added (%d -> %d)", before, (int)testTimeMs());
  /* the time left shows in digits right after */
  Box b = box(BR_BRIGHT, BR_BRIGHT, 0, 6);
  CHECK(b.n >= 8, "time digits shown");
  /* time out loses */
  testSetTime(200);
  uint8_t r = frames(g, 60);
  CHECK(r == GAME_LOSE, "time out loses");
}

/* ---- the driver bot ---- */
static uint8_t drive(const GameDef& g) {
  static int hold = 0, dir = 0;
  int want = 0;
  int tgt = (testRoadCx(4) - 6) * 256;
  int lat = testLat();
  if (lat < tgt - 90) want = 1;
  else if (lat > tgt + 90) want = -1;
  int px = testCarPx();
  int lim = testRoadW(10) * 128 - 350;
  for (int i = 0; i < testRivals(); i++) {
    int d = testRivalD(i);
    if (d >= -1 && d <= 7 && abs(testRivalPx(i) - px) <= 3) {
      int rl = (testRivalPx(i) + 1 - 6) * 256;
      int side = rl > 0 ? -1 : 1;
      if (rl == 0) side = lat >= 0 ? 1 : -1;
      tgt = rl + side * 640;
      if (tgt > lim) tgt = rl - 640;
      if (tgt < -lim) tgt = rl + 640;
      break;
    }
  }
  if (tgt > lim) tgt = lim;
  if (tgt < -lim) tgt = -lim;
  want = lat < tgt - 90 ? 1 : lat > tgt + 90 ? -1 : 0;
  if (want != dir && hold < 2) want = dir;
  if (want != dir) { dir = want; hold = 0; }
  hold++;
  if (getenv("RALLY_DBG") && (testRow() % 20 == 0)) printf("row %d spd %d lat %d tgt %d off %d t %d\n", testRow(), testSpeed(), lat, tgt, testOffRoad(), (int)testTimeMs());
  thumb = BTN_A | (dir > 0 ? BTN_RIGHT : dir < 0 ? BTN_LEFT : 0);
  return run(g, FR);
}

KC_TEST(rally_bot_wins) {
  const GameDef& g = begin();
  uint8_t r = GAME_ON;
  int lastRace = 0, frames_ = 0;
  int finishScore[3] = {0, 0, 0};
  while (r == GAME_ON && frames_ < 25000) {
    thumb = 0;
    int race = testRace();
    if (race != lastRace) { printf("  race %d done at frame %d score %d\n", lastRace, frames_, engine::score); finishScore[lastRace] = engine::score; lastRace = race; }
    if (testPhase() == P_COUNT || testPhase() == P_FINISH) {
      r = run(g, FR);
    } else {
      r = drive(g);
    }
    frames_++;
  }
  thumb = 0;
  CHECK(r == GAME_WIN, "the bot wins (result %d, race %d, row %d, cp %d, time %d, frames %d)", r,
        testRace(), testRow(), testNextCp(), (int)testTimeMs(), frames_);
  CHECK(lastRace == 2, "went through three races");
  CHECK(finishScore[0] > 500 && finishScore[1] > finishScore[0], "score counts %d %d", finishScore[0],
        finishScore[1]);
  CHECK(engine::score > finishScore[1], "final score %d", engine::score);
  printf("  rally bot: %d frames, score %d, bumps %d, overtakes %d\n", frames_, engine::score,
         testBumps(), testOvertakes());
}

/* Up is the gas as A is (a newcomer's first try in a top-down racer), Down the brake as B is. */
KC_TEST(rally_up_drives_like_a) {
  const GameDef& g = gameNamed("RALLY");
  uint16_t got[3];
  const uint8_t keys[3] = {0, BTN_UP, BTN_A};
  for (int k = 0; k < 3; k++) {
    start(g, 2);
    run(g, 4500);  // the countdown
    thumb = keys[k];
    run(g, 4000);
    thumb = 0;
    got[k] = engine::score;
  }
  CHECK(got[0] == 0, "nothing held: the car stays (score %u)", got[0]);
  CHECK(got[1] > 0 && got[1] == got[2], "Up drives as A does (%u vs %u)", got[1], got[2]);
  /* Down brakes: Up then Down covers less than Up held all along */
  start(g, 2);
  run(g, 4500);
  thumb = BTN_UP;
  run(g, 2000);
  thumb = BTN_DOWN;
  run(g, 2000);
  thumb = 0;
  uint16_t braked = engine::score;
  start(g, 2);
  run(g, 4500);
  thumb = BTN_UP;
  run(g, 2000);
  thumb = 0;
  run(g, 2000);
  CHECK(braked < engine::score, "Down brakes (%u, coasting %u)", braked, engine::score);
}

/* A race must be placed in: the podium in races 1 and 2 (3rd goes on, 4th loses the round), the win in
   race 3. Rivals are put ahead or behind at the finish. */
static uint8_t rFinish(const GameDef& g, int ahead) {
  testSetRow(12 * testCpEvery() - 2);  // the checkpoints before pass a frame each, then the finish
  testSetSpeed(900);
  for (int i = 0; i < testRivals(); i++) testPlaceRival(i, i < ahead ? 40 : -20, 0, i < ahead ? 2000 : 100);
  thumb = BTN_A;
  uint8_t r = GAME_ON;
  for (int f = 0; f < 60 && r == GAME_ON && testPhase() == P_RUN; f++) r = run(g, FR);
  thumb = 0;
  return r;
}

KC_TEST(rally_a_race_must_be_placed_in) {
  /* race 1, 4th: the place blinks, the round is lost */
  const GameDef& g = racing();
  uint8_t r = rFinish(g, 3);
  CHECK(r == GAME_ON && testPhase() == P_DNQ, "4th at the finish: out (phase %d)", testPhase());
  r = frames(g, 150);
  CHECK(r == GAME_LOSE, "...and the round is lost (result %u)", r);
  /* race 1, 3rd: on to race 2 */
  racing();
  rFinish(g, 2);
  CHECK(testPhase() == P_FINISH, "3rd at the finish: on (phase %d)", testPhase());
  frames(g, 160);
  CHECK(testRace() == 1, "...to race 2 (race %d)", testRace());
  /* race 3, 2nd: lost; 1st: won */
  for (int ahead = 1; ahead >= 0; ahead--) {
    racing();
    for (int race = 0; race < 2; race++) {
      rFinish(g, 0);
      frames(g, 160);
      run(g, 2300);  // the next race's countdown
      testParkRivals();
    }
    CHECK(testRace() == 2, "in race 3 (race %d)", testRace());
    r = rFinish(g, ahead);
    if (ahead) {
      CHECK(r == GAME_ON && testPhase() == P_DNQ, "race 3, 2nd: out (phase %d)", testPhase());
      CHECK(frames(g, 150) == GAME_LOSE, "...lost");
    } else {
      CHECK(r == GAME_WIN, "race 3, 1st: the round is won (result %u)", r);
    }
  }
}

/* The place that blinks after the finish is the one at the line: until firmware 1.1 it was worked out again every
   frame, so a 1st turned into a 2nd as the rivals went past the coasting car. Read from the picture. */
KC_TEST(rally_the_place_shown_is_the_one_at_the_line) {
  uint8_t digits[10][15];
  for (int d = 0; d < 10; d++) {
    gfx::clear();
    gfx::digit(5, 3, (uint8_t)d, BR_MAX);
    for (int i = 0; i < 15; i++) digits[d][i] = gfx::get((int8_t)(5 + i % 3), (int8_t)(3 + i / 3));
  }
  for (int ahead : {0, 1, 3}) {
    const GameDef& g = racing();
    testSetRow(12 * testCpEvery() - 2);
    testSetSpeed(testTop());
    for (int i = 0; i < testRivals(); i++)
      testPlaceRival(i, i < ahead ? 40 : -3 - 3 * i, 0, i < ahead ? testTop() : testTop() * 9 / 10);
    thumb = BTN_A;
    for (int f = 0; f < 60 && testPhase() == P_RUN; f++) run(g, FR);
    thumb = 0;
    int phase = testPhase(), shown = 0, wrong = 0, passed = 0;
    CHECK(phase == (ahead < 3 ? P_FINISH : P_DNQ), "%d ahead at the line (phase %d)", ahead, phase);
    for (int f = 0; f < 160 && run(g, FR) == GAME_ON && testPhase() == phase; f++) {
      if (testRank() != ahead + 1) passed++;
      if (gfx::get(4, 2) || gfx::get(8, 8)) continue;  // the digit's box is dark round it
      for (int d = 0; d < 10; d++) {
        int same = 0;
        for (int i = 0; i < 15; i++) same += gfx::get((int8_t)(5 + i % 3), (int8_t)(3 + i / 3)) == digits[d][i];
        if (same == 15) {
          shown++;
          if (d != ahead + 1) wrong++;
        }
      }
    }
    CHECK(shown > 30, "the place blinks (%d frames)", shown);
    CHECK(ahead == 1 || passed > 0, "a rival went past after the line (%d frames)", passed);
    CHECK(!wrong, "%d ahead at the line: another place shown in %d frames of %d", ahead, wrong, shown);
  }
}
