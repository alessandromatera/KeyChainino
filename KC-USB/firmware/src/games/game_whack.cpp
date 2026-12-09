/*
 * WHACK — six holes, one per button, laid out like the buttons on the
 * board: the D-pad's four in a cross on the left, B and A on the right (B
 * a little lower). Targets pop up in the holes; hit a bright one with its
 * button before it burrows. Dim blinking ones are bombs: leave them alone
 * (hitting one costs a life; they go away by themselves). A target that
 * burrows unhit costs a life too. Three lives (the pips at the top
 * right). The targets come faster and stay shorter as the score rises,
 * and more of them are up at once.
 *
 * Levels: empty holes BR_LOW, a target BR_MAX (blinking to BR_HIGH as it
 * is about to burrow), a bomb blinking BR_MID / BR_LOW (MID is the bombs'
 * alone: BR_HIGH is a target's warning and a hit), a hit BR_HIGH for a
 * moment, lives BR_LOW pips (status, GAMES.md). A lost life inverts the
 * picture briefly.
 */
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace whack {

#define HOLES 6
#define LIVES 3
#define SPAWN_START_MS 1000
#define SPAWN_MIN_MS 380
#define SPAWN_STEP_MS 22   // quicker by this much per point
#define STAY_START_MS 1500
#define STAY_MIN_MS 650
#define STAY_STEP_MS 35
#define STAY_LATE_STEP_MS 4  // past STAY_MIN_MS: shorter by this much per point...
#define STAY_LAST_MS 420     // ...down to this
#define BOMB_FROM 2        // bombs start at this score
#define BOMB_PERCENT 25
#define WARN_MS 300        // a target blinks this long before it burrows
#define HIT_MS 140
#define FLASH_MS 160
#define END_MS 700

/* ---- sound ---- */
const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(60), NT(G6, 2), RS(1), NT(G6, 2), RS(1), NT(C7, 2), NT(E7, 2), NT(D7, 2), NT(C7, 2),
    NT(G6, 3), RS(1), NT(E7, 2), NT(G7, 6), TUNE_END};
const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(80), NT(E6, 2), NT(D6, 2), NT(C6, 2), NT(B5, 3), NT(G5, 3), NT(C5, 8), TUNE_END};

