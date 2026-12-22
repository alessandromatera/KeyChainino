/*
 * TOWER — stack a tower to the top. A row slides across the screen; press
 * A to drop it on the tower. Whatever overhangs the row below is cut off
 * and falls away, so the tower narrows with every mistake; a perfect drop
 * keeps the width and sparkles, and GROW_EVERY of them in a row give a lost
 * pixel back (never wider than the first row). A drop that misses the tower
 * altogether ends the round; a row dropped on the top line wins. The
 * rows slide faster as the tower climbs. Score = rows placed (11 to win).
 *
 * Every good drop plays the next note of a rising tune, so the music
 * builds as the tower grows.
 *
 * Levels: the tower BR_MID, the sliding row BR_MAX, the cut-off part
 * BR_LOW falling away, a perfect row shimmers up to BR_MAX.
 */
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace tower {

#define START_MS 160  // ms per pixel of the sliding row at the start
#define STEP_MS 11    // quicker by this much per row placed
#define MIN_MS 70
#define START_W 6
#define GROW_EVERY 2  // perfect drops in a row that give a pixel back
#define DEBRIS_MS 55   // ms per row of the falling cut-off
#define SPARKLE_MS 420
#define END_MS 800     // how long the end plays before the result

/* ---- sound ---- */
const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(60), NT(C6, 2), NT(E6, 2), NT(G6, 2), NT(C7, 3), RS(1), NT(B6, 2), NT(G6, 2),
    NT(A6, 2), NT(C7, 6), TUNE_END};
const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(85), NT(G6, 2), NT(E6, 2), NT(C6, 2), NT(G5, 3), NT(F5, 3), NT(C5, 8), TUNE_END};
const uint8_t TUNE_WIN[] PROGMEM = {
    TEMPO(60), NT(C6, 2), NT(E6, 2), NT(G6, 2), NT(C7, 2), NT(E7, 2), NT(G7, 2), NT(C8, 4),
    RS(1), NT(G7, 2), NT(C8, 2), NT(E7, 2), NT(G7, 2), NT(C8, 12), TUNE_END};

/* The tune the tower plays, one note per row: a major scale climbing
   from C6 to C8 (Hz). */
static const uint16_t NOTE_HZ[11] PROGMEM = {1047, 1175, 1319, 1568, 1760, 1976,
                                             2349, 2637, 3136, 3520, 4186};
static const Sfx FX_MISS[] PROGMEM = {{900, 200, 200, SFX_NOISE}, {0, 0, 0, 0}};

/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  Sfx fxNote[5];  // the note of a drop, built when it's played
  uint16_t tw[MATRIX_H];  // the tower: bit x of row y
  int8_t y;               // row being placed: 10 (on the base) up to 0
  uint8_t width;
  int8_t pos, dir;
  uint16_t stepMs, stepAcc;
  uint16_t debris;        // cut-off cells, falling
  int8_t debrisY;
  uint16_t debrisAcc;
  uint16_t sparkleMs;
  int8_t sparkleY;
  uint16_t endMs;
  uint8_t endResult;      // GAME_ON while playing
  uint8_t streak;         // perfect drops in a row, since the last pixel given back
};
GAME_POOL(Pool);

static uint8_t rowsPlaced() { return (uint8_t)(11 - P.y); }

static uint16_t curMask() { return (uint16_t)(((1 << P.width) - 1) << P.pos); }

static void playNote(uint8_t idx, bool perfect, bool grown) {  // not perfect: the cut-off falls after it
  uint16_t hz = pgm_read_word(&NOTE_HZ[idx]);
  uint8_t n = 0;
  P.fxNote[n++] = {hz, hz, 110, SFX_TONE};
  if (perfect) {  // a bright ping an octave-and-a-bit above
    P.fxNote[n++] = {(uint16_t)(hz + hz / 2), (uint16_t)(hz * 2), 60, SFX_TONE};
    if (grown) P.fxNote[n++] = {(uint16_t)(hz * 2), (uint16_t)(hz * 2), 90, SFX_TONE};  // and it stays up there
  } else {
    P.fxNote[n++] = {1500, 400, 100, SFX_TONE};
  }
  P.fxNote[n] = {0, 0, 0, 0};
  sound::sfx(P.fxNote);
}

static void draw() {
  gfx::clear();
  for (uint8_t r = 0; r < MATRIX_H; r++) {
    for (uint8_t x = 0; x < MATRIX_W; x++) {
      if (!(P.tw[r] & ((uint16_t)1 << x))) continue;
      uint8_t v = BR_MID;
      if (P.sparkleMs && r == P.sparkleY) {  // a bright wave runs along the new row
        uint8_t ph = (uint8_t)((P.sparkleMs / 35 + x) % 4);
        v = ph == 0 ? BR_MAX : (ph == 1 ? BR_BRIGHT : BR_MID);
      }
      gfx::px(x, r, v);
    }
  }
  if (P.debris && P.debrisY < MATRIX_H) {
    for (uint8_t x = 0; x < MATRIX_W; x++) {
      if (P.debris & ((uint16_t)1 << x)) gfx::lighten(x, P.debrisY, BR_LOW);
    }
  }
  if (!P.endResult) {
    uint16_t m = curMask();
    for (uint8_t x = 0; x < MATRIX_W; x++) {
      if (m & ((uint16_t)1 << x)) gfx::px(x, P.y, BR_MAX);
    }
  }
}

