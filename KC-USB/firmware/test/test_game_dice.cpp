/*
 * test_game_dice.cpp — DICE: A rolls (tumble, then land), Up/Down choose
 * 1-4 dice, Left/Right the kind (d4 to d100, a coin), B holds the shown
 * result; a kind's name, the total.
 */
#include "tests.h"

namespace dice {
uint8_t testValue(uint8_t i);
uint8_t testCount();
uint8_t testKind();  // d4 d6 d8 d10 d12 d20 d100 coin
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

/* The kinds, in Right's order from the d4. */
static const int SIDES[8] = {4, 6, 8, 10, 12, 20, 100, 2};
enum { W4, W6, W8, W10, W12, W20, W100, COIN };

static void dKind(const GameDef& g, int k) {
  for (int i = 0; i < 8 && dice::testKind() != k; i++) tap(g, BTN_RIGHT, 60, 40);
  CHECK(dice::testKind() == k, "kind %d chosen", k);
}
static void dCount(const GameDef& g, int n) {
  for (int i = 0; i < 4 && dice::testCount() != n; i++) tap(g, dice::testCount() < n ? BTN_UP : BTN_DOWN, 60, 40);
  CHECK(dice::testCount() == n, "%d dice", n);
}
static void dRoll(const GameDef& g) {
  tap(g, BTN_A, 60, 20);
  dSettle(g);
  run(g, FRAME_MS);
}
/* The number n on the five rows from y, as gfx::number() draws it, and nothing else lit there but at `lines`. */
static bool dShows(int y, int n) {
  uint8_t was[144], want[144];
  memcpy(was, display::fb, sizeof(was));
  gfx::clear();
  gfx::number(n >= 100 ? 11 : n >= 10 ? 9 : 7, (int8_t)y, (uint16_t)n, BR_HIGH);
  memcpy(want, display::fb, sizeof(want));
  memcpy(display::fb, was, sizeof(was));
  for (int x = 0; x < 12; x++)
    for (int r = y; r < y + 5; r++)
      if ((was[x * MATRIX_H + r] >= BR_MID) != (want[x * MATRIX_H + r] >= BR_MID)) return false;
  return true;
}

KC_TEST(dice_kinds_go_round) {
  const GameDef& g = gameNamed("DICE");
  start(g, 9);
  dSettle(g);
  CHECK(dice::testKind() == W6, "starts as a d6");
  for (int i = 1; i <= 8; i++) {
    tap(g, BTN_RIGHT, 60, 40);
    CHECK(dice::testKind() == (W6 + i) % 8, "Right %d: kind %u", i, dice::testKind());
  }
  tap(g, BTN_LEFT, 60, 40);
  CHECK(dice::testKind() == W4, "Left: the d4");
  tap(g, BTN_LEFT, 60, 40);
  CHECK(dice::testKind() == COIN, "Left again wraps to the coin");
}

KC_TEST(dice_kinds_land_on_every_value) {
  const GameDef& g = gameNamed("DICE");
  for (int k = 0; k < 8; k++) {
    start(g, (uint32_t)(20 + k));
    dSettle(g);
    dKind(g, k);
    const int n = k == W100 ? 2 : 4, lo = k == COIN ? 0 : 1, hi = lo + SIDES[k] - 1;
    dCount(g, n);
    int seen[101] = {}, most = 0, least = 999;
    for (int r = 0; r < 60; r++) {
      dRoll(g);
      CHECK(dLit() > 0, "the dice are drawn");
      for (int i = 0; i < n; i++) {
        int v = dice::testValue((uint8_t)i);
        CHECK(v >= lo && v <= hi, "a die of %d sides shows %d", SIDES[k], v);
        if (v < lo || v > hi) return;
        seen[v]++;
        if (v > most) most = v;
        if (v < least) least = v;
      }
    }
    if (k == W100) CHECK(least <= 8 && most >= 93, "the d100 spreads over its range (%d..%d)", least, most);
    else for (int v = lo; v <= hi; v++) CHECK(seen[v], "%d sides: %d came up in 240 throws", SIDES[k], v);
  }
}

KC_TEST(dice_new_kind_shows_its_name) {
  const GameDef& g = gameNamed("DICE");
  start(g, 4);
  dSettle(g);
  for (int k : {W8, W10, W12, W20, W100}) {
    tap(g, BTN_RIGHT, 60, 40);
    CHECK(dShows(6, SIDES[k]) && box(BR_HIGH, BR_HIGH, 0, 4).n == 10, "a D over %d", SIDES[k]);
  }
  run(g, 1000);
  CHECK(dShows(3, dice::testValue(0)), "then the die");
  tap(g, BTN_LEFT, 60, 40);
  CHECK(dShows(6, 20), "a D over 20");
  dRoll(g);
  CHECK(dShows(3, dice::testValue(0)), "a roll ends the name");
}

KC_TEST(dice_two_d6_stand_over_their_total) {
  const GameDef& g = gameNamed("DICE");
  start(g, 12);
  dSettle(g);
  dCount(g, 2);
  for (int r = 0; r < 25; r++) {
    tap(g, BTN_A, 60, 20);
    CHECK(box(BR_LOW, BR_MAX, 6, 10).n == 0, "no total while they tumble");
    dSettle(g);
    run(g, FRAME_MS);
    for (int f = 0; f < 3; f++) {
      CHECK(dShows(6, dice::testValue(0) + dice::testValue(1)), "%u + %u, below them", dice::testValue(0), dice::testValue(1));
      CHECK(box(BR_HIGH, BR_HIGH, 0, 4).n == dice::testValue(0) + dice::testValue(1), "the pips above");
      CHECK(box(BR_LOW, BR_LOW, 5, 5).n == 12, "a line between");
      if (r == 0) run(g, 900);
    }
  }
}

KC_TEST(dice_the_others_take_turns_with_their_total) {
  const GameDef& g = gameNamed("DICE");
  struct { int kind, count; } const T[] = {{W6, 3}, {W6, 4}, {W4, 2}, {W20, 4}, {W100, 2}};
  for (auto& c : T) {
    start(g, 31);
    dSettle(g);
    dKind(g, c.kind);
    dCount(g, c.count);
    dRoll(g);
    int sum = 0;
    for (int i = 0; i < c.count; i++) sum += dice::testValue((uint8_t)i);
    int with = 0, turns = 0;
    bool was = false;
    for (int f = 0; f < 250; f++) {  // 5 s: two rounds
      bool now = dShows(3, sum) && box(BR_LOW, BR_LOW, 1, 1).n == 8 && box(BR_LOW, BR_MAX, 9, 11).n == 0;
      if (f == 0) CHECK(!now, "the dice first");
      with += now;
      turns += now && !was;
      was = now;
      run(g, FRAME_MS);
    }
    CHECK(turns == 2 && with == 100, "kind %d x %d: the total %d shows 1 s in 2.5 (%d turns, %d frames)", c.kind, c.count,
          sum, turns, with);
  }
  /* one die, and coins: no total */
  start(g, 31);
  dSettle(g);
  dKind(g, COIN);
  dCount(g, 3);
  dRoll(g);
  for (int f = 0; f < 150; f++) {
    CHECK(box(BR_LOW, BR_LOW, 1, 1).n < 8, "coins have no total");
    run(g, FRAME_MS);
  }
}

KC_TEST(dice_d100_is_two_at_most) {
  const GameDef& g = gameNamed("DICE");
  start(g, 7);
  dSettle(g);
  dCount(g, 4);
  dKind(g, W100);
  CHECK(dice::testCount() == 2, "four dice become two d100 (%u)", dice::testCount());
  tap(g, BTN_UP, 60, 40);
  CHECK(dice::testCount() == 2, "Up stops at two");
  dCount(g, 1);
  int hundreds = 0;
  for (int r = 0; r < 400; r++) {
    dRoll(g);
    int v = dice::testValue(0);
    if (v != 100) continue;
    hundreds++;
    CHECK(dShows(3, 100), "100 on one row");
  }
  CHECK(hundreds > 0, "100 came up");
}

KC_TEST(dice_single_d20_shows_digits) {
  const GameDef& g = gameNamed("DICE");
  start(g, 4);
  dSettle(g);
  dKind(g, W20);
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
