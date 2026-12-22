/*
 * test_game_life.cpp — LIFE: cursor editor, toggle, run/pause, speed,
 * gliders, and a blinker that oscillates (in the middle and across the corner).
 */
#include "tests.h"

namespace life {
bool testAlive(int8_t x, int8_t y);
int8_t testCursorX();
int8_t testCursorY();
bool testRunning();
uint8_t testSpeed();
}  // namespace life

static int lPop() {
  int n = 0;
  for (int y = 0; y < 12; y++)
    for (int x = 0; x < 12; x++) n += life::testAlive((int8_t)x, (int8_t)y);
  return n;
}

static void lClear(const GameDef& g) {
  tap(g, BTN_A, 1000, 100);  // hold A: clear the board
}

static void lGoto(const GameDef& g, int x, int y) {
  for (int i = 0; i < 24 && life::testCursorX() != x; i++) tap(g, life::testCursorX() < x ? BTN_RIGHT : BTN_LEFT, 40, 40);
  for (int i = 0; i < 24 && life::testCursorY() != y; i++) tap(g, life::testCursorY() < y ? BTN_DOWN : BTN_UP, 40, 40);
}

KC_TEST(life_cursor_moves_and_wraps) {
  const GameDef& g = gameNamed("LIFE");
  start(g);
  run(g, 100);
  int x0 = life::testCursorX(), y0 = life::testCursorY();
  tap(g, BTN_RIGHT, 60, 40);
  CHECK(life::testCursorX() == x0 + 1 && life::testCursorY() == y0, "Right moves one cell");
  tap(g, BTN_LEFT, 60, 40);
  tap(g, BTN_LEFT, 60, 40);
  CHECK(life::testCursorX() == x0 - 1, "Left moves one cell");
  tap(g, BTN_UP, 60, 40);
  CHECK(life::testCursorY() == y0 - 1, "Up moves one cell");
  tap(g, BTN_DOWN, 60, 40);
  tap(g, BTN_DOWN, 60, 40);
  CHECK(life::testCursorY() == y0 + 1, "Down moves one cell");
  /* held: repeats */
  int xs = life::testCursorX();
  tap(g, BTN_RIGHT, 900, 40);
  CHECK(life::testCursorX() - xs >= 4 || life::testCursorX() < xs, "held, the cursor repeats (%d -> %d)", xs, life::testCursorX());
  lGoto(g, 11, 0);
  tap(g, BTN_RIGHT, 60, 40);
  tap(g, BTN_UP, 60, 40);
  CHECK(life::testCursorX() == 0 && life::testCursorY() == 11, "the cursor wraps round the torus");
}

KC_TEST(life_cursor_blinks_distinct_from_cells) {
  const GameDef& g = gameNamed("LIFE");
  start(g);
  lClear(g);
  lGoto(g, 6, 6);
  bool lit = false, dark = false;
  for (int i = 0; i < 60; i++) {
    run(g, FRAME_MS);
    if (gfx::get(6, 6) == BR_MAX) lit = true; else dark = true;
  }
  CHECK(lit && dark, "the cursor blinks on a dead cell");
  tap(g, BTN_A, 60, 40);
  bool on = false, off = false;
  for (int i = 0; i < 60; i++) {
    run(g, FRAME_MS);
    if (gfx::get(6, 6) == BR_OFF) off = true; else on = true;
  }
  CHECK(on && off, "on a live cell it blinks the other way");
}

KC_TEST(life_a_held_on_fills_the_board) {
  const GameDef& g = gameNamed("LIFE");
  int least = 144, most = 0;
  for (uint32_t seed = 1; seed <= 20; seed++) {
    start(g, seed);
    thumb = BTN_A;
    run(g, 1200);
    CHECK(lPop() == 0, "first it clears (%d)", lPop());
    run(g, 500);
    int n = lPop();
    if (n < least) least = n;
    if (n > most) most = n;
    run(g, 70000);  // still held: nothing more
    CHECK(lPop() == n && !life::testRunning(), "one fill a hold, and it waits for B (%d -> %d)", n, lPop());
    thumb = 0;
    run(g, 100);
    tap(g, BTN_B, 60, 40);
    CHECK(life::testRunning(), "B runs it");
  }
  CHECK(least >= 25 && most <= 72 && least != most, "about a third of the 144 cells (%d..%d)", least, most);
}

KC_TEST(life_a_toggles_cells_when_paused) {
  const GameDef& g = gameNamed("LIFE");
  start(g);
  lClear(g);
  CHECK(lPop() == 0, "hold A clears the board (%d)", lPop());
  lGoto(g, 3, 4);
  tap(g, BTN_A, 60, 40);
  CHECK(life::testAlive(3, 4) && lPop() == 1, "A makes the cell live");
  run(g, 400);
  CHECK(life::testAlive(3, 4), "paused: it stays");
  tap(g, BTN_A, 60, 40);
  CHECK(!life::testAlive(3, 4) && lPop() == 0, "A again kills it");
  CHECK(!life::testRunning(), "still paused");
}

