/*
 * test_game_leap.cpp — LEAP: walking and running, the jump (held, tapped,
 * coyote time, buffer), walls and ceilings, bonus stones, bricks, stomps
 * and side hits, the power-up and sparks, pits, spikes and checkpoints,
 * losing, moving platforms, and every level's completability (a search over
 * the map with a jump model that the real physics is measured against).
 */
#include <vector>

#include "tests.h"

namespace leap {
int testLevel();
int testWidth(int l);
int testMode();
int testLives();
int32_t testX();
int32_t testY();
int testVx();
int testVy();
bool testGrounded();
bool testPowered();
bool testSeed();
bool testCheckpoint();
int testSparks();
int testTimeLeft();
int testEnemies();
int testEnemyCount(int l);
int testEnemyType(int i);
int testEnemyX(int i);
int testEnemyY(int i);
char testRaw(int l, int x, int y);
bool testRowsFit(int l);
char testTile(int x, int y);
void testLoad(int l);
void testTeleport(int tx, int ty);
void testSetX(int32_t px);
void testSetCam(int c);
void testSetPowered(bool p);
void testSetLives(int n);
void testSetInvul(int n);
void testClearEnemies();
void testPlaceEnemy(int type, int tx, int ty, int dir);
void testSparkPos(int i, int32_t* x, int32_t* y);
int testPlatCount();
int testPlatKind(int i);
int testPlatX(int i);
int testPlatY(int i);
int testPlatRange(int i);
int32_t testPlatPos(int i);
void testGiveCheckpoint();
int testCpX();
int testCpY();
int testStartX();
int testStartY();
}  // namespace leap

using namespace leap;

enum { M_PLAY, M_DYING, M_CLEAR, M_TITLE };
enum { E_WALK = 1, E_HOP, E_SPIKY };
#define FR 20  // one frame

static const GameDef& begin(int level = 0) {
  const GameDef& g = gameNamed("LEAP");
  start(g);
  if (level) testLoad(level);
  run(g, FR);
  testClearEnemies();
  return g;
}
static uint8_t frames(const GameDef& g, int n) {
  uint8_t r = GAME_ON;
  for (int i = 0; i < n && r == GAME_ON; i++) r = run(g, FR);
  return r;
}
/* settle on the floor at a cell */
static void stand(const GameDef& g, int tx, int ty) {
  thumb = 0;
  testTeleport(tx, ty);
  frames(g, 12);
}
static int32_t T(int tiles) { return (int32_t)tiles << 8; }

KC_TEST(leap_walk_speeds_up_to_a_run) {
  const GameDef& g = begin();
  stand(g, 3, 8);
  CHECK(testGrounded() && testVx() == 0, "stands still");
  Box b = box(BR_MAX, BR_MAX);
  CHECK(b.n == 2 && b.w() == 1 && b.h() == 2, "the player is 1 x 2 at BR_MAX (%d px)", b.n);
  thumb = BTN_RIGHT;
  int32_t x0 = testX();
  frames(g, 3);
  CHECK(testVx() > 0 && testVx() < 36, "accelerates, not instantly (%d)", testVx());
  frames(g, 12);
  CHECK(testVx() == 36, "walk speed after 0.3 s: %d", testVx());
  frames(g, 10);  // 0.5 s held
  CHECK(testVx() == 36, "still walking at 0.4 s");
  frames(g, 20);
  CHECK(testVx() == 62, "run speed after 0.5 s held: %d", testVx());
  int32_t x1 = testX();
  CHECK(x1 > x0 + T(5), "moved on (%d px)", (int)((x1 - x0) >> 8));
  thumb = 0;
  frames(g, 3);
  CHECK(testVx() > 0, "friction, not a stop (%d)", testVx());
  frames(g, 15);
  CHECK(testVx() == 0, "stops");
  /* turning round is quicker than stopping */
  thumb = BTN_LEFT;
  frames(g, 4);
  CHECK(testVx() < 0, "turns (%d)", testVx());
}

KC_TEST(leap_view_follows_and_scrolls_back) {
  const GameDef& g = begin();
  stand(g, 46, 8);
  thumb = BTN_RIGHT;
  frames(g, 80);
  Box b = box(BR_MAX, BR_MAX);
  CHECK(b.x0 >= 3 && b.x0 <= 5, "the player stays on columns 3-5 while running right (%d)", b.x0);
  int32_t xr = testX();
  CHECK(xr > T(55), "ran on (%d)", (int)(xr >> 8));
  thumb = BTN_LEFT;
  frames(g, 40);
  thumb = 0;
  frames(g, 20);
  b = box(BR_MAX, BR_MAX);
  CHECK(b.x0 >= 3 && b.x0 <= 5, "and back left (%d)", b.x0);
  CHECK(testX() < xr - T(5), "the view scrolls back");
  /* clamped at the level's start */
  stand(g, 8, 8);
  thumb = BTN_LEFT;
  frames(g, 100);
  thumb = 0;
  frames(g, 10);
  b = box(BR_MAX, BR_MAX);
  CHECK(b.x0 <= 1 && testX() >= -32, "the start of the level is a wall (col %d, x %d)", b.x0, (int)testX());
}

