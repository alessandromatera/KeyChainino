/*
 * test_game_arena.cpp — ARENA: moving and aiming, firing and the aim lock,
 * the dash, each enemy type, hits and hearts, pickups, waves and the score,
 * and a bot clearing the first waves.
 */
#include "tests.h"

namespace arena {
int testX();
int testY();
int testAimX();
int testAimY();
int testHearts();
void testSetHearts(int h);
int testWave();
bool testInvulnerable();
int testDashCd();
bool testSpread();
int testPlayerBullets();
int testEnemyShots();
int testCount(int type);
int testEnemies();
int testQueued();
int testEnemyType(int i);
int testEnemyX(int i);
int testEnemyY(int i);
int testEnemyHp(int i);
bool testEnemyActive(int i);
bool testPillar(int x, int y);
void testClearEnemies();
int testPlace(int type, int x, int y);
void testSetPos(int x, int y);
void testSetAim(int x, int y);
void testGiveSpread();
void testStartWave(int w);
void testHold();
int testShots();
void testShoot(int x, int y, int dx, int dy);
void testPickup(int type, int x, int y);
int testPhase();
}  // namespace arena

using namespace arena;
enum { E_CHASER = 1, E_SHOOTER, E_SPLITTER, E_BIG };

/* a quiet arena: no enemies, no spawns, the player at (5,9) aiming up */
static const GameDef& quiet() {
  const GameDef& g = gameNamed("ARENA");
  start(g);
  run(g, 40);
  testHold();
  testSetPos(5, 9);
  testSetAim(0, -1);
  return g;
}

KC_TEST(arena_moves_8_ways_and_aims) {
  const GameDef& g = quiet();
  thumb = BTN_RIGHT;
  run(g, 400);
  thumb = 0;
  run(g, 100);
  CHECK(testX() >= 7 && testX() <= 9 && testY() == 9, "Right walks right (%d,%d)", testX(), testY());
  CHECK(testAimX() == 1 && testAimY() == 0, "and aims right");
  CHECK(gfx::get((int8_t)(testX() + 1), 9) == BR_LOW, "the aim is a BR_LOW pixel in front");
  CHECK(gfx::get((int8_t)testX(), 9) == BR_MAX, "you are BR_MAX");
  thumb = BTN_RIGHT;
  run(g, 1200);
  thumb = 0;
  CHECK(testX() == 10, "the wall stops you (%d)", testX());
  int x0 = testX(), y0 = testY();
  thumb = BTN_UP | BTN_LEFT;
  run(g, 300);
  thumb = 0;
  CHECK(testX() < x0 && testY() < y0, "two held: diagonal (%d,%d)", testX(), testY());
  CHECK(testAimX() == -1 && testAimY() == -1, "the aim is the diagonal");
  // speed: about 8 px/s
  testSetPos(1, 10);
  thumb = BTN_UP;
  run(g, 1000);
  thumb = 0;
  int dy = 10 - testY();
  CHECK(dy >= 7 && dy <= 9, "about 8 px a second (%d)", dy);
}

KC_TEST(arena_border_and_pillars_by_layout) {
  const GameDef& g = gameNamed("ARENA");
  start(g);
  run(g, 40);
  CHECK(gfx::get(0, 5) == BR_LOW && gfx::get(11, 5) == BR_LOW && gfx::get(8, 0) == BR_LOW && gfx::get(5, 11) == BR_LOW,
        "a BR_LOW border");
  CHECK(testPillar(3, 3) && gfx::get(3, 3) == BR_LOW, "wave 1 has pillars");
  for (int w = 1; w <= 12; w++) {
    testStartWave(w);
    bool any = false;
    for (int y = 1; y < 11; y++)
      for (int x = 1; x < 11; x++) any |= testPillar(x, y);
    CHECK(any, "wave %d has pillars", w);
  }
  // pillars block you
  testStartWave(1);
  testHold();
  testSetPos(2, 3);
  thumb = BTN_RIGHT;
  run(g, 600);
  thumb = 0;
  CHECK(testX() == 2, "a pillar blocks (x %d)", testX());
  // layouts: 1-3 alike, 4 different, 7 different from both
  bool a[3][100];
  int ws[3] = {1, 4, 7};
  for (int k = 0; k < 3; k++) {
    testStartWave(ws[k]);
    for (int i = 0; i < 100; i++) a[k][i] = testPillar(1 + i % 10, 1 + i / 10);
  }
  testStartWave(3);
  bool same13 = true;
  for (int i = 0; i < 100; i++) same13 &= a[0][i] == testPillar(1 + i % 10, 1 + i / 10);
  CHECK(same13, "waves 1-3 share a layout");
  CHECK(memcmp(a[0], a[1], 100) != 0 && memcmp(a[1], a[2], 100) != 0, "every 3 waves a new layout");
}

