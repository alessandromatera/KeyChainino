/*
 * DICE — a tool. A rolls: the dice tumble, slow down and land with a
 * click. Up / Down choose 1 to 4 dice; Left / Right choose the kind: d6
 * (pips), a coin (heads = a filled disc, tails = a ring) or a d20 (shown
 * with the 3x5 digits). B holds the shown result: the lamp on the bottom
 * row lights and the next roll tumbles and lands on the same values; B
 * again lets go. Changing the kind lets go and throws new values.
 *
 * Levels: pips and digits BR_HIGH (BR_MID to tell touching digits apart), the die outlines BR_LOW,
 * the hold lamp BR_MAX. With several dice the pips are 1 pixel in a 5x5
 * die; a single die is the whole screen with 2x2 pips.
 *
 * No score: the way out is the engine's B + A hold.
 */
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace dice {

#define ROLL_STEPS 11
#define MAX_DICE 4

enum Kind : uint8_t { K_D6, K_COIN, K_D20, K_COUNT };

/* ---- sound ---- */
const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(55), NT(G6, 1), NT(C7, 1), NT(E6, 1), NT(A6, 1), NT(D7, 1), NT(F6, 1), NT(B6, 1),
    NT(E7, 2), RS(1), NT(C7, 2), NT(G6, 2), NT(C7, 6), TUNE_END};

