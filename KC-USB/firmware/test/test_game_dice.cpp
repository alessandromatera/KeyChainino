/*
 * test_game_dice.cpp — DICE: A rolls (tumble, then land), Up/Down choose
 * 1-4 dice, Left/Right the kind, B holds the shown result.
 */
#include "tests.h"

namespace dice {
uint8_t testValue(uint8_t i);
uint8_t testCount();
uint8_t testKind();  // 0 d6, 1 coin, 2 d20
bool testHeld();
bool testRolling();
}  // namespace dice

static void dSettle(const GameDef& g) {
  for (int i = 0; i < 400 && dice::testRolling(); i++) run(g, FRAME_MS);
}

static int dLit() {
  int n = 0;
  for (int y = 0; y < 12; y++)
    for (int x = 0; x < 12; x++) n += gfx::get((int8_t)x, (int8_t)y) >= BR_MID;
  return n;
}

KC_TEST(dice_roll_tumbles_then_lands_with_a_click) {
  const GameDef& g = gameNamed("DICE");
  start(g, 3);
  dSettle(g);
  CHECK(!dice::testRolling(), "the opening tumble ends");
  tap(g, BTN_A, 60, 20);
  CHECK(dice::testRolling(), "A starts a roll");
  uint8_t last = dice::testValue(0);
  int changes = 0;
  for (int i = 0; i < 400 && dice::testRolling(); i++) {
    run(g, FRAME_MS);
    if (dice::testValue(0) != last) changes++;
    last = dice::testValue(0);
  }
  CHECK(changes >= 4, "it tumbles through several faces (%d)", changes);
  CHECK(!dice::testRolling(), "...and lands");
  CHECK(dice::testValue(0) >= 1 && dice::testValue(0) <= 6, "a d6 lands on 1-6 (%u)", dice::testValue(0));
}

KC_TEST(dice_d6_pips_match_the_value) {
  const GameDef& g = gameNamed("DICE");
  start(g, 5);
  dSettle(g);
  bool seen[7] = {};
  for (int r = 0; r < 60; r++) {
    tap(g, BTN_A, 60, 20);
    dSettle(g);
    run(g, FRAME_MS);
    int v = dice::testValue(0);
    CHECK(v >= 1 && v <= 6, "value in range (%d)", v);
    if (v < 1 || v > 6) return;
    seen[v] = true;
    CHECK(dLit() == 4 * v, "a single die shows %d pips of 2x2 (%d px lit)", v, dLit());
  }
  for (int v = 1; v <= 6; v++) CHECK(seen[v], "face %d came up in 60 rolls", v);
}

KC_TEST(dice_count_up_down) {
  const GameDef& g = gameNamed("DICE");
  start(g, 2);
  dSettle(g);
  CHECK(dice::testCount() == 1, "one die to start");
  tap(g, BTN_DOWN, 60, 40);
  CHECK(dice::testCount() == 1, "Down stops at 1");
  for (int i = 2; i <= 4; i++) {
    tap(g, BTN_UP, 60, 40);
    CHECK(dice::testCount() == i, "Up adds a die (%u)", dice::testCount());
  }
  tap(g, BTN_UP, 60, 40);
  CHECK(dice::testCount() == 4, "Up stops at 4");
  tap(g, BTN_A, 60, 20);
  dSettle(g);
  run(g, FRAME_MS);
  int pips = 0;
  for (int i = 0; i < 4; i++) {
    CHECK(dice::testValue((uint8_t)i) >= 1 && dice::testValue((uint8_t)i) <= 6, "die %d in range", i);
    pips += dice::testValue((uint8_t)i);
  }
  CHECK(dLit() == pips, "four dice show %d pips, 1 px each (%d lit)", pips, dLit());
  tap(g, BTN_DOWN, 60, 40);
  CHECK(dice::testCount() == 3, "Down removes one");
}