KC_TEST(life_blinker_oscillates_when_run) {
  const GameDef& g = gameNamed("LIFE");
  start(g);
  lClear(g);
  lGoto(g, 5, 6);
  for (int i = 0; i < 3; i++) {
    tap(g, BTN_A, 60, 40);
    tap(g, BTN_RIGHT, 40, 40);
  }
  CHECK(lPop() == 3 && life::testAlive(5, 6) && life::testAlive(6, 6) && life::testAlive(7, 6), "a horizontal blinker is drawn");
  tap(g, BTN_B, 60, 40);
  CHECK(life::testRunning(), "B runs");
  bool horiz = false, vert = false;
  for (int i = 0; i < 100; i++) {
    run(g, FRAME_MS);
    if (life::testAlive(5, 6) && life::testAlive(6, 6) && life::testAlive(7, 6) && lPop() == 3) horiz = true;
    if (life::testAlive(6, 5) && life::testAlive(6, 6) && life::testAlive(6, 7) && lPop() == 3) vert = true;
  }
  CHECK(horiz && vert, "the blinker flips between horizontal and vertical");
  tap(g, BTN_B, 60, 40);
  CHECK(!life::testRunning(), "B pauses");
  int a = lPop();
  bool h = life::testAlive(5, 6);
  run(g, 1500);
  CHECK(lPop() == a && life::testAlive(5, 6) == h, "paused: nothing moves");
}

/* The generation's neighbours come from rows turned on the torus (Q18 step 7): a blinker across the corner
   uses every wrap, west and east along row 0, then up and down through column 0. */
KC_TEST(life_blinker_across_the_corner_wraps) {
  const GameDef& g = gameNamed("LIFE");
  start(g);
  lClear(g);
  lGoto(g, 11, 0);
  for (int i = 0; i < 3; i++) {
    tap(g, BTN_A, 60, 40);
    tap(g, BTN_RIGHT, 40, 40);  // 11, then 0 and 1: the cursor wraps
  }
  CHECK(lPop() == 3 && life::testAlive(11, 0) && life::testAlive(0, 0) && life::testAlive(1, 0),
        "a blinker across the left and right edges");
  tap(g, BTN_B, 60, 40);
  bool horiz = false, vert = false;
  for (int i = 0; i < 100; i++) {
    run(g, FRAME_MS);
    if (life::testAlive(11, 0) && life::testAlive(0, 0) && life::testAlive(1, 0) && lPop() == 3) horiz = true;
    if (life::testAlive(0, 11) && life::testAlive(0, 0) && life::testAlive(0, 1) && lPop() == 3) vert = true;
  }
  CHECK(horiz && vert, "it flips through the top and bottom edges and back, as anywhere else");
}

KC_TEST(life_speed_up_down_while_running) {
  const GameDef& g = gameNamed("LIFE");
  start(g);
  tap(g, BTN_B, 60, 40);  // the start glider runs
  uint8_t s0 = life::testSpeed();
  tap(g, BTN_UP, 60, 40);
  CHECK(life::testSpeed() == s0 + 1, "Up speeds up");
  run(g, FRAME_MS);
  CHECK(box(BR_BRIGHT, BR_BRIGHT, 11, 11).n > 0, "a speed bar shows on the bottom row");
  tap(g, BTN_DOWN, 60, 40);
  tap(g, BTN_DOWN, 60, 40);
  CHECK(life::testSpeed() == s0 - 1, "Down slows down");
  for (int i = 0; i < 12; i++) tap(g, BTN_DOWN, 40, 40);
  CHECK(life::testSpeed() == 0, "slowest stops at 0");
  for (int i = 0; i < 12; i++) tap(g, BTN_UP, 40, 40);
  CHECK(life::testSpeed() == 5, "fastest stops at 5");
  /* the cursor does not move while running */
  int cx = life::testCursorX();
  tap(g, BTN_LEFT, 60, 40);
  CHECK(life::testCursorX() == cx, "the D-pad's sides don't move the cursor while running");
}

KC_TEST(life_a_injects_a_glider_when_running) {
  const GameDef& g = gameNamed("LIFE");
  start(g, 4);
  lClear(g);
  CHECK(lPop() == 0, "empty");
  tap(g, BTN_B, 60, 40);
  tap(g, BTN_A, 60, 40);
  CHECK(lPop() == 5, "A drops a glider: five cells (%d)", lPop());
  run(g, 2000);
  CHECK(lPop() == 5, "...and it flies on, five cells (%d)", lPop());
  CHECK(life::testRunning(), "still running");
}

KC_TEST(life_dying_colony_pauses) {
  const GameDef& g = gameNamed("LIFE");
  start(g);
  lClear(g);
  tap(g, BTN_A, 60, 40);  // one lone cell
  tap(g, BTN_B, 60, 40);
  run(g, 1200);
  CHECK(!life::testRunning() && lPop() == 0, "an empty board stops the run");
}

KC_TEST(life_levels_newborn_brighter) {
  const GameDef& g = gameNamed("LIFE");
  start(g);
  lClear(g);
  lGoto(g, 5, 6);
  for (int i = 0; i < 3; i++) {
    tap(g, BTN_A, 60, 40);
    tap(g, BTN_RIGHT, 40, 40);
  }
  tap(g, BTN_B, 60, 40);
  bool sawMax = false, sawMid = false;
  for (int i = 0; i < 120; i++) {
    run(g, FRAME_MS);
    for (int y = 0; y < 12; y++)
      for (int x = 0; x < 12; x++) {
        if (gfx::get((int8_t)x, (int8_t)y) == BR_MAX) sawMax = true;
        if (gfx::get((int8_t)x, (int8_t)y) == BR_MID) sawMid = true;
      }
  }
  CHECK(sawMax, "newborn cells reach BR_MAX");
  CHECK(sawMid, "older cells settle lower");
}
