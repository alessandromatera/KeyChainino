/*
 * MUNCHER — a maze-chase. The D-pad names the heading you crawl along;
 * a press is remembered and taken at the first cell where that turn is
 * open (press as you approach a corner and you turn the moment it opens).
 * Eat every dot to clear the maze. Chasers hunt you and cost a life
 * (three) on contact; a bright pellet in two corners turns them timid for
 * a few seconds, and then you can eat them. A wall just stops you, it is
 * never fatal. Each cleared maze loads the next layout, faster, and from
 * the second one there are two chasers: the HUNTER heads straight for you,
 * the LURKER aims a few cells ahead of where you are going.
 *
 * Levels (walls BR_MID and dots BR_LOW were too alike; walls brighter,
 * with the chasers blinking, docs/muncher-lights/options.png): walls BR_HIGH,
 * dots BR_LOW, pellets blinking BR_MAX/BR_LOW; the chasers blink BR_MAX and
 * off (BR_HIGH would be the walls' light), the hunter in a quick flicker,
 * the lurker slowly; a
 * timid chaser blinks BR_LOW/BR_HIGH, faster; you BR_MAX, steady. The LEDs
 * draw about 12 mA at a maze's start (5 before). The mazes are symmetric left to right, with loops and no
 * dead ends (checked by the tests: every open cell can be reached).
 */
#include "display.h"
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace muncher {

#define N_MAZES 3
#define HUNTER_ON_MS 160     // the hunter: on this long, then off...
#define HUNTER_OFF_MS 80     // ...this long (a quick flicker)
#define LURKER_ON_MS 400     // the lurker: a slow blink
#define LURKER_OFF_MS 200
#define PLAYER_X 0
#define PLAYER_Y 0
#define LIVES 3
#define MOVE_START_MS 300
#define MOVE_MIN_MS 170
#define MOVE_STEP_MS 20
#define CHASE_START_MS 400
#define CHASE_MIN_MS 190
#define CHASE_STEP_MS 30
#define FRIGHT_START_MS 7000
#define FRIGHT_MIN_MS 3000
#define FRIGHT_STEP_MS 800
#define BREATHER_MS 1500
#define TURN_BUFFER_STEPS 5

/* Walls, bit x of row y. */
static const uint16_t MAZE[N_MAZES][MATRIX_H] PROGMEM = {
  {0x000, 0x696, 0x696, 0x000, 0x59A, 0x402, 0x59A, 0x000, 0x696, 0x696, 0x000, 0x000},
  {0x000, 0x70E, 0x060, 0x50A, 0x56A, 0x108, 0x462, 0x108, 0x56A, 0x50A, 0x000, 0x000},
  {0x000, 0x79E, 0x402, 0x59A, 0x108, 0xD6B, 0x000, 0x56A, 0x50A, 0x59A, 0x000, 0x000},
};

enum : uint8_t { P_PLAY, P_HIT, P_CLEAR };

struct Chaser {
  int8_t x, y, sx, sy;  // position and home
  int8_t last;          // last heading, -1 none
  uint16_t freeze;      // ms before it moves (after a spawn)
  uint16_t acc;
};

/* ---- sound ---- */
static const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(62), NT(D6, 2), NT(F6, 2), NT(A6, 2), NT(D7, 3), RS(1), NT(C7, 2), NT(A6, 2),
    NT(AS6, 2), NT(G6, 2), NT(A6, 6), TUNE_END};
static const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(75), NT(A6, 2), NT(F6, 2), NT(D6, 2), NT(AS5, 3), RS(1), NT(G5, 3), NT(D5, 9), TUNE_END};
static const uint8_t TUNE_CLEAR[] PROGMEM = {
    TEMPO(55), NT(D6, 2), NT(A6, 2), NT(F6, 2), NT(D7, 2), NT(A6, 2), NT(F7, 5), TUNE_END};

