/*
 * test_game_palace.cpp — PALACE: running, careful steps that never leave an edge, the two jumps, climbing,
 * hanging and dropping, spikes, loose floor, a plate and its gate, a potion, a sword fight, dying and
 * starting the level again, the kept level (leave, resume, a new game) and the end.
 * And every level start to end, by a bot that plays the real game along the route the levels' solver
 * found (tools/palace_levels.py, palace_levels.h ROUTES), fighting the guards on the way.
 * The places used below are level 1's (tools/palace_levels.py): change the map, change them.
 */
#include "tests.h"

namespace palace {
uint8_t testMode();
uint8_t testAct();
void testHero(int* gx, int* gk, int* face);
uint8_t testHp();
uint8_t testMaxHp();
uint8_t testLevel();
uint16_t testDeaths();
bool testFight();
bool testGuard(int* act, int* t, int* hp, int* dist);
uint16_t testTell();
uint16_t testChopPhase(int gx);
uint8_t testTile(int gx, int gk);
int testCamY();
int testLevels();
const uint8_t* testRoute(int level);
void testPlace(int gx, int gk, int face);
void testSetHp(uint8_t hp);
void testGoLevel(int level);
}  // namespace palace
using namespace palace;

enum { M_TITLE, M_LEVEL, M_PLAY };
enum { A_IDLE, A_RUN, A_STEP, A_CROUCH, A_AIR, A_LAND, A_HOP, A_REACH, A_HANGDOWN, A_HANG,
       A_CLIMB, A_FALL, A_DEAD, A_EXIT, A_FSTEP, A_STRIKE, A_RECOVER, A_PARRY, A_HURT };
enum { G_IDLE, G_STEP, G_WINDUP, G_STRIKE, G_RECOVER, G_PARRY, G_HURT, G_STAGGER, G_DEAD, G_GONE };
enum { T_GAP, T_FLOOR, T_WALL, T_SPIKES, T_LOOSE, T_CHOP, T_POTION, T_BIG, T_EXIT, T_EXITPLATE,
       T_PLATE = 10, T_GATE = 16 };

static const GameDef& G() { return gameNamed("PALACE"); }
static int hx() { int x, k, f; testHero(&x, &k, &f); return x; }
static int hk() { int x, k, f; testHero(&x, &k, &f); return k; }
static int hf() { int x, k, f; testHero(&x, &k, &f); return f; }

/* Into play: past the level's card. */
static void toPlay() {
  for (int i = 0; i < 200 && testMode() != M_PLAY; i++) run(G(), 20);
}
static void begin(uint32_t seed = 1) {
  start(G(), seed);
  toPlay();
}
static uint8_t waitIdle(uint32_t maxMs = 4000) {
  for (uint32_t t = 0; t < maxMs; t += 20) {
    if (testAct() == A_IDLE || testAct() == A_DEAD) return GAME_ON;
    uint8_t r = run(G(), 20);
    if (r != GAME_ON) return r;
  }
  return GAME_ON;
}

KC_TEST(palace_starts_and_runs) {
  start(G());
  CHECK(testMode() == M_LEVEL, "a new game opens on level 1's card (mode %d)", testMode());
  toPlay();
  CHECK(testMode() == M_PLAY && testLevel() == 0, "then play, level 1");
  CHECK(hx() == 1 && hk() == 5 && hf() == 1, "at the start, facing right (%d,%d)", hx(), hk());
  run(G(), 40);
  CHECK(gfx::get(1, 8) == BR_MAX && gfx::get(1, 9) == BR_MAX && gfx::get(1, 10) == BR_MAX,
        "the hero: three BR_MAX pixels over the floor");
  CHECK(gfx::get(5, 11) == BR_MID, "the floor BR_MID");
  thumb = BTN_RIGHT;
  run(G(), 400);
  thumb = 0;
  waitIdle();
  CHECK(hx() >= 4 && hx() <= 5, "Right held 0.4 s: three or four tiles at 130 ms a tile (at %d)", hx());
}