KC_TEST(arena_a_fires_along_the_aim_with_a_cooldown) {
  const GameDef& g = quiet();
  tap(g, BTN_A, 60, 0);
  CHECK(testPlayerBullets() == 1 && testShots() == 1, "A fires one bullet");
  run(g, 40);
  bool seen = false;
  for (int y = 0; y < 9; y++)
    if (gfx::get(5, (int8_t)y) == BR_BRIGHT) seen = true;
  CHECK(seen, "BR_BRIGHT in front of you, along the aim (up)");
  run(g, 400);
  CHECK(testPlayerBullets() == 0, "it dies at the wall");
  // cooldown: two taps 100 ms apart fire once
  int s0 = testShots();
  tap(g, BTN_A, 40, 60);
  tap(g, BTN_A, 40, 60);
  CHECK(testShots() == s0 + 1, "a short cooldown (%d shots)", testShots() - s0);
  run(g, 400);
  // held: auto-fire at the cooldown
  s0 = testShots();
  thumb = BTN_A;
  run(g, 1100);
  thumb = 0;
  int n = testShots() - s0;
  CHECK(n >= 4 && n <= 6, "held A keeps firing (%d in 1.1 s)", n);
  // a shot hits a chaser in its path
  testClearEnemies();
  testSetPos(5, 9);
  testPlace(E_CHASER, 5, 5);
  engine::score = 0;
  tap(g, BTN_A, 60, 300);
  CHECK(testCount(E_CHASER) == 0 && engine::score == 10, "a hit chaser dies for 10 (%u)", engine::score);
}

KC_TEST(arena_held_a_locks_the_aim_so_you_can_strafe) {
  const GameDef& g = quiet();
  thumb = BTN_RIGHT;
  run(g, 100);
  thumb = BTN_RIGHT | BTN_A;
  run(g, 60);
  testSetPos(5, 9);
  testSetAim(1, 0);
  thumb = BTN_A | BTN_UP;
  run(g, 60);
  int y0 = testY();
  run(g, 500);
  CHECK(testY() < y0, "you strafe up with A held (%d)", testY());
  CHECK(testAimX() == 1 && testAimY() == 0, "the aim stays (%d,%d)", testAimX(), testAimY());
  thumb = BTN_UP;
  run(g, 100);
  thumb = 0;
  CHECK(testAimX() == 0 && testAimY() == -1, "released, the aim follows the D-pad");
}

KC_TEST(arena_dash_moves_3_is_invulnerable_and_recharges) {
  const GameDef& g = quiet();
  testSetPos(2, 9);
  CHECK(gfx::get(0, 11) == BR_HIGH, "a pip in the corner: dash ready");
  testPlace(E_CHASER, 3, 9);
  thumb = BTN_RIGHT | BTN_B;
  run(g, 40);
  thumb = BTN_RIGHT;
  CHECK(testInvulnerable(), "invulnerable during the dash");
  run(g, 100);
  thumb = 0;
  CHECK(testX() >= 5, "a dash goes 3 px (x %d)", testX());
  CHECK(testHearts() == 3, "through the enemy unhurt");
  CHECK(testDashCd() > 1200, "the cooldown starts (%d)", testDashCd());
  CHECK(gfx::get(0, 11) == BR_OFF, "the pip goes out");
  int x0 = testX();
  testClearEnemies();
  testSetAim(1, 0);
  tap(g, BTN_B, 60, 100);
  CHECK(testX() == x0, "no dash on cooldown");
  run(g, 1500);
  CHECK(testDashCd() == 0 && gfx::get(0, 11) == BR_HIGH, "ready again after 1.5 s");
  // dash along the aim when no direction is held, stopping at the wall
  testSetPos(8, 9);
  testSetAim(1, 0);
  tap(g, BTN_B, 60, 100);
  CHECK(testX() == 10, "stops at the wall (%d)", testX());
}