/* Going right the camera leads to column 3 and from there moves in the frame the player
   does: the player's column only ever comes down (5, 4, 3), never back up. The first lead
   (2026-11-22) stepped the camera 4 frames after each of the player's steps: at a run the
   player went 3, 4, 3, 4 every 40-60 ms, and two players showed. */
KC_TEST(leap_running_right_the_player_holds_one_column) {
  const GameDef& g = begin();
  for (int c = 3; c <= 5; c++) {
    stand(g, 46, 8);
    testSetCam(46 - c);
    run(g, FR);
    Box b = box(BR_MAX, BR_MAX);
    CHECK(b.x0 == c, "starts on column %d (%d)", c, b.x0);
    thumb = BTN_RIGHT;
    int prev = b.x0, ups = 0, firstAt3 = -1;
    for (int f = 0; f < 80; f++) {
      run(g, FR);
      b = box(BR_MAX, BR_MAX);
      if (b.x0 > prev) ups++;
      if (b.x0 == 3 && firstAt3 < 0) firstAt3 = f;
      prev = b.x0;
    }
    thumb = 0;
    CHECK(ups == 0, "from column %d the player never steps back right on the screen (%d times)", c, ups);
    CHECK(prev == 3 && firstAt3 >= 0 && firstAt3 <= 12, "and is led to column 3 (at frame %d, ends on %d)",
          firstAt3, prev);
    CHECK(testX() > T(46 + 8), "while it runs on (%d)", (int)(testX() >> 8));
  }
}

/* the highest the body gets over one jump, in 1/256 px above its start */
static int jumpRise(const GameDef& g, int holdMs, int cell = 5) {
  stand(g, cell, 8);
  int32_t y0 = testY(), top = y0;
  thumb = BTN_A;
  for (int f = 0; f < 70; f++) {
    if (f * FR >= holdMs) thumb = 0;
    run(g, FR);
    if (testY() < top) top = testY();
  }
  thumb = 0;
  return (int)(y0 - top);
}

KC_TEST(leap_held_jump_goes_higher_than_a_tap) {
  const GameDef& g = begin();
  int tap = jumpRise(g, 60), hold = jumpRise(g, 800);
  CHECK(tap >= 340 && tap <= 700, "a tap rises 1.3-2.7 px (%d/256)", tap);
  CHECK(hold >= 1000 && hold <= 1250, "a held jump rises about 4.4 px (%d/256)", hold);
  CHECK(hold > tap + 400, "the longer A is held the higher (%d vs %d)", hold, tap);
  int mid = jumpRise(g, 200);
  CHECK(mid > tap && mid < hold, "in between (%d)", mid);
  /* a tap clears one block, not two */
  CHECK(tap > 256 + 40, "a tap clears a one-tile step");
}

KC_TEST(leap_coyote_time_and_jump_buffer) {
  const GameDef& g = begin();
  /* walk off the ledge at the pit (cols 20-22), then press A early or late */
  for (int late = 0; late <= 6; late++) {
    stand(g, 17, 8);
    thumb = BTN_RIGHT;
    int guard = 0;
    while (testGrounded() && guard++ < 100) run(g, FR);
    CHECK(!testGrounded(), "walked off the edge");
    frames(g, late);  // late frames in the air
    thumb = BTN_RIGHT | BTN_A;
    frames(g, 2);  // the press registers and the jump is read
    int vy = testVy();
    thumb = 0;
    if (late <= 2) CHECK(vy < 0, "A %d frames after leaving the ledge still jumps (vy %d)", late, vy);
    if (late >= 4) CHECK(vy > 0, "A %d frames (80+ ms) after leaving does not (vy %d)", late, vy);
  }
  /* the buffer: A pressed while still falling, shortly before landing */
  stand(g, 6, 8);
  testTeleport(6, 5);
  int landFrame = 0;
  while (!testGrounded() && landFrame < 100) {
    run(g, FR);
    landFrame++;
  }
  CHECK(landFrame > 8 && landFrame < 40, "a 3-tile drop takes %d frames", landFrame);
  for (int k = 1; k <= 12; k++) {
    stand(g, 6, 8);
    testTeleport(6, 5);
    frames(g, landFrame - k - 1);
    thumb = BTN_A;  // seen one frame later
    frames(g, k + 1 + 3);
    bool up = testY() < T(8) - 100 || !testGrounded();
    if (k <= 3) CHECK(up, "A pressed %d frames before landing is remembered (y %d)", k, (int)testY());
    if (k >= 8) CHECK(!up, "A pressed %d frames (160+ ms) before landing is not (y %d)", k, (int)testY());
    thumb = 0;
  }
}