KC_TEST(palace_careful_step_keeps_to_the_edge) {
  begin();
  testPlace(26, 4, 1);  // level 1, room 3: one floor up, a one-tile gap at 27
  thumb = BTN_B;
  run(G(), 60);
  thumb = BTN_B | BTN_RIGHT;
  run(G(), 60);
  thumb = BTN_B;
  run(G(), 400);
  thumb = 0;
  waitIdle();
  CHECK(hx() == 26 && hk() == 4, "a careful step never goes off an edge (%d,%d)", hx(), hk());
  testPlace(25, 4, 1);
  thumb = BTN_B;
  run(G(), 60);
  thumb = BTN_B | BTN_RIGHT;
  run(G(), 60);
  thumb = BTN_B;
  run(G(), 400);
  thumb = 0;
  waitIdle();
  CHECK(hx() == 26, "but it does step to the edge (%d)", hx());
  thumb = BTN_B;
  run(G(), 60);
  thumb = BTN_B | BTN_LEFT;
  run(G(), 60);
  thumb = 0;
  waitIdle();
  CHECK(hx() == 26 && hf() == -1, "facing the other way it only turns (%d, face %d)", hx(), hf());
}

KC_TEST(palace_run_off_an_edge_falls_one_floor) {
  begin();
  testPlace(26, 4, 1);
  uint8_t hp = testHp();
  thumb = BTN_RIGHT;
  run(G(), 60);
  thumb = 0;
  waitIdle();
  CHECK(hx() == 27 && hk() == 5, "off the edge into the gap, down a floor (%d,%d)", hx(), hk());
  CHECK(testHp() == hp && testAct() == A_IDLE, "one floor is safe");
}

KC_TEST(palace_jumps) {
  begin();
  testPlace(26, 4, 1);
  tap(G(), BTN_A);
  waitIdle();
  CHECK(hx() == 28 && hk() == 4, "a standing jump: two tiles on, over the gap (%d,%d)", hx(), hk());
  /* the running jump: 28 -> 30 running, A at 30, over 31-33, landing on 34 */
  testPlace(28, 4, 1);
  thumb = BTN_RIGHT;
  for (int i = 0; i < 40 && hx() < 30; i++) run(G(), 20);
  thumb = BTN_RIGHT | BTN_A;
  run(G(), 40);
  thumb = BTN_RIGHT;
  for (int i = 0; i < 20 && testAct() != A_AIR; i++) run(G(), 20);
  thumb = 0;
  waitIdle();
  CHECK(hx() == 34 && hk() == 4, "a running jump: four tiles on, over three (%d,%d)", hx(), hk());
  CHECK(testHp() > 0 && testAct() == A_IDLE, "and alive");
}

KC_TEST(palace_climb_up_and_hang_down) {
  begin();
  testPlace(27, 5, 1);  // under the one-tile gap
  thumb = BTN_UP;
  for (int i = 0; i < 100 && !(testAct() == A_IDLE && hk() == 4); i++) run(G(), 20);
  thumb = 0;
  CHECK(hx() == 28 && hk() == 4 && hf() == 1, "Up held: hang, then up onto the ledge ahead (%d,%d)", hx(), hk());
  /* back down: Down at the edge hangs, Down again drops */
  testPlace(28, 4, -1);
  tap(G(), BTN_DOWN);
  run(G(), 300);
  CHECK(testAct() == A_HANG, "Down at the edge: hanging (act %d)", testAct());
  tap(G(), BTN_DOWN);
  waitIdle();
  CHECK(hx() == 27 && hk() == 5, "Down again: dropped to the floor below (%d,%d)", hx(), hk());
  /* hang and climb back */
  testPlace(28, 4, -1);
  tap(G(), BTN_DOWN);
  run(G(), 300);
  thumb = BTN_UP;
  for (int i = 0; i < 60 && testAct() != A_IDLE; i++) run(G(), 20);
  thumb = 0;
  CHECK(hx() == 28 && hk() == 4, "or Up climbs back (%d,%d)", hx(), hk());
  /* Up where there is nothing to climb: a hop, nothing moves */
  testPlace(5, 5, 1);
  tap(G(), BTN_UP);
  waitIdle();
  CHECK(hx() == 5 && hk() == 5, "Up with no ledge: a hop in place");
}

/* A screen row shows floor gk of the room whose left tile is gx0: lit where there is floor, dark at a gap. */
static bool rowShows(int row, int gx0, int gk) {
  for (int x = 0; x < 12; x++)
    if ((testTile(gx0 + x, gk) != T_GAP) != (gfx::get((int8_t)x, (int8_t)row) != BR_OFF)) return false;
  return true;
}