static const Sfx FX_DOT[] PROGMEM = {{2500, 2700, 14, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_PELLET[] PROGMEM = {{700, 3400, 130, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_CHASER[] PROGMEM = {{3600, 1400, 70, SFX_TONE}, {1400, 600, 60, SFX_NOISE},
                                        {0, 0, 0, 0}};
static const Sfx FX_DIE[] PROGMEM = {{2600, 1100, 150, SFX_TONE}, {1100, 300, 200, SFX_TONE},
                                     {0, 0, 0, 0}};

static const int8_t DX[4] PROGMEM = {0, 1, 0, -1};
static const int8_t DY[4] PROGMEM = {-1, 0, 1, 0};
static inline int8_t dxOf(uint8_t d) { return (int8_t)pgm_read_byte(&DX[d]); }
static inline int8_t dyOf(uint8_t d) { return (int8_t)pgm_read_byte(&DY[d]); }

/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  uint16_t dots[MATRIX_H];  // bit x = uneaten dot
  uint16_t pellets[MATRIX_H];
  uint8_t layout, level, lives, phase, nChasers;
  uint16_t dotsLeft, phaseMs, frightMs, moveMs, chaseMs, moveAcc, blinkMs;
  uint8_t eatChain;
  int8_t px, py, pendHeading, pendLife;
  uint8_t heading;
  Chaser ch[2];
};
GAME_POOL(Pool);

static inline bool cellOpen(int8_t x, int8_t y) {
  if ((uint8_t)x >= MATRIX_W || (uint8_t)y >= MATRIX_H) return false;
  return (pgm_read_word(&MAZE[P.layout][y]) & ((uint16_t)1 << x)) == 0;
}

/* The open cell nearest (tx, ty). */
static void nearestOpen(int8_t tx, int8_t ty, int8_t* ox, int8_t* oy) {
  int16_t best = 999;
  for (int8_t y = 0; y < MATRIX_H; y++) {
    for (int8_t x = 0; x < MATRIX_W; x++) {
      int16_t d = abs(x - tx) + abs(y - ty);
      if (cellOpen(x, y) && d < best) { best = d; *ox = x; *oy = y; }
    }
  }
}

static bool timid() { return P.frightMs > 0; }

static void newMaze() {
  P.layout = (P.layout + 1) % N_MAZES;
  P.dotsLeft = 0;
  for (uint8_t y = 0; y < MATRIX_H; y++) {
    P.dots[y] = (uint16_t)(~pgm_read_word(&MAZE[P.layout][y])) & 0x0FFF;
    P.pellets[y] = 0;
  }
  P.dots[PLAYER_Y] &= ~((uint16_t)1 << PLAYER_X);
  int8_t x, y;
  nearestOpen(MATRIX_W - 1, 0, &x, &y);
  P.pellets[y] |= (uint16_t)1 << x;
  nearestOpen(0, MATRIX_H - 1, &x, &y);
  P.pellets[y] |= (uint16_t)1 << x;
  for (uint8_t r = 0; r < MATRIX_H; r++) P.dotsLeft += __builtin_popcount(P.dots[r]);

  P.nChasers = P.level >= 1 ? 2 : 1;
  nearestOpen(MATRIX_W - 1, MATRIX_H - 1, &P.ch[0].sx, &P.ch[0].sy);
  nearestOpen(MATRIX_W / 2 - 1, MATRIX_H - 1, &P.ch[1].sx, &P.ch[1].sy);
  P.moveMs = MOVE_START_MS > MOVE_MIN_MS + P.level * MOVE_STEP_MS ? MOVE_START_MS - P.level * MOVE_STEP_MS
                                                              : MOVE_MIN_MS;
  P.chaseMs = CHASE_START_MS > CHASE_MIN_MS + P.level * CHASE_STEP_MS ? CHASE_START_MS - P.level * CHASE_STEP_MS
                                                                  : CHASE_MIN_MS;
}

static void placeAll() {
  P.px = PLAYER_X;
  P.py = PLAYER_Y;
  P.heading = 1;
  P.pendHeading = -1;
  P.moveAcc = 0;
  P.frightMs = 0;
  P.eatChain = 0;
  for (uint8_t i = 0; i < 2; i++) {
    P.ch[i].x = P.ch[i].sx;
    P.ch[i].y = P.ch[i].sy;
    P.ch[i].last = -1;
    P.ch[i].freeze = BREATHER_MS + i * 500;
    P.ch[i].acc = 0;
  }
}

static void draw() {
  gfx::clear();
  bool blink = (P.blinkMs / 160) & 1;
  const uint8_t wall = P.phase == P_CLEAR ? ((P.phaseMs / 120) & 1 ? BR_HIGH : BR_LOW) : BR_HIGH;
  const uint8_t pellet = blink ? BR_LOW : BR_MAX;
  for (uint8_t y = 0; y < MATRIX_H; y++) {
    const uint16_t w = pgm_read_word(&MAZE[P.layout][y]), dots = P.dots[y], pel = P.pellets[y] & dots;
    for (uint8_t x = 0; x < MATRIX_W; x++) {
      uint16_t b = (uint16_t)1 << x;
      if (w & b) gfx::px(x, y, wall);
      else if (pel & b) gfx::px(x, y, pellet);
      else if (dots & b) gfx::px(x, y, BR_LOW);
    }
  }
  for (uint8_t i = 0; i < P.nChasers; i++) {
    uint16_t on = i == 0 ? HUNTER_ON_MS : LURKER_ON_MS, off = i == 0 ? HUNTER_OFF_MS : LURKER_OFF_MS;
    uint8_t lv = P.blinkMs % (on + off) < on ? BR_MAX : BR_OFF;
    if (timid()) {
      bool fast = P.frightMs < 1500;
      lv = ((P.blinkMs / (fast ? 60 : 120)) & 1) ? BR_HIGH : BR_LOW;
    }
    gfx::px(P.ch[i].x, P.ch[i].y, lv);
  }
  if (P.phase != P_HIT || ((P.phaseMs / 100) & 1) == 0) gfx::px(P.px, P.py, BR_MAX);
}

static void sendHome(Chaser& c) {
  c.x = c.sx;
  c.y = c.sy;
  c.last = -1;
  c.freeze = BREATHER_MS;
  c.acc = 0;
}

/* Player and chaser i share a cell: returns true if the player was caught. */
static bool contact() {
  for (uint8_t i = 0; i < P.nChasers; i++) {
    if (P.ch[i].x != P.px || P.ch[i].y != P.py) continue;
    if (timid()) {
      engine::score += 10u << P.eatChain;
      if (P.eatChain < 3) P.eatChain++;
      sendHome(P.ch[i]);
      sound::sfx(FX_CHASER);
    } else {
      P.phase = P_HIT;
      P.phaseMs = 0;
      sound::sfx(FX_DIE);
      return true;
    }
  }
  return false;
}

static void movePlayer() {
  bool armed = false;
  if (P.pendHeading >= 0) {
    if (cellOpen(P.px + dxOf(P.pendHeading), P.py + dyOf(P.pendHeading))) {
      P.heading = P.pendHeading;
      P.pendHeading = -1;
    } else {
      armed = true;
    }
  }
  int8_t nx = P.px + dxOf(P.heading), ny = P.py + dyOf(P.heading);
  if (!cellOpen(nx, ny)) return;  // a wall just stops you
  P.px = nx;
  P.py = ny;
  if (armed && --P.pendLife == 0) P.pendHeading = -1;
  uint16_t b = (uint16_t)1 << P.px;
  if (P.dots[P.py] & b) {
    P.dots[P.py] &= ~b;
    P.dotsLeft--;
    if (P.pellets[P.py] & b) {
      P.pellets[P.py] &= ~b;
      engine::score += 5;
      uint16_t f = FRIGHT_START_MS > FRIGHT_MIN_MS + P.level * FRIGHT_STEP_MS
                       ? FRIGHT_START_MS - P.level * FRIGHT_STEP_MS
                       : FRIGHT_MIN_MS;
      P.frightMs = f;
      P.eatChain = 0;
      sound::sfx(FX_PELLET);
    } else {
      engine::score++;
      sound::sfx(FX_DOT);
    }
  }
}

static void moveChaser(uint8_t i) {
  Chaser& c = P.ch[i];
  int8_t back = c.last >= 0 ? (c.last + 2) & 3 : -1;
  uint8_t cand[4], n = 0;
  for (uint8_t d = 0; d < 4; d++) {
    if ((int8_t)d != back && cellOpen(c.x + dxOf(d), c.y + dyOf(d))) cand[n++] = d;
  }
  if (n == 0 && back >= 0) cand[n++] = back;
  if (n == 0) return;

  /* Where it is heading for. */
  int8_t tx = P.px, ty = P.py;
  int16_t away = abs(c.x - P.px) + abs(c.y - P.py);
  if (i == 1 && away > 3) {  // the lurker aims 3 cells ahead of you
    tx = constrain(P.px + 3 * dxOf(P.heading), 0, MATRIX_W - 1);
    ty = constrain(P.py + 3 * dyOf(P.heading), 0, MATRIX_H - 1);
  }
  uint8_t odds = P.level + 3 < 8 ? P.level + 3 : 8;
  uint8_t pick;
  if (random(0, odds) == 0) {
    pick = cand[random(0, n)];  // a wrong turn now and then: it can be shaken off
  } else {
    pick = cand[0];
    int16_t bestD = timid() ? -1 : 32000;
    for (uint8_t k = 0; k < n; k++) {
      int16_t d = abs(c.x + dxOf(cand[k]) - tx) + abs(c.y + dyOf(cand[k]) - ty);
      if (timid() ? d > bestD : d < bestD) { bestD = d; pick = cand[k]; }
    }
  }
  c.x += dxOf(pick);
  c.y += dyOf(pick);
  c.last = pick;
}

void reset() {
  P.lives = LIVES;
  P.level = 0;
  P.phase = P_PLAY;
  P.phaseMs = P.blinkMs = 0;
  P.layout = (uint8_t)random(0, N_MAZES) + N_MAZES - 1;  // newMaze() steps on
  newMaze();
  placeAll();
  draw();
}

uint8_t frame() {
  int8_t want = input::heading();
  if (want >= 0) {
    P.pendHeading = want;
    P.pendLife = TURN_BUFFER_STEPS;
  }
  P.blinkMs += FRAME_MS;

  if (P.phase == P_HIT) {
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= 1000) {
      if (--P.lives == 0) {
        draw();
        return GAME_LOSE;
      }
      P.phase = P_PLAY;
      placeAll();
    }
    draw();
    return GAME_ON;
  }
  if (P.phase == P_CLEAR) {
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= 1000) {
      P.level++;
      P.phase = P_PLAY;
      newMaze();
      placeAll();
    }
    draw();
    return GAME_ON;
  }

  if (P.frightMs > FRAME_MS) P.frightMs -= FRAME_MS;
  else P.frightMs = 0;

  P.moveAcc += FRAME_MS;
  if (P.moveAcc >= P.moveMs) {
    P.moveAcc = 0;
    movePlayer();
    if (contact()) { draw(); return GAME_ON; }
    if (P.dotsLeft == 0) {
      engine::score += 20;
      P.phase = P_CLEAR;
      P.phaseMs = 0;
      sound::music(TUNE_CLEAR);
      draw();
      return GAME_ON;
    }
  }
  for (uint8_t i = 0; i < P.nChasers; i++) {
    if (P.ch[i].freeze) {
      P.ch[i].freeze = P.ch[i].freeze > FRAME_MS ? P.ch[i].freeze - FRAME_MS : 0;
      continue;
    }
    P.ch[i].acc += FRAME_MS;
    uint16_t period = timid() ? P.chaseMs + P.chaseMs / 2 : P.chaseMs;
    if (P.ch[i].acc >= period) {
      P.ch[i].acc = 0;
      moveChaser(i);
      if (contact()) break;
    }
  }
  draw();
  return GAME_ON;
}

/* For the tests: a pellet (not yet eaten) at (x, y); a chaser there. */
bool testPellet(int x, int y) { return (P.pellets[y] & P.dots[y]) >> x & 1; }
bool testChaser(int x, int y) {
  for (uint8_t i = 0; i < P.nChasers; i++)
    if (P.ch[i].x == x && P.ch[i].y == y) return true;
  return false;
}

}  // namespace muncher

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "MUNCHER";
static const char LABEL[] PROGMEM = "SCORE ";
/* Muncher: a chomping mouth with a bite notch, dot trail leading in */
static const uint16_t ICON[12] PROGMEM = {
  0x000, 0x1E0, 0x3F0, 0x038, 0x1F8, 0x3F1,
  0x3F8, 0x3F4, 0x1F0, 0x1E2, 0x000, 0x000
};

extern const GameDef GAME_MUNCHER = {muncher::reset, muncher::frame, NAME, LABEL, ICON,
                                     muncher::TUNE_INTRO, muncher::TUNE_LOSE, NULL, 0};