KC_TEST(leap_walls_and_ceilings_block_without_tunnelling) {
  const GameDef& g = begin();
  /* at running speed into the stairs (col 63, a one-tile step) */
  stand(g, 55, 8);
  thumb = BTN_RIGHT;
  int32_t maxX = 0;
  for (int f = 0; f < 200; f++) {
    run(g, FR);
    if (testX() > maxX) maxX = testX();
  }
  CHECK(maxX <= T(63) - 224, "stopped at the wall, never inside it (%d)", (int)maxX);
  CHECK(testX() >= T(63) - 224 - 4, "and right against it (%d)", (int)testX());
  CHECK(testVx() == 0, "no speed left");
  /* the level's left edge */
  stand(g, 2, 8);
  thumb = BTN_LEFT;
  int32_t minX = 0;
  for (int f = 0; f < 150; f++) {
    run(g, FR);
    if (testX() < minX) minX = testX();
  }
  CHECK(minX >= -32, "the left edge is a wall (%d)", (int)minX);
  thumb = 0;
  /* a fast fall lands on the floor, not through it */
  stand(g, 5, 8);
  testTeleport(5, 0);
  int32_t maxY = 0;
  for (int f = 0; f < 60; f++) {
    run(g, FR);
    if (testY() > maxY) maxY = testY();
  }
  CHECK(maxY == T(8) && testGrounded(), "lands exactly on the floor (%d)", (int)maxY);
  CHECK(testVy() <= 7, "grounded, no downward speed kept");
  /* the cave ceiling of level 2 (its underside is row 4) */
  begin(1);
  stand(g, 40, 8);
  thumb = BTN_A;
  int32_t minY = T(8);
  for (int f = 0; f < 40; f++) {
    run(g, FR);
    if (testY() < minY) minY = testY();
  }
  thumb = 0;
  CHECK(minY == T(4), "the ceiling stops the rise at row 4 (%d)", (int)minY);
  frames(g, 40);
  CHECK(testGrounded() && testY() == T(8), "and you drop back");
}

KC_TEST(leap_jumps_up_through_a_one_pixel_hole) {
  /* level 1's start: a bonus stone at column 14 and a brick at 16 on row 6, a hole at 15, which
     couldn't be jumped through until 2026-11-21. Drawn under the hole from anywhere in the column, the jump
     goes through it. */
  const GameDef& g = begin();
  CHECK(testRaw(0, 14, 6) == '?' && testRaw(0, 15, 6) == '.' && testRaw(0, 16, 6) == 'B', "the hole at (15,6)");
  for (int32_t off : {-120, -60, 0, 60, 120}) {
    stand(g, 15, 8);
    testSetX(T(15) + off);
    run(g, FR);
    CHECK(((testX() + 128) >> 8) == 15, "drawn in column 15 (offset %d)", (int)off);
    thumb = BTN_A;
    int32_t minY = T(8);
    for (int f = 0; f < 40; f++) {
      run(g, FR);
      if (testY() < minY) minY = testY();
    }
    thumb = 0;
    CHECK(minY < T(6), "offset %d: up through the hole, above row 6 (top at %.2f)", (int)off, minY / 256.0);
    frames(g, 60);
  }
  /* and from under the bonus stone it is still bumped */
  stand(g, 14, 8);
  int32_t minY = T(8);
  thumb = BTN_A;
  for (int f = 0; f < 40; f++) {
    run(g, FR);
    if (testY() < minY) minY = testY();
  }
  thumb = 0;
  CHECK(minY == T(7), "under the stone the rise stops below it (%.2f)", minY / 256.0);
}

KC_TEST(leap_bonus_stone_gives_a_coin_from_below) {
  const GameDef& g = begin();
  stand(g, 14, 8);
  CHECK(testTile(14, 6) == '?', "a bonus stone at (14,6)");
  uint16_t s0 = engine::score;
  thumb = BTN_A;
  frames(g, 12);
  thumb = 0;
  frames(g, 30);
  CHECK(engine::score == s0 + 10, "a coin pops out: +10 (%d)", engine::score - s0);
  CHECK(testTile(14, 6) == 'u', "the stone is used up");
  stand(g, 14, 8);
  thumb = BTN_A;
  frames(g, 12);
  thumb = 0;
  frames(g, 30);
  CHECK(engine::score == s0 + 10, "a used stone gives nothing more");
  /* a coin in the open: touch it */
  stand(g, 8, 8);
  uint16_t s1 = engine::score;
  CHECK(testTile(9, 8) == 'c', "a coin at (9,8)");
  thumb = BTN_RIGHT;
  frames(g, 20);
  thumb = 0;
  CHECK(engine::score >= s1 + 10 && testTile(9, 8) == '.', "walking through a coin takes it (+%d)", engine::score - s1);
}

KC_TEST(leap_seed_power_up_and_bricks) {
  const GameDef& g = begin();
  /* the brick at (16,6) holds against a small body */
  stand(g, 16, 8);
  thumb = BTN_A;
  frames(g, 12);
  thumb = 0;
  frames(g, 30);
  CHECK(testTile(16, 6) == 'B', "a brick doesn't break unpowered");
  /* the seed stone at (17,6) */
  stand(g, 17, 8);
  CHECK(!testPowered() && !testSeed(), "no power yet");
  thumb = BTN_A;
  frames(g, 12);
  thumb = 0;
  frames(g, 10);
  CHECK(testSeed() && testTile(17, 6) == 'u', "the stone releases a seed");
  Box seed = box(BR_BRIGHT, BR_MAX, 5, 5);
  CHECK(seed.n >= 1, "the seed is drawn above the stone");
  testTeleport(17, 3);  // fall onto the stone, through the seed
  frames(g, 25);
  CHECK(testPowered() && !testSeed(), "touching the seed gives the power-up");
  Box hat = box(BR_MID, BR_MAX, 0, 11);
  CHECK(hat.n >= 3, "powered shows a third pixel (%d lit)", hat.n);
  /* powered, the brick breaks */
  uint16_t s0 = engine::score;
  stand(g, 16, 8);
  thumb = BTN_A;
  frames(g, 12);
  thumb = 0;
  frames(g, 30);
  CHECK(testTile(16, 6) == '.' && engine::score == s0 + 5, "powered, the brick breaks (+%d)", engine::score - s0);
  /* a second seed stone gives only a coin while powered */
  stand(g, 92, 8);
  uint16_t s1 = engine::score;
  thumb = BTN_A;
  frames(g, 12);
  thumb = 0;
  frames(g, 10);
  CHECK(!testSeed() && engine::score == s1 + 10, "powered already: a coin instead (+%d)", engine::score - s1);
}