/* Up and down the screen follows the hero, his floor the middle one of three: the floor above (with the
   hole you climb through) and the floor below (where a drop lands) are in sight, whichever room they are in
   (until 2026-11-22 a room's top floor had its way up in the room above's
   floor, out of sight, shown by a blinking dot on row 0). */
KC_TEST(palace_the_floors_above_and_below_are_in_sight) {
  begin();
  /* level 1, room 2's top floor (floor 3): the way up is the hole at 26 in floor 2, the room above's */
  testPlace(32, 3, -1);
  run(G(), 20);
  Box b = box(BR_MAX, BR_MAX);
  CHECK(b.y0 == 4 && b.y1 == 6, "the hero stands on the middle floor (rows %d-%d)", b.y0, b.y1);
  CHECK(rowShows(3, 24, 2), "the floor above, the room above's, on row 3");
  CHECK(gfx::get(26 - 24, 3) == BR_OFF && gfx::get(25 - 24, 3) == BR_MID, "its hole at 26, the ledge beside it");
  CHECK(rowShows(7, 24, 3) && rowShows(11, 24, 4), "his floor on row 7, the one below on row 11");
  /* up through it: the screen slides a row a frame till his new floor is the middle one */
  testPlace(26, 3, -1);
  run(G(), 20);
  thumb = BTN_UP;
  int cam = testCamY(), steps = 0, leaps = 0;
  for (int i = 0; i < 120; i++) {
    if (i > 10 && testAct() == A_IDLE && hk() == 2 && testCamY() == 4) break;
    run(G(), 20);
    int d = testCamY() - cam;
    if (d) steps++;
    if (d > 1 || d < -1) leaps++;
    cam = testCamY();
  }
  thumb = 0;
  CHECK(hx() == 25 && hk() == 2, "Up under the hole: up onto floor 2 (%d,%d)", hx(), hk());
  CHECK(cam == 4 && steps == 4 && leaps == 0, "the screen slid up one floor a row at a time (row %d, %d steps, %d leaps)",
        cam, steps, leaps);
  b = box(BR_MAX, BR_MAX);
  CHECK(b.y0 >= 4 && b.y1 <= 7, "the hero on the middle floor again (rows %d-%d)", b.y0, b.y1);
  CHECK(rowShows(3, 24, 1) && rowShows(7, 24, 2) && rowShows(11, 24, 3),
        "floors 1, 2 and 3 in sight: the one he came up from below");
  /* the level's bottom floor: nothing under it, the screen stops at the level's edge */
  testPlace(5, 5, 1);
  run(G(), 20);
  b = box(BR_MAX, BR_MAX);
  CHECK(b.y0 == 8 && b.y1 == 10 && rowShows(3, 0, 3) && rowShows(11, 0, 5), "on the level's bottom floor (rows %d-%d)",
        b.y0, b.y1);
}

KC_TEST(palace_grabs_a_ledge_falling) {
  begin();
  testPlace(26, 4, 1);
  thumb = BTN_RIGHT | BTN_UP;
  run(G(), 300);
  thumb = BTN_UP;
  for (int i = 0; i < 40 && testAct() != A_HANG && testAct() != A_IDLE; i++) run(G(), 20);
  CHECK(testAct() == A_HANG || testAct() == A_CLIMB, "Up held as you fall past the edge: you hang (act %d)", testAct());
  thumb = 0;
}

KC_TEST(palace_spikes) {
  begin();
  /* level 1, room 4, one floor up: spikes at 39 */
  testPlace(37, 4, 1);
  thumb = BTN_RIGHT;
  run(G(), 200);
  thumb = 0;
  run(G(), 100);
  CHECK(testAct() == A_DEAD, "running onto the spikes kills (act %d)", testAct());
  CHECK(testDeaths() == 1, "a death counted");
  run(G(), 1600);
  CHECK(hx() == 1 && hk() == 5 && testAct() == A_IDLE, "back at the level's start (%d,%d)", hx(), hk());
  CHECK(testHp() == testMaxHp(), "with full health");
  testPlace(38, 4, 1);
  run(G(), 40);
  CHECK(gfx::get(39 - 36, 6) == BR_HIGH, "the spikes are up as you come near");
  thumb = BTN_B;
  run(G(), 60);
  thumb = BTN_B | BTN_RIGHT;
  run(G(), 60);
  thumb = BTN_B;
  run(G(), 400);
  thumb = 0;
  waitIdle();
  CHECK(hx() == 39 && testAct() == A_IDLE, "a careful step onto them is safe (%d, act %d)", hx(), testAct());
}