KC_TEST(arena_chasers_walk_toward_you) {
  const GameDef& g = quiet();
  testSetPos(9, 9);
  int e = testPlace(E_CHASER, 1, 1);
  int d0 = abs(testEnemyX(e) - 9) + abs(testEnemyY(e) - 9);
  run(g, 1500);
  int d1 = abs(testEnemyX(e) - testX()) + abs(testEnemyY(e) - testY());
  CHECK(d1 < d0 - 1, "closer (%d -> %d)", d0, d1);
  Box b = box(BR_HIGH, BR_HIGH, 1, 10);
  CHECK(b.n == 1, "chasers are BR_HIGH");
}

KC_TEST(arena_splitters_split_when_hit) {
  const GameDef& g = quiet();
  testPlace(E_SPLITTER, 5, 5);
  /* BR_BRIGHT, and once in 400 ms a twitch down to BR_LOW (a chaser is steady): seen both in half a second */
  bool bright = false, dipped = false;
  for (int i = 0; i < 25; i++) {
    run(g, 20);
    uint8_t v = gfx::get(5, 5);
    bright |= v == BR_BRIGHT;
    dipped |= v == BR_LOW;
  }
  CHECK(bright && dipped, "a splitter is BR_BRIGHT with a twitch to BR_LOW (bright %d, dipped %d)", bright, dipped);
  while (gfx::get(5, 5) != BR_BRIGHT) run(g, 20);
  engine::score = 0;
  tap(g, BTN_A, 60, 20);
  run(g, 100);
  CHECK(testCount(E_SPLITTER) == 0 && testCount(E_CHASER) == 2, "two chasers (%d)", testCount(E_CHASER));
  CHECK(engine::score == 15, "15 for the splitter (%u)", engine::score);
  // each half is worth a chaser's 10
  testSetPos(5, 9);
}

KC_TEST(arena_shooters_keep_away_and_fire) {
  const GameDef& g = quiet();
  testSetPos(5, 8);
  int e = testPlace(E_SHOOTER, 5, 6);
  run(g, 20);
  Box b = box(BR_MID, BR_MID);
  CHECK(b.n >= 1, "shooters are BR_MID");
  run(g, 2400);
  int d = abs(testEnemyX(e) - testX()) + abs(testEnemyY(e) - testY());
  CHECK(d >= 4, "it backs off (%d)", d);
  testClearEnemies();
  testSetPos(5, 9);
  e = testPlace(E_SHOOTER, 5, 4);
  bool shot = false;
  for (int t = 0; t < 6000 && !shot; t += FRAME_MS) {
    run(g, FRAME_MS);
    shot |= testEnemyShots() > 0;
  }
  CHECK(shot, "it fires");
  // two hits to kill; 20 points
  testClearEnemies();
  e = testPlace(E_SHOOTER, 5, 4);
  testSetPos(5, 9);
  engine::score = 0;
  tap(g, BTN_A, 60, 400);
  CHECK(testCount(E_SHOOTER) == 1 && testEnemyHp(e) == 1, "one hit does not kill it");
  tap(g, BTN_A, 60, 400);
  CHECK(testCount(E_SHOOTER) == 0 && engine::score == 20, "the second does, 20 points (%u)", engine::score);
}

KC_TEST(arena_enemy_shots_hurt) {
  const GameDef& g = quiet();
  testShoot(5, 5, 0, 1);
  run(g, 800);
  CHECK(testHearts() == 2, "a shot costs a heart (%d)", testHearts());
  CHECK(testEnemyShots() == 0, "the shot is spent");
}