KC_TEST(leap_stomp_defeats_a_walker_and_a_side_hit_hurts) {
  const GameDef& g = begin();
  stand(g, 28, 8);
  testPlaceEnemy(E_WALK, 30, 9, 0);
  CHECK(testEnemies() == 1, "one walker");
  uint16_t s0 = engine::score;
  testTeleport(30, 5);
  frames(g, 30);
  CHECK(testEnemies() == 0 && engine::score == s0 + 50, "stomped: +50 (%d)", engine::score - s0);
  CHECK(testLives() == 3 && testMode() == M_PLAY, "the stomp is safe");
  /* a bounce: the player went back up */
  testTeleport(30, 5);
  testPlaceEnemy(E_WALK, 30, 9, 0);
  int guard = 0;
  while (testEnemies() && guard++ < 60) run(g, FR);
  CHECK(testVy() < 0, "bounces off the stomp (vy %d)", testVy());
  int32_t low = testY();
  frames(g, 4);
  CHECK(testY() < low, "and goes back up");
  /* a side hit: no power-up, a life */
  stand(g, 28, 8);
  testPlaceEnemy(E_WALK, 31, 9, 0);
  thumb = BTN_RIGHT;
  frames(g, 20);
  thumb = 0;
  CHECK(testMode() == M_DYING && testLives() == 2, "a side hit without the power-up costs a life (mode %d, lives %d)",
        testMode(), testLives());
  frames(g, 70);
  CHECK(testMode() == M_PLAY && testX() == T(testStartX()), "and you restart (x %d)", (int)(testX() >> 8));
  /* powered: it costs the power-up and the blink protects you */
  begin();
  stand(g, 28, 8);
  testSetPowered(true);
  testPlaceEnemy(E_WALK, 31, 9, 0);
  thumb = BTN_RIGHT;
  frames(g, 20);
  CHECK(testMode() == M_PLAY && testLives() == 3 && !testPowered(), "powered: the hit takes the power-up only");
  frames(g, 20);
  CHECK(testMode() == M_PLAY && testLives() == 3, "and you walk through it while it blinks");
  thumb = 0;
  /* a spiky one cannot be stomped */
  begin();
  stand(g, 28, 8);
  testPlaceEnemy(E_SPIKY, 30, 9, 0);
  testTeleport(30, 5);
  frames(g, 30);
  CHECK(testEnemies() == 1 && testMode() == M_DYING, "landing on a spiky one hurts and does not defeat it");
}

KC_TEST(leap_sparks_defeat_enemies) {
  const GameDef& g = begin();
  stand(g, 46, 8);
  tap(g, BTN_B, 60, 100);
  CHECK(testSparks() == 0, "B does nothing without the power-up");
  testSetPowered(true);
  testPlaceEnemy(E_WALK, 52, 9, 0);
  uint16_t s0 = engine::score;
  tap(g, BTN_B, 60, 20);
  CHECK(testSparks() == 1, "B throws a spark");
  /* it keeps to the ground: never above the player's head, never through the floor */
  int32_t minY = 99999, maxY = 0;
  for (int f = 0; f < 30 && testSparks(); f++) {
    run(g, FR);
    int32_t sx, sy;
    testSparkPos(0, &sx, &sy);
    if (testSparks() == 0) break;
    if (sy < minY) minY = sy;
    if (sy > maxY) maxY = sy;
  }
  CHECK(testEnemies() == 0 && engine::score == s0 + 50, "the spark defeated the walker: +50 (%d)", engine::score - s0);
  CHECK(testSparks() == 0, "and is spent");
  CHECK(minY > T(7) && maxY < T(10), "the spark skims along the ground (%d..%d)", (int)minY, (int)maxY);
  /* at most 2 on screen, and a cooldown */
  stand(g, 46, 8);
  thumb = BTN_B;
  run(g, FR);
  thumb = 0;
  run(g, FR);
  thumb = BTN_B;
  run(g, FR);
  thumb = 0;
  run(g, FR);
  CHECK(testSparks() == 1, "the cooldown holds a second throw back (%d)", testSparks());
  frames(g, 4);
  tap(g, BTN_B, 60, 20);
  CHECK(testSparks() == 2, "two sparks fly at once (%d)", testSparks());
  frames(g, 3);
  tap(g, BTN_B, 60, 200);
  CHECK(testSparks() <= 2, "never more than 2 (%d)", testSparks());
  /* a wall stops it */
  stand(g, 55, 8);
  testSetPowered(true);
  tap(g, BTN_B, 60, 20);
  CHECK(testSparks() == 1, "thrown at a wall");
  frames(g, 60);
  CHECK(testSparks() == 0, "a spark dies at a wall or after a while");
}