static const Sfx FX_BONK[] PROGMEM = {{2800, 1500, 40, SFX_TONE}, {1200, 900, 30, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_MISS[] PROGMEM = {{1400, 600, 130, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_BOMB[] PROGMEM = {{900, 200, 220, SFX_NOISE}, {400, 200, 100, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_POP[] PROGMEM = {{2400, 2700, 12, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_POP_BOMB[] PROGMEM = {{700, 650, 25, SFX_TONE}, {0, 0, 0, 0}};

/* The holes, by index: 0 Up, 1 Right, 2 Down, 3 Left, 4 B, 5 A: the
   top-left of each 2x2 hole, and its button. */
static const uint8_t HOLE_X[HOLES] PROGMEM = {2, 4, 2, 0, 7, 10};
static const uint8_t HOLE_Y[HOLES] PROGMEM = {1, 4, 7, 4, 6, 4};
static const uint8_t HOLE_BTN[HOLES] PROGMEM = {BTN_UP, BTN_RIGHT, BTN_DOWN, BTN_LEFT, BTN_B, BTN_A};

enum Kind : uint8_t { EMPTY, TARGET, BOMB };

static uint16_t spawnMs() {
  int32_t ms = SPAWN_START_MS - (int32_t)SPAWN_STEP_MS * engine::score;
  return ms < SPAWN_MIN_MS ? SPAWN_MIN_MS : (uint16_t)ms;
}

/* How long a target stays up: quickly shorter at first, then on more slowly down to what a quick
   hand can just catch (STAY_LAST_MS). Until 2026-11-22 it stopped at 650 ms from 25 points on, and a
   player with a person's reaction time (the simulator's bot: 0.3-0.5 s to see and press) never missed
   again: the round went on for good at the same pace. */
static uint16_t stayMs() {
  int32_t ms = STAY_START_MS - (int32_t)STAY_STEP_MS * engine::score;
  if (ms < STAY_MIN_MS) {
    int32_t past = (int32_t)engine::score - (STAY_START_MS - STAY_MIN_MS) / STAY_STEP_MS;
    ms = STAY_MIN_MS - past * STAY_LATE_STEP_MS;
  }
  return ms < STAY_LAST_MS ? STAY_LAST_MS : (uint16_t)ms;
}

static uint8_t maxUp() {  // how many holes may be busy at once
  uint8_t n = 1 + engine::score / 8;
  return n > 3 ? 3 : n;
}

/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  Kind kind[HOLES];
  int16_t left[HOLES];   // ms until it burrows
  uint16_t age[HOLES];   // ms since it popped (for the blink)
  uint16_t hitMs[HOLES];
  uint8_t lives;
  uint16_t spawnAcc;
  uint16_t flashMs;
  uint16_t endMs;
};
GAME_POOL(Pool);

static void loseLife() {
  if (P.lives) P.lives--;
  P.flashMs = FLASH_MS;
  if (!P.lives) P.endMs = END_MS;
}

void reset() {
  engine::score = 0;
  P.lives = LIVES;
  P.spawnAcc = SPAWN_START_MS - 400;  // the first one comes soon
  P.flashMs = 0;
  P.endMs = 0;
  for (uint8_t h = 0; h < HOLES; h++) {
    P.kind[h] = EMPTY;
    P.hitMs[h] = 0;
  }
}

static void draw() {
  gfx::clear();
  for (uint8_t h = 0; h < HOLES; h++) {
    uint8_t v = BR_LOW;
    if (P.kind[h] == TARGET) {
      v = (P.left[h] <= WARN_MS && ((P.left[h] / 70) & 1)) ? BR_HIGH : BR_MAX;
    } else if (P.kind[h] == BOMB) {
      v = ((P.age[h] / 110) & 1) ? BR_LOW : BR_MID;
    } else if (P.hitMs[h]) {
      v = BR_HIGH;
    }
    gfx::fillRect(pgm_read_byte(&HOLE_X[h]), pgm_read_byte(&HOLE_Y[h]), 2, 2, v);
  }
  for (uint8_t i = 0; i < P.lives; i++) gfx::px(9 + i, 0, BR_LOW);
  if (P.flashMs) gfx::invert();
}

uint8_t frame() {
  if (P.flashMs) P.flashMs = P.flashMs > FRAME_MS ? P.flashMs - FRAME_MS : 0;
  for (uint8_t h = 0; h < HOLES; h++) {
    if (P.hitMs[h]) P.hitMs[h] = P.hitMs[h] > FRAME_MS ? P.hitMs[h] - FRAME_MS : 0;
  }

  if (P.endMs) {  // out of lives: a beat to see the picture
    input::pressed(BTN_ALL);
    draw();
    if (P.endMs <= FRAME_MS) return GAME_LOSE;
    P.endMs -= FRAME_MS;
    return GAME_ON;
  }

  /* presses */
  for (uint8_t h = 0; h < HOLES; h++) {
    if (!input::pressed(pgm_read_byte(&HOLE_BTN[h]))) continue;
    if (P.kind[h] == TARGET) {
      engine::score++;
      P.kind[h] = EMPTY;
      P.hitMs[h] = HIT_MS;
      sound::sfx(FX_BONK);
    } else if (P.kind[h] == BOMB) {
      P.kind[h] = EMPTY;
      loseLife();
      sound::sfx(FX_BOMB);
    }
  }

  /* the ones up: age, burrow */
  uint8_t up = 0;
  for (uint8_t h = 0; h < HOLES; h++) {
    if (P.kind[h] == EMPTY) continue;
    P.age[h] += FRAME_MS;
    P.left[h] -= FRAME_MS;
    if (P.left[h] <= 0) {
      if (P.kind[h] == TARGET) {
        loseLife();
        sound::sfx(FX_MISS);
      }
      P.kind[h] = EMPTY;
    } else {
      up++;
    }
  }

  /* a new one */
  P.spawnAcc += FRAME_MS;
  if (P.spawnAcc >= spawnMs() && up < maxUp() && P.lives) {
    P.spawnAcc = 0;
    uint8_t h = (uint8_t)random(HOLES);
    for (uint8_t i = 0; i < HOLES && P.kind[h] != EMPTY; i++) h = (uint8_t)((h + 1) % HOLES);
    if (P.kind[h] == EMPTY) {
      bool bomb = engine::score >= BOMB_FROM && random(100) < BOMB_PERCENT;
      P.kind[h] = bomb ? BOMB : TARGET;
      P.left[h] = (int16_t)(bomb ? stayMs() + 200 : stayMs());
      P.age[h] = 0;
      if (!sound::busy()) sound::sfx(bomb ? FX_POP_BOMB : FX_POP);
    }
  }

  draw();
  return GAME_ON;
}

}  // namespace whack

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "WHACK";
static const char LABEL[] PROGMEM = "SCORE ";
/* Whack: the six holes, a dash for each, and a target up in one */
static const uint16_t ICON[12] PROGMEM = {
  0x000, 0x000, 0x00C, 0x030, 0x030, 0xC33,
  0x000, 0x180, 0x00C, 0x000, 0x000, 0x000
};

extern const GameDef GAME_WHACK = {whack::reset, whack::frame, NAME, LABEL, ICON,
                                   whack::TUNE_INTRO, whack::TUNE_LOSE, NULL, 0};