static const Sfx FX_RATTLE_A[] PROGMEM = {{1500, 2600, 28, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_RATTLE_B[] PROGMEM = {{2400, 1500, 28, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_LAND[] PROGMEM = {{3600, 3600, 8, SFX_TONE}, {2400, 1800, 24, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_TICK[] PROGMEM = {{2600, 2600, 8, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_HOLD[] PROGMEM = {{1800, 1800, 25, SFX_TONE}, {2700, 2700, 40, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_FREE[] PROGMEM = {{2700, 2700, 25, SFX_TONE}, {1800, 1800, 40, SFX_TONE}, {0, 0, 0, 0}};

/* Pips of a d6 face on a 3x3 grid (bit = row * 3 + column). */
static const uint16_t FACES[6] PROGMEM = {
    0x010,  // 1: centre
    0x044,  // 2: top right, bottom left
    0x054,  // 3
    0x145,  // 4: the corners
    0x155,  // 5
    0x16D,  // 6: the two side columns
};

/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  uint8_t kind;
  uint8_t count;
  bool held;
  uint8_t val[MAX_DICE];  // shown: d6 1..6, coin 0 tails / 1 heads, d20 1..20
  uint8_t fin[MAX_DICE];  // where the roll lands
  bool rolling;
  uint8_t rollStep;
  uint16_t stepAcc;
};
GAME_POOL(Pool);

static uint8_t randomValue() {
  switch (P.kind) {
    case K_D6: return (uint8_t)(1 + random(6));
    case K_COIN: return (uint8_t)random(2);
    default: return (uint8_t)(1 + random(20));
  }
}

static void startRoll() {
  P.rolling = true;
  P.rollStep = 0;
  P.stepAcc = 0;
  for (uint8_t i = 0; i < P.count; i++) P.fin[i] = P.held ? P.val[i] : randomValue();
}

void reset() {
  P.kind = K_D6;
  P.count = 1;
  P.held = false;
  for (uint8_t i = 0; i < MAX_DICE; i++) P.val[i] = randomValue();
  startRoll();
}

/* ---- drawing ---- */

/* Where die i of n sits: its top-left corner, and whether it is the
   big single die. */
static void place(uint8_t i, uint8_t n, int8_t& ox, int8_t& oy) {
  if (n == 1) { ox = 0; oy = 0; return; }
  if (n == 2) { ox = (int8_t)(i * 6); oy = 3; return; }
  if (n == 3 && i == 2) { ox = 3; oy = 6; return; }
  ox = (int8_t)((i & 1) * 6);
  oy = (int8_t)((i >> 1) * 6);
}

static void drawD6(uint8_t i, uint8_t v) {
  int8_t ox, oy;
  place(i, P.count, ox, oy);
  uint16_t pips = pgm_read_word(&FACES[v - 1]);
  if (P.count == 1) {
    gfx::rect(0, 0, 12, 12, BR_LOW);
    for (uint8_t b = 0; b < 9; b++) {
      if (pips & (1u << b)) gfx::fillRect((int8_t)(2 + (b % 3) * 3), (int8_t)(2 + (b / 3) * 3), 2, 2, BR_HIGH);
    }
  } else {
    gfx::rect(ox, oy, 5, 5, BR_LOW);
    for (uint8_t b = 0; b < 9; b++) {
      if (pips & (1u << b)) gfx::px((int8_t)(ox + 1 + b % 3), (int8_t)(oy + 1 + b / 3), BR_HIGH);
    }
  }
}

static void drawCoin(uint8_t i, uint8_t v) {
  int8_t ox, oy;
  place(i, P.count, ox, oy);
  if (P.count == 1) {
    gfx::circle(6, 6, 5, BR_HIGH);
    if (v) {
      gfx::circle(6, 6, 3, BR_LOW);
      gfx::fillRect(5, 5, 2, 2, BR_LOW);
    }
  } else {
    gfx::circle((int8_t)(ox + 2), (int8_t)(oy + 2), 2, BR_HIGH);
    if (v) gfx::fillRect((int8_t)(ox + 1), (int8_t)(oy + 1), 3, 3, BR_LOW);
  }
}

static void drawD20(uint8_t i, uint8_t v) {
  if (P.count == 1) {
    gfx::rect(0, 0, 12, 12, BR_LOW);
    gfx::number(v >= 10 ? 9 : 7, 3, v, BR_HIGH);
  } else if (P.count == 2) {
    gfx::number(v >= 10 ? 9 : 7, (int8_t)(i * 6), v, BR_HIGH);
  } else {  // 6-wide cells: two digits touch, so alternate the levels
    int8_t ox, oy;
    place(i, P.count, ox, oy);
    uint8_t lv = (i & 1) ? BR_MID : BR_HIGH;
    if (v >= 10) {
      gfx::digit(ox, oy, v / 10, lv);
      gfx::digit((int8_t)(ox + 3), oy, v % 10, lv);
    } else {
      gfx::digit((int8_t)(ox + 2), oy, v, lv);
    }
  }
}

static void draw() {
  gfx::clear();
  for (uint8_t i = 0; i < P.count; i++) {
    switch (P.kind) {
      case K_D6: drawD6(i, P.val[i]); break;
      case K_COIN: drawCoin(i, P.val[i]); break;
      default: drawD20(i, P.val[i]); break;
    }
  }
  if (P.held) gfx::hline(2, 9, 11, BR_MAX);
}

/* ---- play ---- */

static void newValues(uint8_t from) {
  for (uint8_t i = from; i < MAX_DICE; i++) P.val[i] = randomValue();
}

uint8_t frame() {
  if (P.rolling) {
    input::pressed(BTN_ALL);
    P.stepAcc += FRAME_MS;
    if (P.stepAcc >= 40u + P.rollStep * 14u) {
      P.stepAcc = 0;
      P.rollStep++;
      if (P.rollStep >= ROLL_STEPS) {
        for (uint8_t i = 0; i < P.count; i++) P.val[i] = P.fin[i];
        P.rolling = false;
        sound::sfx(FX_LAND);
      } else {
        for (uint8_t i = 0; i < P.count; i++) {
          uint8_t v;
          do {
            v = randomValue();
          } while (v == P.val[i] && P.kind != K_COIN);
          P.val[i] = v;
        }
        sound::sfx((P.rollStep & 1) ? FX_RATTLE_A : FX_RATTLE_B);
      }
    }
  } else {
    bool pa = input::pressed(BTN_A), pb = input::pressed(BTN_B);
    bool pu = input::pressed(BTN_UP), pd = input::pressed(BTN_DOWN);
    bool pl = input::pressed(BTN_LEFT), pr = input::pressed(BTN_RIGHT);
    if (pa) {
      startRoll();
      sound::sfx(FX_RATTLE_A);
    } else if (pb) {
      P.held = !P.held;
      sound::sfx(P.held ? FX_HOLD : FX_FREE);
    } else if (pu && P.count < MAX_DICE) {
      P.count++;
      sound::sfx(FX_TICK);
    } else if (pd && P.count > 1) {
      P.count--;
      sound::sfx(FX_TICK);
    } else if (pl || pr) {
      P.kind = (uint8_t)((P.kind + (pr ? 1 : K_COUNT - 1)) % K_COUNT);
      P.held = false;
      newValues(0);
      sound::sfx(FX_TICK);
    }
  }
  draw();
  return GAME_ON;
}

/* For the tests. */
uint8_t testValue(uint8_t i) { return P.val[i]; }
uint8_t testCount() { return P.count; }
uint8_t testKind() { return P.kind; }
bool testHeld() { return P.held; }
bool testRolling() { return P.rolling; }

}  // namespace dice

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "DICE";
static const char LABEL[] PROGMEM = "SCORE ";
/* Dice: face five */
static const uint16_t ICON[12] PROGMEM = {
  0xFFF, 0x801, 0xB0D, 0xB0D, 0x801, 0x861,
  0x861, 0x801, 0xB0D, 0xB0D, 0xFFF, 0x000
};

extern const GameDef GAME_DICE = {dice::reset, dice::frame, NAME, LABEL, ICON,
                                  dice::TUNE_INTRO, NULL, NULL, GF_SCORELESS | GF_TOOL};