KC_TEST(leap_enemies_pace_hop_and_spike) {
  const GameDef& g = begin();
  /* the floor of cols 45-62 (a pit before it, the stairs after): a walker turns at both ends */
  stand(g, 54, 8);
  testSetInvul(255);
  testPlaceEnemy(E_WALK, 50, 9, 1);
  int lo = 99, hi = 0;
  for (int f = 0; f < 800; f++) {
    run(g, FR);
    if (f % 50 == 0) testSetInvul(255);
    if (testEnemies() == 0) break;
    int x = testEnemyX(0);
    if (x < lo) lo = x;
    if (x > hi) hi = x;
  }
  CHECK(testEnemies() == 1 || testMode() != M_PLAY, "still alive and about");
  CHECK(lo >= 45 && hi <= 62, "the walker turns at the edges (%d..%d)", lo, hi);
  CHECK(hi - lo >= 12, "and paces far (%d..%d)", lo, hi);
  /* a hopper jumps */
  begin();
  stand(g, 28, 8);
  testSetInvul(255);
  testPlaceEnemy(E_HOP, 31, 9, 0);
  int minY = 9, hops = 0;
  bool wasUp = false;
  for (int f = 0; f < 200; f++) {
    run(g, FR);
    int y = testEnemyY(0);
    if (y < minY) minY = y;
    bool up = y < 9;
    if (up && !wasUp) hops++;
    wasUp = up;
  }
  CHECK(minY <= 7 && hops >= 2, "a hopper jumps periodically (%d hops, up to row %d)", hops, minY);
}

KC_TEST(leap_pits_spikes_and_checkpoints) {
  const GameDef& g = begin();
  /* a pit kills */
  stand(g, 18, 8);
  thumb = BTN_RIGHT;
  frames(g, 50);
  thumb = 0;
  CHECK(testMode() == M_DYING && testLives() == 2, "the pit costs a life (mode %d lives %d)", testMode(), testLives());
  frames(g, 70);
  CHECK(testMode() == M_PLAY && testX() == T(testStartX()), "restart at the start without a checkpoint");
  testClearEnemies();
  /* spikes kill */
  stand(g, 82, 8);
  thumb = BTN_RIGHT;
  frames(g, 30);
  thumb = 0;
  CHECK(testMode() == M_DYING && testLives() == 1, "the spikes cost a life (mode %d lives %d)", testMode(), testLives());
  frames(g, 70);
  testClearEnemies();
  /* ...but a jump clears them */
  testSetLives(3);
  stand(g, 80, 8);
  thumb = BTN_RIGHT;
  for (int f = 0; f < 80; f++) {
    if (testX() + 32 >= T(83) - 20 && testX() < T(85)) thumb = BTN_RIGHT | BTN_A;
    else thumb = BTN_RIGHT;
    run(g, FR);
  }
  thumb = 0;
  CHECK(testMode() == M_PLAY && testLives() == 3 && testX() > T(87), "a jump clears the spikes (x %d)", (int)(testX() >> 8));
  /* the checkpoint is reached by passing it, and is where you come back */
  begin();
  CHECK(!testCheckpoint(), "not yet reached");
  stand(g, 72, 8);
  thumb = BTN_RIGHT;
  frames(g, 40);
  thumb = 0;
  CHECK(testCheckpoint(), "passing the marker sets the checkpoint");
  stand(g, 96, 8);
  thumb = BTN_RIGHT;
  frames(g, 40);
  thumb = 0;
  CHECK(testMode() == M_DYING, "into the second pit");
  frames(g, 70);
  CHECK(testMode() == M_PLAY && testX() == T(testCpX()) && testLives() == 2,
        "back at the checkpoint (x %d, lives %d)", (int)(testX() >> 8), testLives());
  CHECK(testEnemies() > 0, "enemies are back");
}

KC_TEST(leap_losing_all_lives_loses) {
  const GameDef& g = begin();
  stand(g, 18, 8);
  testSetLives(1);
  thumb = BTN_RIGHT;
  uint8_t r = run(g, 4000);
  thumb = 0;
  CHECK(r == GAME_LOSE, "out of lives: GAME_LOSE (%d)", r);
  /* the round starts again with 3 lives */
  const GameDef& g2 = begin();
  CHECK(testLives() == 3 && testLevel() == 0 && engine::score == 0, "a fresh round");
  (void)g2;
}