/* FX_SPIKES (2600 -> 3500 Hz, 30 ms): a half period of 2286 .. 3077 TMR1 ticks. */
static bool spikesClick() {
  uint32_t h = sound::halfPeriod();
  return h >= 2200 && h <= 3150;
}

KC_TEST(palace_spikes_click_as_they_spring_up) {
  begin();
  sound::setVolume(VOL_HIGH);
  /* level 1, room 4, one floor up: spikes at 39 */
  testPlace(36, 4, 1);
  run(G(), 40);
  sound::stop();
  run(G(), 40);
  CHECK(!spikesClick(), "three tiles away: down, no click");
  testPlace(37, 4, 1);
  run(G(), 20);
  CHECK(gfx::get(39 - 36, 6) == BR_HIGH, "two tiles away: up");
  CHECK(spikesClick(), "the click as they spring up (half period %u)", (unsigned)sound::halfPeriod());
  run(G(), 40);
  sound::stop();
  run(G(), 100);
  CHECK(!spikesClick(), "once: no click while they stay up");
}

KC_TEST(palace_loose_floor) {
  begin();
  /* level 1, room 3, floor 3: loose at 30 */
  testPlace(29, 3, 1);
  CHECK(testTile(30, 3) == T_LOOSE, "a loose tile");
  thumb = BTN_B;
  run(G(), 60);
  thumb = BTN_B | BTN_RIGHT;
  run(G(), 60);
  thumb = BTN_B;
  run(G(), 400);
  thumb = 0;
  CHECK(hx() == 30 && hk() == 3, "stepped on it");
  run(G(), 700);
  waitIdle();
  CHECK(testTile(30, 3) == T_GAP, "it fell");
  CHECK(hx() == 30 && hk() == 4 && testAct() == A_IDLE, "and you with it, a floor down (%d,%d)", hx(), hk());
  /* running over one: it falls behind you */
  begin();
  testPlace(28, 3, 1);
  thumb = BTN_RIGHT;
  for (int i = 0; i < 30 && hx() < 32; i++) run(G(), 20);
  thumb = 0;
  waitIdle();
  run(G(), 600);
  CHECK(hk() == 3 && hx() >= 32, "running over it you stay up (%d,%d)", hx(), hk());
  CHECK(testTile(30, 3) == T_GAP, "and it falls behind you");
}

KC_TEST(palace_plate_opens_its_gate) {
  begin();
  /* level 1, room 4: gate A at (38,3), its plate at (43,4) */
  testPlace(40, 3, -1);
  thumb = BTN_LEFT;
  run(G(), 500);
  thumb = 0;
  waitIdle();
  CHECK(hx() == 39, "the shut gate stops you (%d)", hx());
  run(G(), 60);  // Left let go
  testPlace(42, 4, 1);
  thumb = BTN_B;
  run(G(), 60);
  thumb = BTN_B | BTN_RIGHT;
  run(G(), 60);
  thumb = BTN_B;
  run(G(), 400);
  thumb = 0;
  run(G(), 600);
  CHECK(hx() == 43, "on the plate");
  testPlace(40, 3, -1);
  thumb = BTN_LEFT;
  run(G(), 500);
  thumb = 0;
  waitIdle();
  CHECK(hx() < 38, "the gate is up: through it (%d)", hx());
}

KC_TEST(palace_potion) {
  begin();
  /* level 1, room 2 top row: a potion at (22,2) */
  testPlace(23, 2, -1);
  testSetHp(1);
  thumb = BTN_LEFT;
  run(G(), 60);
  thumb = 0;
  waitIdle();
  CHECK(testHp() == 2, "a potion: one pip back (%d)", testHp());
  run(G(), 40);
  int pips = 0;
  for (int x = 0; x < 12; x++) pips += gfx::get(x, 0) == BR_LOW;
  CHECK(pips == 2, "shown along the top: two pips (%d)", pips);
}