KC_TEST(dice_kinds_land_in_range) {
  const GameDef& g = gameNamed("DICE");
  start(g, 9);
  dSettle(g);
  CHECK(dice::testKind() == 0, "starts as d6");
  tap(g, BTN_RIGHT, 60, 40);
  CHECK(dice::testKind() == 1, "Right: the coin");
  tap(g, BTN_UP, 60, 40);
  tap(g, BTN_UP, 60, 40);
  bool seen[2] = {};
  for (int r = 0; r < 30; r++) {
    tap(g, BTN_A, 60, 20);
    dSettle(g);
    for (int i = 0; i < 3; i++) {
      CHECK(dice::testValue((uint8_t)i) <= 1, "coin is 0 or 1");
      seen[dice::testValue((uint8_t)i) & 1] = true;
    }
    run(g, FRAME_MS);
    CHECK(dLit() > 0, "the coins are drawn");
  }
  CHECK(seen[0] && seen[1], "heads and tails both come up");
  tap(g, BTN_RIGHT, 60, 40);
  CHECK(dice::testKind() == 2, "Right again: the d20");
  tap(g, BTN_UP, 60, 40);
  CHECK(dice::testCount() == 4, "four d20");
  int lo = 99, hi = 0;
  for (int r = 0; r < 60; r++) {
    tap(g, BTN_A, 60, 20);
    dSettle(g);
    for (int i = 0; i < 4; i++) {
      int v = dice::testValue((uint8_t)i);
      CHECK(v >= 1 && v <= 20, "d20 in 1-20 (%d)", v);
      if (v < lo) lo = v;
      if (v > hi) hi = v;
    }
  }
  CHECK(lo <= 3 && hi >= 18, "the d20 spreads over its range (%d..%d)", lo, hi);
  tap(g, BTN_LEFT, 60, 40);
  tap(g, BTN_LEFT, 60, 40);
  CHECK(dice::testKind() == 0, "Left twice: back to the d6");
  tap(g, BTN_LEFT, 60, 40);
  CHECK(dice::testKind() == 2, "Left wraps to the d20");
}

KC_TEST(dice_single_d20_shows_digits) {
  const GameDef& g = gameNamed("DICE");
  start(g, 4);
  dSettle(g);
  tap(g, BTN_LEFT, 60, 40);  // wraps to the d20
  for (int r = 0; r < 8; r++) {
    tap(g, BTN_A, 60, 20);
    dSettle(g);
    run(g, FRAME_MS);
    int v = dice::testValue(0);
    Box b = box(BR_HIGH, BR_HIGH, 1, 10);
    CHECK(b.n > 0 && b.y0 >= 3 && b.y1 <= 7, "the number is drawn in the middle (%d px)", b.n);
    CHECK(v < 10 ? b.w() == 3 : b.w() == 7, "%d is %s wide", v, v < 10 ? "one digit" : "two digits");
  }
}

KC_TEST(dice_hold_keeps_the_result) {
  const GameDef& g = gameNamed("DICE");
  start(g, 6);
  dSettle(g);
  tap(g, BTN_UP, 60, 40);
  tap(g, BTN_UP, 60, 40);
  tap(g, BTN_A, 60, 20);
  dSettle(g);
  uint8_t v[3] = {dice::testValue(0), dice::testValue(1), dice::testValue(2)};
  CHECK(!dice::testHeld(), "not held to start");
  tap(g, BTN_B, 60, 40);
  CHECK(dice::testHeld(), "B holds");
  run(g, FRAME_MS);
  Box lamp = box(BR_MAX, BR_MAX, 11, 11);
  CHECK(lamp.n > 0, "the hold lamp shows");
  for (int r = 0; r < 12; r++) {
    tap(g, BTN_A, 60, 20);
    CHECK(dice::testRolling(), "a held roll still tumbles");
    dSettle(g);
    CHECK(dice::testValue(0) == v[0] && dice::testValue(1) == v[1] && dice::testValue(2) == v[2],
          "held values survive roll %d", r);
  }
  tap(g, BTN_B, 60, 40);
  CHECK(!dice::testHeld(), "B again lets go");
  run(g, FRAME_MS);
  CHECK(box(BR_MAX, BR_MAX, 11, 11).n == 0, "the lamp goes out");
  bool changed = false;
  for (int r = 0; r < 12 && !changed; r++) {
    tap(g, BTN_A, 60, 20);
    dSettle(g);
    changed = dice::testValue(0) != v[0] || dice::testValue(1) != v[1] || dice::testValue(2) != v[2];
  }
  CHECK(changed, "released, the dice change again");
  tap(g, BTN_B, 60, 40);
  tap(g, BTN_RIGHT, 60, 40);
  CHECK(!dice::testHeld(), "changing the kind lets go");
}

KC_TEST(dice_buttons_ignored_while_tumbling) {
  const GameDef& g = gameNamed("DICE");
  start(g, 8);
  tap(g, BTN_UP, 60, 40);  // during the opening tumble
  CHECK(dice::testCount() == 1, "the dice are busy while they tumble");
  dSettle(g);
  CHECK(run(g, 2000) == GAME_ON, "a tool never ends by itself");
}