KC_TEST(leap_platforms_carry_you) {
  const GameDef& g = begin();
  CHECK(testPlatCount() == 1 && testPlatKind(0) == 0, "level 1 has one horizontal platform");
  int px0 = testPlatX(0), py0 = testPlatY(0);
  stand(g, px0 + 1, 3);
  testTeleport(px0 + 1, py0 - 2);
  frames(g, 5);
  CHECK(testGrounded() && testY() == T(py0) - 512, "lands on the platform (%d)", (int)testY());
  int32_t d0 = testX() - testPlatPos(0);
  int32_t xa = testX();
  frames(g, 40);
  CHECK(testGrounded(), "still on it");
  CHECK(testX() != xa, "carried along");
  int32_t d1 = testX() - testPlatPos(0);
  CHECK(d1 - d0 < 16 && d0 - d1 < 16, "it moves with the platform (%d vs %d)", (int)d0, (int)d1);
  /* it comes back and carries you the other way */
  frames(g, 150);
  CHECK(testGrounded(), "and back again");
  /* vertical platform in level 2 */
  begin(1);
  int vi = -1;
  for (int i = 0; i < testPlatCount(); i++)
    if (testPlatKind(i) == 1) vi = i;
  CHECK(vi >= 0, "level 2 has a vertical platform");
  testTeleport(testPlatX(vi) + 1, 3);
  frames(g, 30);
  CHECK(testGrounded(), "lands on the lift");
  int32_t hiY = testY(), loY = testY();
  bool always = true;
  for (int f = 0; f < 200; f++) {
    run(g, FR);
    always = always && testGrounded();
    if (testY() < hiY) hiY = testY();
    if (testY() > loY) loY = testY();
  }
  CHECK(always, "it stays under your feet while it moves");
  CHECK(loY - hiY >= 2 * 256, "the lift carries you %d px", (int)((loY - hiY) >> 8));
}

KC_TEST(leap_clearing_levels_scores_and_wins) {
  const GameDef& g = begin();
  stand(g, 138, 8);
  uint16_t s0 = engine::score;
  int tl = testTimeLeft();
  thumb = BTN_RIGHT;
  frames(g, 60);
  thumb = 0;
  CHECK(testMode() == M_CLEAR, "touching the flag clears the level");
  int gained = engine::score - s0;
  CHECK(gained >= 500 && gained <= 500 + tl / 50 * 5 + 40, "500 + a time bonus (+%d, %d s left)", gained, tl / 50);
  frames(g, 120);
  CHECK(testLevel() == 1 && testMode() == M_PLAY, "level 2 follows (%d)", testLevel());
  CHECK(testLives() == 3, "lives carry over");
  testLoad(2);
  testClearEnemies();
  engine::score = 0;
  stand(g, 172, 8);
  thumb = BTN_RIGHT;
  uint8_t r = run(g, 3000);
  thumb = 0;
  CHECK(r == GAME_WIN, "clearing level 3 wins (%d)", r);
  CHECK(engine::score >= 500, "and the score counts (%d)", engine::score);
}

static void again(const GameDef& g) {  // the next round, the saves read again as after a cell change
  save::begin(engine::numGames());
  engine::score = 0;
  thumb = 0;
  engine::claimPool(g);
  g.reset();
}
static void clearLevel(const GameDef& g, int level) {
  testLoad(level);
  testClearEnemies();
  stand(g, testWidth(level) - 8, 8);
  thumb = BTN_RIGHT;
  for (int i = 0; i < 100 && testMode() != M_CLEAR; i++) run(g, FR);
  thumb = 0;
}

KC_TEST(leap_keeps_the_level_reached) {
  const GameDef& g = begin();
  again(g);
  CHECK(testMode() == M_PLAY && testLevel() == 0, "nothing kept: level 1, at once");
  clearLevel(g, 0);
  CHECK(testMode() == M_CLEAR, "level 1's flag");
  again(g);  // left during the level's end already
  CHECK(testMode() == M_TITLE && testLevel() == 1, "level 2 is kept: the title (mode %d, level %d)", testMode(), testLevel() + 1);
  run(g, 500);
  CHECK(testMode() == M_TITLE && gfx::get(0, 11) == BR_LOW && gfx::get(2, 11) == BR_LOW && gfx::get(4, 11) == BR_OFF,
        "it waits, a dot a level");
  int32_t x = testX();
  tap(g, BTN_A);
  CHECK(testMode() == M_PLAY && testLevel() == 1 && testLives() == 3 && engine::score == 0, "A: level 2, three lives");
  CHECK(testX() == x && testTimeLeft() > 89 * 50, "from its start, all its time (%d)", testTimeLeft());

  /* a loss keeps it; a lower level cleared never lowers it */
  clearLevel(g, 1);
  again(g);
  CHECK(testLevel() == 2, "level 3 reached (%d)", testLevel() + 1);
  clearLevel(g, 0);
  again(g);
  CHECK(testLevel() == 2, "still level 3 (%d)", testLevel() + 1);

  /* B held on the title: from level 1, for good; let go early: still there */
  thumb = BTN_B;
  run(g, 1500);
  thumb = 0;
  run(g, 100);
  CHECK(testMode() == M_TITLE && testLevel() == 2, "B 1.5 s: nothing yet");
  thumb = BTN_B;
  run(g, 2100);
  thumb = 0;
  CHECK(testMode() == M_PLAY && testLevel() == 0, "B 2 s: level 1");
  again(g);
  CHECK(testMode() == M_PLAY && testLevel() == 0, "and it stays so");

  /* the last flag, and clearing the scores, forget it */
  clearLevel(g, 1);
  again(g);
  clearLevel(g, 2);
  again(g);
  CHECK(testMode() == M_PLAY && testLevel() == 0, "all three done: level 1 again");
  clearLevel(g, 0);
  save::clearScores();
  again(g);
  CHECK(testLevel() == 0, "scores cleared: level 1");
}

