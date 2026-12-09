/*
 * BLOCKS — a falling-blocks puzzle on the full 12-wide screen.
 *
 * Left/Right shift (held: auto-repeat), Down soft-drops while held, Up
 * and A rotate clockwise and B counter-clockwise (simple wall kicks).
 * There is no hard drop: Up dropped the piece until 2026-11-22, and a
 * newcomer used to keyboard games, where Up turns the piece, slammed it
 * down on the first try; Down's soft drop takes a
 * piece down in half a second. Complete a row to clear it (the rows flash first); every 6
 * lines is a level and the fall gets quicker. A piece that lands can
 * still be slid or turned for a moment (LOCK_MS, longer at the slow
 * start: a fall step) before it settles; Down held onto the stack settles
 * it at once. The pieces come in shuffled sets
 * of seven, so no piece is ever long in coming. The stack reaching the
 * spawn area ends the round. Score = lines. There is no room beside a
 * 12-wide well for a next-piece preview, so there is none (a 10-wide well
 * with one was tried 2026-11-21 and taken back out 2026-11-22).
 *
 * Levels: the falling piece BR_MAX, the settled stack BR_MID (dimmer, so
 * the piece reads at a glance), the ghost (where it will land) BR_LOW.
 *
 * Board: one 12-bit mask per row; tetrominoes: 4x4-bit masks in PROGMEM.
 */
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace blocks {

#define FALL_START_MS 600
#define FALL_STEP_MS 50
#define FALL_MIN_MS 90
#define SOFT_DROP_MS 40
#define LINES_PER_LEVEL 6
#define FLASH_MS 320
#define LOCK_MS 400    // a landed piece settles after this (or a fall step, if longer)...
#define LOCK_MOVES 15  // ...each slide or turn starting it again, this many times a piece

/* bit index = row*4 + col (row 0 on top). Order: I, O, T, S, Z, J, L. */
static const uint16_t TETROMINOES[7][4] PROGMEM = {
  { 0x00F0, 0x4444, 0x0F00, 0x2222 },  // I
  { 0x0066, 0x0066, 0x0066, 0x0066 },  // O
  { 0x0072, 0x0262, 0x0270, 0x0232 },  // T
  { 0x0036, 0x0462, 0x0036, 0x0462 },  // S
  { 0x0063, 0x0264, 0x0063, 0x0264 },  // Z
  { 0x0071, 0x0226, 0x0470, 0x0322 },  // J
  { 0x0074, 0x0622, 0x0170, 0x0223 },  // L
};

/* ---- sound ---- */
const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(55), NT(G6, 2), NT(B6, 2), NT(D7, 2), NT(B6, 2), NT(C7, 2), NT(E7, 2), NT(G7, 4),
    RS(1), NT(FS7, 2), NT(D7, 2), NT(G7, 6), TUNE_END};
const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(90), NT(B6, 2), NT(G6, 2), NT(DS6, 2), NT(D6, 4), NT(B5, 3), NT(G5, 8), TUNE_END};