KC_TEST(arena_the_big_one_has_hits_and_flashes) {
  const GameDef& g = quiet();
  int e = testPlace(E_BIG, 5, 3);
  run(g, 20);
  Box b = box(BR_BRIGHT, BR_BRIGHT, 1, 10);
  CHECK(b.n == 4 && b.w() == 2 && b.h() == 2, "2x2 BR_BRIGHT");
  testSetPos(5, 9);
  engine::score = 0;
  bool flash = false;
  for (int i = 0; i < 7; i++) {
    tap(g, BTN_A, 40, 0);
    for (int f = 0; f < 12; f++) {
      run(g, FRAME_MS);
      if (box(BR_MAX, BR_MAX, 0, 6).n > 0) flash = true;
    }
    testSetPos(5, 9);
    testSetAim(0, -1);
  }
  CHECK(flash, "it flashes when hit");
  CHECK(testCount(E_BIG) == 1 && testEnemyHp(e) == 1, "7 hits leave it alive (hp %d)", testEnemyHp(e));
  tap(g, BTN_A, 40, 300);
  CHECK(testCount(E_BIG) == 0 && engine::score == 100, "dead on the eighth: 100 (%u)", engine::score);
  // wave 5 brings one
  testStartWave(5);
  bool seen = false;
  for (int t = 0; t < 4000 && !seen; t += FRAME_MS) {
    run(g, FRAME_MS);
    seen = testCount(E_BIG) == 1;
  }
  CHECK(seen, "wave 5 has a big one");
  testStartWave(4);
  CHECK(testQueued() > 0, "wave 4 starts with its queue");
}

KC_TEST(arena_enemies_spawn_at_the_edges_with_a_warning) {
  const GameDef& g = gameNamed("ARENA");
  start(g);
  run(g, 40);
  bool warned = false;
  for (int t = 0; t < 5000 && !warned; t += FRAME_MS) {
    run(g, FRAME_MS);
    for (int i = 0; i < 14; i++)
      if (testEnemyType(i) && !testEnemyActive(i)) {
        int x = testEnemyX(i), y = testEnemyY(i);
        CHECK(x == 1 || x == 10 || y == 1 || y == 10, "spawns at an edge (%d,%d)", x, y);
        warned = true;
        // it blinks, then it is solid
        int lo = 9, hi = 0;
        for (int f = 0; f < 10; f++) {
          int v = gfx::get((int8_t)x, (int8_t)y);
          if (v < lo) lo = v;
          if (v > hi) hi = v;
          run(g, FRAME_MS);
        }
        CHECK(lo < hi, "the warning blinks");
        break;
      }
  }
  CHECK(warned, "a warning shows");
  run(g, 800);
  bool active = false;
  for (int i = 0; i < 14; i++) active |= testEnemyType(i) && testEnemyActive(i);
  CHECK(active, "then it is in play");
}

KC_TEST(arena_hits_cost_hearts_and_the_last_loses) {
  const GameDef& g = quiet();
  testSetPos(5, 5);
  testPlace(E_CHASER, 5, 5);
  run(g, 40);
  CHECK(testHearts() == 2, "contact costs a heart");
  CHECK(testInvulnerable(), "then you are invulnerable");
  CHECK(gfx::get(4, 0) >= BR_HIGH && gfx::get(5, 0) >= BR_HIGH && gfx::get(6, 0) == BR_LOW, "pips show the two hearts left");
  bool on = false, off = false;
  for (int f = 0; f < 30; f++) {
    run(g, FRAME_MS);
    (gfx::get(5, 5) == BR_MAX ? on : off) = true;
  }
  CHECK(on && off, "you blink");
  CHECK(testHearts() == 2, "no second hit inside the second");
  testClearEnemies();
  run(g, 1200);
  testSetHearts(1);
  testPlace(E_CHASER, testX(), testY());
  CHECK(run(g, 100) == GAME_LOSE, "no hearts left loses");
}

KC_TEST(arena_pickups_heal_and_spread) {
  const GameDef& g = quiet();
  testSetHearts(2);
  testPickup(1, 5, 8);
  run(g, 20);
  Box b = box(BR_BRIGHT, BR_BRIGHT);
  CHECK(b.n == 1, "a heart pickup is BR_BRIGHT");
  thumb = BTN_UP;
  run(g, 100);
  thumb = 0;
  CHECK(testHearts() == 3, "the heart heals");
  testPickup(2, 5, 7);
  thumb = BTN_UP;
  run(g, 140);
  thumb = 0;
  CHECK(testSpread(), "the spread shot");
  testSetPos(5, 9);
  testSetAim(0, -1);
  tap(g, BTN_A, 40, 0);
  CHECK(testPlayerBullets() == 3, "3 bullets (%d)", testPlayerBullets());
  run(g, 8100);
  CHECK(!testSpread(), "it wears off after 8 s");
}

