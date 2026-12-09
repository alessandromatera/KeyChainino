/*
 * FLAP — A (or Up) flaps; gravity pulls the bird down; fly through the
 * gaps in the pipes. The bird hovers until the first flap. Each pipe
 * passed is a point; as the score climbs the pipes come faster and the
 * gaps narrow (5 rows, then 4, then 3). Hit a pipe or the ground and the
 * round is lost.
 *
 * Physics every frame in 1/256 pixel (a flap throws the bird up about 2.5
 * rows); the pipes scroll a column per pipeMs. Pipes are 2 columns wide.
 * Each new pipe's gap random-walks +-2 rows from the last, so a gap is
 * always reachable.
 *
 * Levels: the bird BR_MAX, the pipes BR_MID with the rows round the gap
 * (the lips) BR_HIGH.
 */
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace flap {

#define BIRD_X 2
#define SPACING 7           // columns between pipes
#define GRAVITY 4           // 1/256 px per frame per frame
#define FLAP_VY (-72)       // 1/256 px per frame
#define MAX_VY 120
#define PIPE_START_MS 190   // ms per column at the start
#define PIPE_MIN_MS 105
#define PIPE_STEP_MS 5      // quicker per pipe passed

/* ---- sound ---- */
const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(55), NT(E6, 1), NT(G6, 1), NT(E6, 1), NT(A6, 3), RS(1), NT(G6, 1), NT(B6, 1), NT(G6, 1),
    NT(C7, 3), RS(1), NT(E7, 2), NT(D7, 2), NT(G7, 6), TUNE_END};
const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(80), NT(A6, 2), NT(F6, 2), NT(D6, 2), NT(B5, 3), NT(A5, 8), TUNE_END};
static const Sfx FX_FLAP[] PROGMEM = {{1200, 2600, 40, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_PASS[] PROGMEM = {{2400, 2400, 30, SFX_TONE}, {3200, 3200, 50, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_CRASH[] PROGMEM = {{1800, 300, 160, SFX_NOISE}, {0, 0, 0, 0}};

struct Pipe {
  int8_t x;       // right column; it fills x-1 and x
  uint8_t gapY;   // the gap is rows gapY .. gapY+gapH-1
  uint8_t gapH;
  bool scored;
};

/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  Pipe pipes[2];
  int16_t y8, vy;  // bird row in 1/256, velocity in 1/256 per frame
  bool started;    // physics only after the first flap
  uint8_t lastGapY;
  uint16_t pipeMs, pipeAcc;
};
GAME_POOL(Pool);

static inline int8_t birdRow() { return (int8_t)((P.y8 + 128) >> 8); }

static uint8_t gapHeight() {
  return engine::score < 6 ? 5 : (engine::score < 14 ? 4 : 3);
}

static void newGap(Pipe& p) {
  p.gapH = gapHeight();
  int lo = 1, hi = MATRIX_H - 1 - p.gapH;
  int g = (int)P.lastGapY + (int)random(-2, 3);
  P.lastGapY = (uint8_t)(g < lo ? lo : (g > hi ? hi : g));
  p.gapY = P.lastGapY;
  p.scored = false;
}

static bool inGap(const Pipe& p, int8_t row) {
  return row >= (int8_t)p.gapY && row < (int8_t)(p.gapY + p.gapH);
}

static void draw() {
  gfx::clear();
  for (uint8_t i = 0; i < 2; i++) {
    const Pipe& p = P.pipes[i];
    for (uint8_t r = 0; r < MATRIX_H; r++) {
      if (inGap(p, r)) continue;
      bool lip = r + 1 == p.gapY || r == p.gapY + p.gapH;
      uint8_t v = lip ? BR_HIGH : BR_MID;
      gfx::px(p.x, r, v);
      gfx::px(p.x - 1, r, v);
    }
  }
  gfx::px(BIRD_X, birdRow(), BR_MAX);
}

static bool crashed() {
  int8_t row = birdRow();
  if (row >= MATRIX_H) return true;  // the ground
  for (uint8_t i = 0; i < 2; i++) {
    int8_t dx = P.pipes[i].x - BIRD_X;
    if ((dx == 0 || dx == 1) && !inGap(P.pipes[i], row)) return true;
  }
  return false;
}

static uint8_t die() {
  draw();
  gfx::invert();
  sound::sfx(FX_CRASH);
  return GAME_LOSE;
}

void reset() {
  P.y8 = 5 * 256;
  P.vy = 0;
  P.started = false;
  P.pipeMs = PIPE_START_MS;
  P.pipeAcc = 0;
  P.lastGapY = 4;
  P.pipes[0].x = 13;
  newGap(P.pipes[0]);
  P.pipes[1].x = 13 + SPACING;
  newGap(P.pipes[1]);
  draw();
}

uint8_t frame() {
  if (input::pressed(BTN_A | BTN_UP)) {
    P.vy = FLAP_VY;
    P.started = true;
    sound::sfx(FX_FLAP);
  }

  if (P.started) {
    P.vy += GRAVITY;
    if (P.vy > MAX_VY) P.vy = MAX_VY;
    P.y8 += P.vy;
    if (P.y8 < 0) {  // the ceiling
      P.y8 = 0;
      if (P.vy < 0) P.vy = 0;
    }
    if (crashed()) return die();

    P.pipeAcc += FRAME_MS;
    if (P.pipeAcc >= P.pipeMs) {
      P.pipeAcc -= P.pipeMs;
      for (uint8_t i = 0; i < 2; i++) {
        P.pipes[i].x--;
        if (!P.pipes[i].scored && P.pipes[i].x < BIRD_X) {  // both columns behind the bird
          P.pipes[i].scored = true;
          engine::score++;
          sound::sfx(FX_PASS);
          int16_t ms = PIPE_START_MS - PIPE_STEP_MS * (int16_t)engine::score;
          P.pipeMs = ms < PIPE_MIN_MS ? PIPE_MIN_MS : (uint16_t)ms;
        }
        if (P.pipes[i].x < 0) {  // off the left: back behind the other pipe
          P.pipes[i].x += 2 * SPACING;
          newGap(P.pipes[i]);
        }
      }
      if (crashed()) return die();
    }
  }

  draw();
  return GAME_ON;
}

}  // namespace flap

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "FLAP";
static const char LABEL[] PROGMEM = "SCORE ";
/* Flap: single-pixel bird mid-air, a 2-wide pipe with
   the game's 4-row gap */
static const uint16_t ICON[12] PROGMEM = {
  0x300, 0x300, 0x300, 0x300, 0x000, 0x004,
  0x000, 0x000, 0x300, 0x300, 0x300, 0x000
};

extern const GameDef GAME_FLAP = {flap::reset, flap::frame, NAME, LABEL, ICON,
                                  flap::TUNE_INTRO, flap::TUNE_LOSE, NULL, 0};