/* ---- the fight: parry at the tell, strike when he staggers ---- */
static int fightBot(uint32_t maxMs = 30000) {
  int strikes = 0;
  for (uint32_t t = 0; t < maxMs && testFight() && testAct() != A_DEAD; t += 20) {
    int act, gt, ghp, dist;
    if (!testGuard(&act, &gt, &ghp, &dist)) break;
    int towards = hf() > 0 ? BTN_RIGHT : BTN_LEFT;
    uint8_t b = 0;
    if (testAct() == A_IDLE) {
      if (act == G_WINDUP && gt + 260 >= (int)testTell()) b = BTN_B;
      else if (act == G_STAGGER || act == G_RECOVER || (act == G_HURT && gt > 200)) b = BTN_A, strikes++;
      else if (dist > 3 && act != G_STEP) b = (uint8_t)towards;
    }
    thumb = b;
    run(G(), 20);
    if (b) {
      run(G(), 20);
      thumb = 0;
    }
  }
  thumb = 0;
  return strikes;
}

KC_TEST(palace_sword_fight) {
  begin(3);
  /* level 1, room 2, floor 1: the guard (skill 1) at 21 */
  testPlace(15, 1, 1);
  run(G(), 40);
  CHECK(testFight(), "a guard on your floor: en garde");
  CHECK(gfx::get(15 - 12 + 1, 5) == BR_MAX, "your sword out, ahead of you");
  int act, gt, ghp, dist;
  testGuard(&act, &gt, &ghp, &dist);
  CHECK(ghp == 2, "a first guard takes two hits (%d)", ghp);
  /* he comes to three tiles */
  for (int i = 0; i < 150; i++) {
    run(G(), 20);
    testGuard(&act, &gt, &ghp, &dist);
    if (dist == 3) break;
  }
  CHECK(dist == 3, "he stops three tiles away (%d)", dist);
  /* doing nothing, he strikes: the tell first, then a pip gone */
  bool tell = false;
  uint8_t hp = testHp();
  for (int i = 0; i < 200 && testHp() == hp; i++) {
    run(G(), 20);
    if (testGuard(&act, &gt, &ghp, &dist) && act == G_WINDUP) tell = true;
  }
  CHECK(tell && testHp() == hp - 1, "the blade goes back, then the strike lands (%d -> %d)", hp, testHp());
  fightBot();
  CHECK(!testFight() && testAct() != A_DEAD, "the bot parries and strikes him down (act %d)", testAct());
  CHECK(testHp() > 0, "alive (%d pips)", testHp());
}

/* ---- every level by the solver's route ---- */
static bool isRun(uint8_t m) { return m == 'R' || m == 'L'; }
static int dirOf(uint8_t m) { return (m == 'R' || m == 'r') ? 1 : -1; }

/* Careful steps along the floor to x (after a fight moved you); a chopper is run across with its blade up
   (a careful step would stop on it). */
static void stepTo(int x) {
  for (int i = 0; i < 40 && hx() != x && testAct() != A_DEAD; i++) {
    int d = x > hx() ? 1 : -1;
    uint8_t dirB = d > 0 ? BTN_RIGHT : BTN_LEFT;
    if (testTile(hx() + d, hk()) == T_CHOP) {
      int cx = hx() + d;
      for (int q = 0; q < 100 && !(testChopPhase(cx) >= 240 && testChopPhase(cx) <= 900); q++) run(G(), 20);
      thumb = dirB;
      for (int q = 0; q < 30 && hx() != cx + d && testAct() != A_DEAD; q++) run(G(), 20);
      thumb = 0;
      waitIdle();
      continue;
    }
    thumb = BTN_B;
    run(G(), 40);
    thumb = BTN_B | dirB;
    run(G(), 40);
    thumb = BTN_B;
    run(G(), 40);
    thumb = 0;
    waitIdle();
    if (testFight()) fightBot();
  }
}