static const Sfx FX_MOVE[] PROGMEM = {{2400, 2400, 8, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_ROTATE[] PROGMEM = {{2700, 3300, 14, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_LOCK[] PROGMEM = {{1400, 500, 40, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_LINES[4][6] PROGMEM = {
    {{2000, 2000, 45, SFX_TONE}, {2600, 2600, 80, SFX_TONE}, {0, 0, 0, 0}},
    {{2000, 2000, 40, SFX_TONE}, {2500, 2500, 40, SFX_TONE}, {3000, 3000, 80, SFX_TONE}, {0, 0, 0, 0}},
    {{2000, 2000, 35, SFX_TONE}, {2400, 2400, 35, SFX_TONE}, {2800, 2800, 35, SFX_TONE},
     {3300, 3300, 90, SFX_TONE}, {0, 0, 0, 0}},
    {{1800, 1800, 35, SFX_TONE}, {2250, 2250, 35, SFX_TONE}, {2700, 2700, 35, SFX_TONE},
     {3400, 3400, 35, SFX_TONE}, {4000, 4000, 110, SFX_TONE}, {0, 0, 0, 0}},
};
static const Sfx FX_LEVEL[] PROGMEM = {{1800, 3600, 130, SFX_TONE}, {0, 0, 0, 0}};

/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  uint16_t board[MATRIX_H];  // bit x = cell (x, row) occupied
  uint8_t piece, rot;
  int8_t pieceX, pieceY;  // top-left of the 4x4 box (can be negative)
  uint16_t fallAcc;
  uint16_t lines;
  uint16_t flashMs;    // >0: full rows are flashing, the piece is gone
  uint16_t flashRows;  // bit y = row y is full
  bool softHeld;       // Down still held from the last piece: wait for a lift
  bool topOut;
  uint16_t restMs;     // landed this long (the lock delay)
  uint8_t lockMoves;   // slides and turns since this piece first landed
  uint8_t bag[7];      // the shuffled set the pieces come from...
  uint8_t bagLeft;     // ...and how many of it are still to come
};
GAME_POOL(Pool);

static uint8_t level() { return (uint8_t)(1 + P.lines / LINES_PER_LEVEL); }

static uint16_t fallMs() {
  uint16_t cut = (uint16_t)(FALL_STEP_MS * (level() - 1));
  return (cut + FALL_MIN_MS >= FALL_START_MS) ? FALL_MIN_MS : FALL_START_MS - cut;
}

static uint16_t shapeMask(uint8_t p, uint8_t r) {
  return pgm_read_word(&TETROMINOES[p][r]);
}

static bool collides(uint8_t r, int8_t nx, int8_t ny) {
  uint16_t m = shapeMask(P.piece, r);
  for (uint8_t i = 0; i < 16; i++) {
    if (m & ((uint16_t)1 << i)) {
      int8_t x = nx + (i & 3);
      int8_t y = ny + (i >> 2);
      if (x < 0 || x >= MATRIX_W || y >= MATRIX_H) return true;
      if (y >= 0 && (P.board[y] & ((uint16_t)1 << x))) return true;
    }
  }
  return false;
}

static int8_t landingY() {
  int8_t y = P.pieceY;
  while (!collides(P.rot, P.pieceX, y + 1)) y++;
  return y;
}

static void drawPiece(int8_t ox, int8_t oy, uint8_t v) {
  uint16_t m = shapeMask(P.piece, P.rot);
  for (uint8_t i = 0; i < 16; i++) {
    if (m & ((uint16_t)1 << i)) gfx::px(ox + (i & 3), oy + (i >> 2), v);
  }
}

static void draw() {
  gfx::clear();
  if (!P.flashMs) drawPiece(P.pieceX, landingY(), BR_LOW);  // ghost, under the rest
  bool on = (P.flashMs / 80) & 1;
  for (uint8_t y = 0; y < MATRIX_H; y++) {
    uint8_t v = (P.flashMs && (P.flashRows & (1 << y))) ? (on ? BR_MAX : BR_LOW) : BR_MID;
    for (uint8_t x = 0; x < MATRIX_W; x++) {
      if (P.board[y] & ((uint16_t)1 << x)) gfx::px(x, y, v);
    }
  }
  if (!P.flashMs) drawPiece(P.pieceX, P.pieceY, BR_MAX);
}

/* The next piece: from a shuffled set of the seven, a new set when it runs out (on 12 x 12
   a run of S and Z with no I in sight ended many rounds: found playing it, 2026-11-22). */
static uint8_t nextPiece() {
  if (P.bagLeft == 0) {
    for (uint8_t i = 0; i < 7; i++) P.bag[i] = i;
    for (uint8_t i = 6; i > 0; i--) {
      uint8_t j = (uint8_t)random(0, i + 1), t = P.bag[i];
      P.bag[i] = P.bag[j];
      P.bag[j] = t;
    }
    P.bagLeft = 7;
  }
  return P.bag[--P.bagLeft];
}

static void spawn() {
  P.piece = nextPiece();
  P.restMs = 0;
  P.lockMoves = 0;
  P.rot = 0;
  P.pieceX = 4;
  P.pieceY = 0;
  P.fallAcc = 0;
  P.softHeld = true;  // a held soft drop doesn't carry over to the new piece
  if (collides(P.rot, P.pieceX, P.pieceY)) P.topOut = true;
}

/* Remove the flashed rows, count them, speed up. */
static void removeRows() {
  uint8_t cleared = 0;
  uint8_t before = level();
  for (int8_t y = MATRIX_H - 1; y >= 0; y--) {
    if (P.board[y] == 0x0FFF) {
      cleared++;
      for (int8_t yy = y; yy > 0; yy--) P.board[yy] = P.board[yy - 1];
      P.board[0] = 0;
      y++;  // the rows above moved down: recheck this one
    }
  }
  P.lines += cleared;
  engine::score = P.lines;
  if (level() != before) sound::sfx(FX_LEVEL);
}

static void lockPiece() {
  uint16_t m = shapeMask(P.piece, P.rot);
  for (uint8_t i = 0; i < 16; i++) {
    if (m & ((uint16_t)1 << i)) {
      int8_t y = P.pieceY + (i >> 2);
      if (y >= 0) P.board[y] |= ((uint16_t)1 << (P.pieceX + (i & 3)));
    }
  }
  P.flashRows = 0;
  uint8_t n = 0;
  for (uint8_t y = 0; y < MATRIX_H; y++) {
    if (P.board[y] == 0x0FFF) {
      P.flashRows |= 1 << y;
      n++;
    }
  }
  if (n) {
    P.flashMs = FLASH_MS;
    sound::sfx(FX_LINES[n - 1]);
  } else {
    sound::sfx(FX_LOCK);
    spawn();
  }
}

/* A landed piece that moves gets its lock delay again (LOCK_MOVES times). */
static void moved() {
  if (P.restMs && P.lockMoves < LOCK_MOVES) {
    P.restMs = 0;
    P.lockMoves++;
  }
}

static void tryRotate(uint8_t turn) {  // 1 = right, 3 = left
  uint8_t newRot = (P.rot + turn) & 3;
  static const int8_t kicks[] = { 0, -1, 1, -2, 2 };
  for (uint8_t k = 0; k < sizeof(kicks); k++) {
    if (!collides(newRot, P.pieceX + kicks[k], P.pieceY)) {
      P.rot = newRot;
      P.pieceX += kicks[k];
      sound::sfx(FX_ROTATE);
      moved();
      return;
    }
  }
}

void reset() {
  for (uint8_t y = 0; y < MATRIX_H; y++) P.board[y] = 0;
  P.lines = 0;
  P.flashMs = 0;
  P.flashRows = 0;
  P.topOut = false;
  P.bagLeft = 0;
  spawn();
  P.softHeld = false;
  draw();
}

uint8_t frame() {
  if (P.flashMs) {  // rows flashing: the game waits (presses made now are dropped)
    input::pressed(BTN_ALL);
    input::repeated(BTN_ALL);
    P.flashMs = (P.flashMs > FRAME_MS) ? P.flashMs - FRAME_MS : 0;
    if (!P.flashMs) {
      removeRows();
      spawn();
    }
    draw();
    return P.topOut ? GAME_LOSE : GAME_ON;
  }

  if (input::repeated(BTN_LEFT) && !collides(P.rot, P.pieceX - 1, P.pieceY)) {
    P.pieceX--;
    sound::sfx(FX_MOVE);
    moved();
  }
  if (input::repeated(BTN_RIGHT) && !collides(P.rot, P.pieceX + 1, P.pieceY)) {
    P.pieceX++;
    sound::sfx(FX_MOVE);
    moved();
  }
  if (input::pressed(BTN_A | BTN_UP)) tryRotate(1);
  if (input::pressed(BTN_B)) tryRotate(3);

  bool soft = input::held(BTN_DOWN);
  if (!soft) P.softHeld = false;
  uint16_t ms = fallMs();
  if (soft && !P.softHeld && ms > SOFT_DROP_MS) ms = SOFT_DROP_MS;

  if (collides(P.rot, P.pieceX, P.pieceY + 1)) {  // landed: it settles after the lock delay
    P.fallAcc = 0;
    P.restMs = (uint16_t)(P.restMs + FRAME_MS);
    uint16_t lockMs = ms < LOCK_MS ? LOCK_MS : ms;
    if (ms == SOFT_DROP_MS) lockMs = SOFT_DROP_MS;  // Down held down onto the stack: it settles at once, as before
    if (P.restMs >= lockMs || P.lockMoves >= LOCK_MOVES) {
      lockPiece();
      draw();
      return P.topOut ? GAME_LOSE : GAME_ON;
    }
  } else {
    P.restMs = 0;  // (slid off an edge: falling again)
    P.fallAcc += FRAME_MS;
    if (P.fallAcc >= ms) {
      P.fallAcc = 0;
      P.pieceY++;
    }
  }

  draw();
  return GAME_ON;
}

}  // namespace blocks

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "BLOCKS";
static const char LABEL[] PROGMEM = "LINES ";
/* Blocks: T piece falling onto a partial stack with holes */
static const uint16_t ICON[12] PROGMEM = {
  0x000, 0x038, 0x010, 0x000, 0x000, 0x000,
  0x000, 0x000, 0x6C6, 0xEF7, 0xBEF, 0x000
};

extern const GameDef GAME_BLOCKS = {blocks::reset, blocks::frame, NAME, LABEL, ICON,
                                    blocks::TUNE_INTRO, blocks::TUNE_LOSE, NULL, 0};