KC_TEST(arena_wave_clear_pays_and_the_next_is_bigger) {
  const GameDef& g = quiet();
  testStartWave(2);
  testClearEnemies();
  testSetPos(5, 9);
  testSetAim(0, -1);
  engine::score = 0;
  testPlace(E_CHASER, 5, 5);
  tap(g, BTN_A, 60, 100);
  CHECK(engine::score == 10 + 50 * 2, "kill 10 + wave clear 50 x 2 (%u)", engine::score);
  CHECK(testPhase() == 2, "clear jingle");
  run(g, 2000);
  CHECK(testWave() == 3, "wave 3 follows");
  CHECK(testQueued() > 0, "with its enemies");
}

KC_TEST(arena_waves_grow) {
  const GameDef& g = gameNamed("ARENA");
  start(g);
  int q[8];
  for (int w = 1; w <= 7; w++) {
    testStartWave(w);
    q[w] = testQueued();
  }
  CHECK(q[3] > q[1] && q[7] > q[3], "more enemies each wave (%d,%d,%d)", q[1], q[3], q[7]);
}

/* ---- a bot ---- */
static uint8_t dirBtn(int dx, int dy) {
  uint8_t b = 0;
  if (dx > 0) b |= BTN_RIGHT;
  if (dx < 0) b |= BTN_LEFT;
  if (dy > 0) b |= BTN_DOWN;
  if (dy < 0) b |= BTN_UP;
  return b;
}

KC_TEST(arena_a_bot_clears_the_first_waves) {
  const GameDef& g = gameNamed("ARENA");
  start(g);
  uint8_t r = GAME_ON;
  int fireLatch = 0;
  uint32_t t;
  for (t = 0; t < 150000 && r == GAME_ON && testWave() < 4; t += FRAME_MS) {
    int px = testX(), py = testY(), best = -1, bd = 99;
    for (int i = 0; i < 14; i++)
      if (testEnemyType(i) && testEnemyActive(i)) {
        int d = abs(testEnemyX(i) - px) + abs(testEnemyY(i) - py);
        if (d < bd) { bd = d; best = i; }
      }
    uint8_t b = 0;
    if (best >= 0) {
      int dx = testEnemyX(best) - px, dy = testEnemyY(best) - py;
      if (testEnemyType(best) == E_BIG) { dx += 0; }
      int ax = abs(dx), ay = abs(dy);
      if (ax == 0 || ay == 0 || ax == ay) {
        b = dirBtn(dx > 0 ? 1 : dx < 0 ? -1 : 0, dy > 0 ? 1 : dy < 0 ? -1 : 0);
        if (bd > 2) b &= ~0;  // aim
        if (fireLatch == 0) fireLatch = 1;
        b |= BTN_A;
        // do not walk into it: step back from a close chaser
        if (bd <= 2) b = dirBtn(dx > 0 ? -1 : dx < 0 ? 1 : 0, dy > 0 ? -1 : dy < 0 ? 1 : 0);
      } else if (ax < ay) {
        // line up on its column
        b = dirBtn(dx > 0 ? 1 : -1, 0);
        if (bd <= 2) b = dirBtn(0, dy > 0 ? -1 : 1);
      } else {
        b = dirBtn(0, dy > 0 ? 1 : -1);
        if (bd <= 2) b = dirBtn(dx > 0 ? -1 : 1, 0);
      }
      if (bd <= 2 && testDashCd() == 0) b |= BTN_B;
    } else {
      b = dirBtn(5 - px > 0 ? 1 : 5 - px < 0 ? -1 : 0, 5 - py > 0 ? 1 : 5 - py < 0 ? -1 : 0);
      if (b == 0 && fireLatch) fireLatch = 0;
    }
    // alternate A off for a frame now and then so the aim can follow
    if ((t / FRAME_MS) % 7 == 0) b &= ~BTN_A;
    // never B with A (the exit)
    if (b & BTN_B) b &= ~BTN_A;
    thumb = b;
    r = run(g, FRAME_MS);
  }
  thumb = 0;
  CHECK(r == GAME_ON, "the bot survives the first waves (%d, wave %d, %u s)", r, testWave(), (unsigned)(t / 1000));
  CHECK(testWave() >= 4, "three waves cleared (wave %d)", testWave());
  CHECK(engine::score >= 3 * 50 + 4 * 10, "the score counts (%u)", engine::score);
}