KC_TEST(leap_lighting_follows_the_levels) {
  const GameDef& g = begin();
  stand(g, 3, 8);
  CHECK(gfx::get(0, 10) == BR_LOW && gfx::get(0, 11) == BR_LOW, "ground is BR_LOW");
  CHECK(gfx::get(5, 10) == BR_LOW, "all of it");
  /* big areas dim: nothing but the player at BR_MAX */
  Box mx = box(BR_MAX, BR_MAX);
  CHECK(mx.n == 2, "only the player is BR_MAX (%d)", mx.n);
  stand(g, 12, 8);  // the view from column 9 (the player on screen column 3)
  int c = gfx::get(0, 8);
  CHECK(c == BR_BRIGHT || c == BR_MID, "coins are BR_BRIGHT, twinkling to BR_MID (%d)", c);
  int st = gfx::get(5, 6);
  CHECK(st == BR_MID || st == BR_BRIGHT, "a bonus stone is BR_MID, pulsing (%d)", st);
  CHECK(gfx::get(7, 6) == BR_MID, "bricks are BR_MID (%d)", gfx::get(7, 6));
  stand(g, 83, 8);
  int sp = 0;
  for (int x = 0; x < 12; x++)
    if (gfx::get((int8_t)x, 9) == BR_HIGH) sp++;
  CHECK(sp >= 2, "spikes are BR_HIGH (%d)", sp);
  testPlaceEnemy(E_WALK, 86, 7, 0);
  testPlaceEnemy(E_HOP, 87, 7, 0);
  testSetInvul(255);
  frames(g, 1);
  int walker = gfx::get(86 - 80, 7), hopper = gfx::get(87 - 80, 7);
  CHECK(walker == BR_HIGH && hopper == BR_HIGH, "walkers BR_HIGH (%d), hoppers BR_HIGH too (%d)", walker, hopper);
}

/* ------------------------------------------------------------------ *
 *  The maps                                                           *
 * ------------------------------------------------------------------ */

KC_TEST(leap_maps_are_well_formed) {
  int prevPlats = 0;
  for (int l = 0; l < 3; l++) {
    int w = testWidth(l);
    CHECK(w >= 140 && w <= 180, "level %d: %d columns", l + 1, w);
    CHECK(testRowsFit(l), "level %d: every row is exactly %d columns", l + 1, w);
    int s = 0, F = 0, k = 0, f = 0, e = testEnemyCount(l);
    for (int y = 0; y < 12; y++)
      for (int x = 0; x < w; x++) {
        char c = testRaw(l, x, y);
        CHECK(strchr(".#B?!c^kfFSwoxHV", c) != NULL, "level %d: odd tile '%c' at (%d,%d)", l + 1, c, x, y);
        s += c == 'S';
        F += c == 'F';
        f += c == 'f';
        k += c == 'k';
      }
    CHECK(s == 1 && F == 1 && f >= 5 && k == 2, "level %d: one start, one flag, one checkpoint (%d %d %d %d)", l + 1, s, F, f, k);
    CHECK(e >= 8 && e <= 18, "level %d: %d enemies", l + 1, e);
    testLoad(l);
    CHECK(testEnemies() == e, "all enemies are spawned (%d of %d)", testEnemies(), e);
    CHECK(testPlatCount() >= prevPlats, "later levels have as many platforms or more (%d)", testPlatCount());
    prevPlats = testPlatCount();
    /* the ground under the start, and the way is clear to run */
    CHECK(testRaw(l, testStartX(), testStartY() + 2) == '#', "level %d: standing on ground at the start", l + 1);
  }
}

/* ---- reachability: a search over the map with the jump's reach ---- */