static bool playLevel(int lv, char* why) {
  const uint8_t* r = testRoute(lv);
  int x = -1, k = -1;  // where the hero should stand before the next move
  for (int i = 0; r[4 * i]; i++) {
    uint8_t m = r[4 * i];
    int ex = r[4 * i + 1], ek = r[4 * i + 2];
    if (testFight()) fightBot();
    if (testAct() == A_DEAD) return snprintf(why, 160, "dead before move %d (%c)", i, m), false;
    if (x >= 0 && (hx() != x || hk() != k)) {
      if (hk() == k) stepTo(x);
      if (hx() != x || hk() != k)
        return snprintf(why, 160, "move %d (%c): at (%d,%d), not (%d,%d)", i, m, hx(), hk(), x, k), false;
    }
    if (isRun(m)) {
      /* a run of one or more tiles along the floor, maybe ending in a running jump */
      int d = dirOf(m), j = i;
      while (r[4 * (j + 1)] && r[4 * (j + 1)] == m && r[4 * (j + 1) + 2] == r[4 * j + 2] &&
             r[4 * (j + 1) + 1] == r[4 * j + 1] + d && r[4 * j + 2] == k)
        j++;
      bool jump = r[4 * (j + 1)] == 'K';
      int tx = r[4 * j + 1];
      uint8_t dirB = d > 0 ? BTN_RIGHT : BTN_LEFT;
      thumb = dirB;
      for (int w = 0; w < 400 && testAct() != A_DEAD && !testFight(); w++) {
        if (hx() == tx) break;
        /* a chopper next: go in only with its blade up for the time it takes; else stop before it and wait.
           Let go a frame late, the run may already have stepped onto it: then run on, never stop on a blade. */
        if (testTile(hx() + d, hk()) == T_CHOP && testTile(hx(), hk()) != T_CHOP) {
          uint16_t ph = testChopPhase(hx() + d);
          if (!(ph >= 220 && ph <= 1150)) {
            thumb = 0;
            waitIdle();
            if (testTile(hx(), hk()) != T_CHOP) {
              run(G(), 40);
              for (int q = 0; q < 100 && !(testChopPhase(hx() + d) >= 240 && testChopPhase(hx() + d) <= 900); q++)
                run(G(), 20);
            }
            thumb = dirB;
          }
        }
        run(G(), 20);
      }
      if (jump && hx() == tx) {
        thumb = dirB | BTN_A;
        run(G(), 40);
        thumb = dirB;
        for (int w = 0; w < 20 && testAct() == A_RUN; w++) run(G(), 20);
        i = j + 1;  // the K
        ex = r[4 * i + 1];
        ek = r[4 * i + 2];
      } else {
        i = j;
        ex = r[4 * j + 1];
        ek = r[4 * j + 2];
      }
      thumb = 0;
    } else if (m == 'r' || m == 'l') {
      uint8_t dirB = dirOf(m) > 0 ? BTN_RIGHT : BTN_LEFT;
      thumb = BTN_B;
      run(G(), 40);
      thumb = BTN_B | dirB;
      run(G(), 40);
      thumb = BTN_B;
      run(G(), 40);
      thumb = 0;
    } else if (m == 'K') {
      /* a running jump on its own: a fight cut the run to it short; back a tile and run in again */
      int d = r[4 * i + 3] ? 1 : -1, tx = hx();
      uint8_t dirB = d > 0 ? BTN_RIGHT : BTN_LEFT;
      stepTo(tx - d);
      thumb = dirB;
      for (int w = 0; w < 20 && hx() != tx && testAct() != A_DEAD; w++) run(G(), 20);
      thumb = dirB | BTN_A;
      run(G(), 40);
      thumb = dirB;
      for (int w = 0; w < 20 && testAct() == A_RUN; w++) run(G(), 20);
      thumb = 0;
    } else if (m == 'J') {
      tap(G(), BTN_A);
    } else if (m == 'U') {
      thumb = 0;  // a fresh press: Up held from the climb before doesn't climb again
      run(G(), 40);
      thumb = BTN_UP;
      for (int w = 0; w < 100 && !(testAct() == A_IDLE && hk() == ek); w++) run(G(), 20);
      thumb = 0;
    } else if (m == 'D') {
      tap(G(), BTN_DOWN);
      for (int w = 0; w < 30 && testAct() != A_HANG; w++) run(G(), 20);
      tap(G(), BTN_DOWN);
    } else if (m == 'E') {
      tap(G(), BTN_UP);
      for (int w = 0; w < 200; w++) {
        uint8_t res = run(G(), 20);
        if (res == GAME_WIN) return true;
        if (testLevel() != lv) return true;
      }
      return snprintf(why, 160, "the exit didn't take (%d,%d)", hx(), hk()), false;
    }
    uint8_t res = waitIdle();
    if (res != GAME_ON) return snprintf(why, 160, "the round ended (%d) at move %d", res, i), false;
    if (testFight()) fightBot();
    if (testAct() == A_DEAD) return snprintf(why, 160, "dead after move %d (%c) at (%d,%d)", i, m, hx(), hk()), false;
    x = ex;
    k = ek;
    if (!testFight() && (hx() != x || hk() != k) && hk() != k)
      return snprintf(why, 160, "move %d (%c) ended at (%d,%d), the solver says (%d,%d)", i, m, hx(), hk(), x, k), false;
  }
  return snprintf(why, 160, "the route has no exit"), false;
}