static void startRow() {
  P.pos = random(2) ? 0 : MATRIX_W - P.width;
  P.dir = P.pos == 0 ? 1 : -1;
  P.stepAcc = 0;
  int16_t ms = START_MS - STEP_MS * rowsPlaced();
  P.stepMs = ms < MIN_MS ? MIN_MS : (uint16_t)ms;
}

static void lockRow() {
  uint16_t mask = curMask();
  uint16_t overlap = (uint16_t)(mask & P.tw[P.y + 1]);
  uint16_t cut = (uint16_t)(mask ^ overlap);

  if (cut) {  // the overhang falls away, dimly
    P.debris = cut;
    P.debrisY = P.y;
    P.debrisAcc = 0;
  }

  if (overlap == 0) {  // missed the tower altogether
    engine::score = rowsPlaced() - 1;
    P.endResult = GAME_LOSE;
    P.endMs = END_MS;
    sound::sfx(FX_MISS);
    return;
  }

  bool perfect = cut == 0, grown = false;
  if (!perfect) {
    P.streak = 0;
  } else if (P.width < START_W && ++P.streak >= GROW_EVERY) {  // a pixel back, on the side with more room
    P.streak = 0;
    grown = true;
    overlap |= P.pos > MATRIX_W - P.width - P.pos ? (uint16_t)(overlap >> 1) : (uint16_t)(overlap << 1);
  }
  P.tw[P.y] = overlap;
  P.width = (uint8_t)__builtin_popcount(overlap);
  engine::score = rowsPlaced();
  playNote(rowsPlaced() - 1, perfect, grown);
  if (perfect) {
    P.sparkleMs = SPARKLE_MS;
    P.sparkleY = P.y;
  }

  if (P.y == 0) {  // the top: won
    P.endResult = GAME_WIN;
    P.endMs = END_MS;
    P.sparkleMs = END_MS;
    P.sparkleY = 0;
    return;
  }
  P.y--;
  startRow();
}

void reset() {
  for (uint8_t r = 0; r < MATRIX_H; r++) P.tw[r] = 0;
  P.width = START_W;
  P.tw[11] = (uint16_t)(((1 << START_W) - 1) << ((MATRIX_W - START_W) / 2));  // the base
  P.y = 10;
  P.debris = 0;
  P.debrisY = MATRIX_H;
  P.sparkleMs = 0;
  P.endMs = 0;
  P.endResult = GAME_ON;
  P.streak = 0;
  startRow();
  draw();
}

uint8_t frame() {
  if (!P.endResult && input::pressed(BTN_A)) lockRow();

  if (!P.endResult) {
    P.stepAcc += FRAME_MS;
    if (P.stepAcc >= P.stepMs) {
      P.stepAcc -= P.stepMs;
      P.pos += P.dir;
      if (P.pos < 0) { P.pos = 0; P.dir = 1; }
      else if (P.pos > MATRIX_W - (int8_t)P.width) { P.pos = MATRIX_W - P.width; P.dir = -1; }
    }
  }

  if (P.debris) {
    P.debrisAcc += FRAME_MS;
    if (P.debrisAcc >= DEBRIS_MS) {
      P.debrisAcc -= DEBRIS_MS;
      P.debrisY++;
      if (P.debrisY >= MATRIX_H) P.debris = 0;
    }
  }
  if (P.sparkleMs) P.sparkleMs = P.sparkleMs > FRAME_MS ? P.sparkleMs - FRAME_MS : 0;

  draw();
  if (P.endResult) {
    if (P.endMs > FRAME_MS) P.endMs -= FRAME_MS;
    else return P.endResult;
  }
  return GAME_ON;
}

}  // namespace tower

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "TOWER";
static const char LABEL[] PROGMEM = "ROWS ";
/* Tower: tower narrowing toward the top, current row sliding in */
static const uint16_t ICON[12] PROGMEM = {
  0x000, 0x000, 0x003, 0x000, 0x030, 0x070,
  0x078, 0x078, 0x0F8, 0x0FC, 0x1FC, 0x000
};

extern const GameDef GAME_TOWER = {tower::reset, tower::frame, NAME, LABEL, ICON,
                                   tower::TUNE_INTRO, tower::TUNE_LOSE, tower::TUNE_WIN, 0};