namespace {
struct Reach {
  int l, w;
  std::vector<uint8_t> seen;
  bool plat[184][13];
  char at(int x, int y) const { return testRaw(l, x, y); }
  bool solid(int x, int y) const {
    if (x < 0 || x >= w) return true;
    if (y < 0 || y >= 12) return false;
    char c = at(x, y);
    return c == '#' || c == 'B' || c == '?' || c == '!';
  }
  bool stands(int x, int y) const {
    if (x < 0 || x >= w || y < 1 || y > 10) return false;
    for (int yy = y - 1; yy <= y; yy++) {
      if (solid(x, yy) || at(x, yy) == '^') return false;
    }
    return solid(x, y + 1) || plat[x][y + 1];
  }
  /* the model: the largest horizontal distance (in columns) for a rise of r
     rows (r < 0: dropping) */
  static int maxDx(int r) { return r <= 0 ? 5 : r == 3 ? 3 : 4; }
  bool clear(int a, int b, int top) const {
    for (int x = (a < b ? a : b); x <= (a < b ? b : a); x++)
      for (int y = top - 3; y < top; y++)
        if (solid(x, y)) return false;
    return true;
  }
  void run(int sx, int sy) {
    seen.assign(184 * 13, 0);
    std::vector<int> q;
    seen[sx * 13 + sy] = 1;
    q.push_back(sx * 13 + sy);
    while (!q.empty()) {
      int c = q.back();
      q.pop_back();
      int x = c / 13, y = c % 13;
      auto add = [&](int nx, int ny) {
        if (!seen[nx * 13 + ny]) {
          seen[nx * 13 + ny] = 1;
          q.push_back(nx * 13 + ny);
        }
      };
      for (int dx = -1; dx <= 1; dx += 2)
        if (stands(x + dx, y)) add(x + dx, y);
      for (int b = x - 5; b <= x + 5; b++) {
        if (b == x) continue;
        for (int y2 = 1; y2 <= 10; y2++) {
          if (!stands(b, y2)) continue;
          int r = y - y2;
          if (r > 3 || (b > x ? b - x : x - b) > maxDx(r)) continue;
          if (clear(x, b, y < y2 ? y : y2)) add(b, y2);
        }
      }
      /* riding a platform between its two ends */
      for (int i = 0; i < testPlatCount(); i++) {
        int x0 = testPlatX(i), y0 = testPlatY(i), rg = testPlatRange(i);
        int ax = x0, ay = y0, bx = testPlatKind(i) ? x0 : x0 + rg, by = testPlatKind(i) ? y0 + rg : y0;
        for (int k = 0; k < 3; k++) {
          if (x == ax + k && y == ay - 1) add(bx + k, by - 1);
          if (x == bx + k && y == by - 1) add(ax + k, ay - 1);
        }
      }
    }
  }
  bool reachesFlag() const {
    for (int y = 0; y < 12; y++)
      for (int x = 0; x < w; x++)
        if (at(x, y) == 'F')
          for (int yy = 1; yy <= 10; yy++)
            if (seen[x * 13 + yy]) return true;
    return false;
  }
};
}  // namespace

static void buildReach(Reach& R, int l) {
  testLoad(l);
  R.l = l;
  R.w = testWidth(l);
  memset(R.plat, 0, sizeof(R.plat));
  for (int i = 0; i < testPlatCount(); i++) {
    int x0 = testPlatX(i), y0 = testPlatY(i), rg = testPlatRange(i);
    for (int e = 0; e < 2; e++) {
      int ex = x0 + (testPlatKind(i) ? 0 : e * rg), ey = y0 + (testPlatKind(i) ? e * rg : 0);
      for (int k = 0; k < 3; k++) R.plat[ex + k][ey] = true;
    }
  }
}

KC_TEST(leap_every_level_is_completable) {
  for (int l = 0; l < 3; l++) {
    Reach R;
    buildReach(R, l);
    R.run(testStartX(), testStartY() + 1);
    CHECK(R.reachesFlag(), "level %d: the flag is reachable from the start", l + 1);
    int reachedCols = 0;
    for (int x = 0; x < R.w; x++)
      for (int y = 1; y <= 10; y++)
        if (R.seen[x * 13 + y]) {
          reachedCols++;
          break;
        }
    CHECK(reachedCols > R.w * 3 / 4, "level %d: most columns are reachable (%d of %d)", l + 1, reachedCols, R.w);
    /* and from the checkpoint, where a restart begins */
    R.run(testCpX(), testCpY() + 2);
    CHECK(R.reachesFlag(), "level %d: the flag is reachable from the checkpoint", l + 1);
    /* the checkpoint is reachable from the start */
    R.run(testStartX(), testStartY() + 1);
    CHECK(R.seen[testCpX() * 13 + testCpY() + 1] != 0, "level %d: the checkpoint is reachable from the start", l + 1);
  }
}

/* The search assumes: a rise of 3 rows, gaps of 4 columns at walking speed.
   Measure that the real physics does at least that. */
KC_TEST(leap_the_real_jump_covers_the_search_model) {
  const GameDef& g = begin();
  /* gap of 4 (cols 41-44) at walking speed, jumping at the last moment */
  stand(g, 37, 8);
  thumb = BTN_RIGHT;
  for (int f = 0; f < 100; f++) {
    if (testX() + 32 >= T(41) - 20 && testX() < T(41)) thumb = BTN_RIGHT | BTN_A;
    if (testX() + 32 < T(41) - 20) thumb = BTN_RIGHT;
    run(g, FR);
    if (testX() > T(41)) break;
  }
  thumb = BTN_RIGHT | BTN_A;
  frames(g, 40);
  thumb = 0;
  frames(g, 20);
  CHECK(testMode() == M_PLAY && testGrounded() && testX() > T(44), "clears a 4-wide pit at the walk (x %d, mode %d)",
        (int)(testX() >> 8), testMode());
  /* a 3-high wall (level 2, cols 63-64, rows 7-9) from two tiles back */
  begin(1);
  stand(g, 60, 8);
  thumb = BTN_RIGHT | BTN_A;
  int32_t bottomAtWall = 99999;
  for (int f = 0; f < 60; f++) {
    run(g, FR);
    if (testX() + 223 >= T(63)) {
      bottomAtWall = testY() + 512;
      break;
    }
  }
  thumb = BTN_RIGHT | BTN_A;
  frames(g, 20);
  thumb = 0;
  CHECK(bottomAtWall <= T(7) + 8, "clears a 3-high wall (feet at %d/256 when level with it)", (int)bottomAtWall);
}