KC_TEST(palace_every_level_by_its_route) {
  for (int lv = 0; lv < testLevels(); lv++) {
    begin(7 + lv);
    if (lv) {
      testGoLevel(lv);
      toPlay();
    }
    char why[160] = "";
    bool ok = playLevel(lv, why);
    CHECK(ok, "level %d: %s", lv + 1, why);
    CHECK(testDeaths() == 0, "level %d without a death (%d)", lv + 1, testDeaths());
  }
}

KC_TEST(palace_keeps_the_level) {
  begin();
  if (testLevels() < 2) return;
  testGoLevel(1);
  toPlay();
  CHECK(engine::onLeave != nullptr, "the game asks to be told when it's left");
  engine::onLeave();  // the board sleeps or the round is left
  uint32_t w = host::flashWrites;
  engine::onLeave();
  CHECK(host::flashWrites == w, "nothing new: nothing written");
  save::begin(engine::numGames());  // the cell was changed
  engine::claimPool(G());
  G().reset();
  CHECK(testMode() == M_TITLE, "a kept game opens on the title (mode %d)", testMode());
  run(G(), 100);
  tap(G(), BTN_A);
  CHECK(testMode() == M_LEVEL && testLevel() == 1, "A: level 2's card (level %d)", testLevel() + 1);
  toPlay();
  CHECK(testMode() == M_PLAY && testLevel() == 1, "and level 2 in play");
  /* B held on the title: a new game */
  G().reset();
  thumb = BTN_B;
  run(G(), 2100);
  thumb = 0;
  CHECK(testMode() == M_LEVEL && testLevel() == 0, "B held 2 s: a new game, level 1 (level %d)", testLevel() + 1);
}

KC_TEST(palace_the_end) {
  begin();
  testGoLevel(testLevels() - 1);
  toPlay();
  char why[160] = "";
  int lv = testLevels() - 1;
  /* play the last level's route; its exit ends the round */
  const uint8_t* r = testRoute(lv);
  (void)r;
  bool ok = playLevel(lv, why);
  CHECK(ok, "the last level: %s", why);
  uint8_t buf[8];
  CHECK(engine::loadItem(ITEM_PALACE, buf, sizeof(buf)) == 0, "the kept game is emptied at the end");
}


/* Left / Right the other way turns the hero first: a tap only turns (after climbing up through a hole
   he faces the hole, and a newcomer's press to go on used to run him straight back down it); held,
   he turns and then runs. */
KC_TEST(palace_a_tap_the_other_way_turns) {
  begin();
  testPlace(26, 4, 1);  // facing right, an edge two tiles on the left is far
  int gx, gk, face;
  tap(G(), BTN_LEFT, 180, 200);  // an ordinary press, not a quick tap
  testHero(&gx, &gk, &face);
  CHECK(gx == 26 && face == -1, "a press the other way: turned, not moved (x %d, face %d)", gx, face);
  tap(G(), BTN_LEFT, 90, 200);
  testHero(&gx, &gk, &face);
  CHECK(gx == 25, "a tap the way it faces: a tile (x %d)", gx);
  testPlace(26, 4, -1);
  thumb = BTN_RIGHT;
  run(G(), 600);
  thumb = 0;
  waitIdle();
  testHero(&gx, &gk, &face);
  CHECK(face == 1 && gx >= 28, "held the other way: it turns, then runs (x %d, face %d)", gx, face);
}
