/*
 * BRICKS — Left/Right slide the paddle. The ball waits on it: A launches
 * (aim with the D-pad held at that moment). Hold B to catch the ball on
 * the paddle when it comes back; let go of B to throw it, the way the
 * D-pad is leaning (Left, Right or straight up). Four walls of rising
 * toughness; 3 balls. Clear the fourth wall to win.
 *
 * Levels: the paddle and the ball are BR_MAX, every brick BR_HIGH, and
 * each hit a tough brick takes puts its
 * light down a step, BR_MID then BR_LOW: you see it crack.
 * The wall fills the top five rows and nothing else is ever drawn there:
 * a pixel in those rows is a brick. The balls left show as BR_LOW pips in
 * the middle of the screen, only while a ball waits to be served or has
 * just been lost.
 */
#include "display.h"
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace bricks {

#define WALL_TOP 0
#define WALL_H 5
#define LIVES_Y 7
#define STALL_HITS 4  // paddle bounces without a brick before the game aims the ball
#define N_WALLS 4
#define BAR_Y (MATRIX_H - 1)
#define BAR_MS 40        // held, a pixel this often...
#define BAR_FIRST_MS 120  // ...after the press's own pixel and this long (engine::slide)
#define BALL_MIN_MS 60

/* The walls: hits each brick takes ('0' = none), row by row. */
static const char WALLS[N_WALLS][WALL_H][MATRIX_W + 1] PROGMEM = {
    {"111111111111", "111111111111", "111111111111", "111111111111", "111111111111"},
    {"222222222222", "111111111111", "111111111111", "011111111110", "111111111111"},
    {"322222222223", "111011110111", "211111111112", "111011110111", "010101010101"},
    {"333333333333", "202020202020", "323232323232", "202020202020", "011111111110"},
};
/* ms a pixel at each wall's start, 2 less every 4 hits down to BALL_MIN_MS. The frames are 20 ms: frame() carries what
   is left over to the next step, or 112, 98 and 84 would start as 120, 100 and 100. */
static const uint8_t BALL_BASE_MS[N_WALLS] PROGMEM = {128, 112, 98, 84};

enum : uint8_t { P_PLAY, P_LOST, P_CLEAR };

/* ---- sound ---- */
static const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(55), NT(E6, 2), NT(G6, 2), NT(C7, 2), NT(G6, 2), NT(A6, 2), NT(E7, 2), NT(D7, 2),
    NT(G6, 2), NT(C7, 6), TUNE_END};
static const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(85), NT(G6, 2), NT(E6, 2), NT(D6, 2), NT(B5, 3), NT(C6, 8), TUNE_END};
static const uint8_t TUNE_WIN[] PROGMEM = {
    TEMPO(60), NT(C6, 2), NT(E6, 2), NT(G6, 2), NT(C7, 4), NT(G6, 2), NT(C7, 2), NT(E7, 4),
    RS(1), NT(D7, 2), NT(G7, 2), NT(C8, 10), TUNE_END};
static const uint8_t TUNE_CLEAR[] PROGMEM = {
    TEMPO(60), NT(G6, 2), NT(B6, 2), NT(D7, 2), NT(G7, 6), TUNE_END};

static const Sfx FX_PADDLE[] PROGMEM = {{1500, 2300, 30, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_WALL[] PROGMEM = {{3200, 3200, 10, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_LAUNCH[] PROGMEM = {{1200, 2600, 45, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_CATCH[] PROGMEM = {{3000, 2000, 30, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_HARD[] PROGMEM = {{1400, 1000, 35, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_LOST[] PROGMEM = {{2600, 500, 120, SFX_TONE}, {500, 300, 160, SFX_NOISE},
                                      {0, 0, 0, 0}};
/* brick pings, rising from the wall's bottom row to its top */
static const Sfx FX_PING[WALL_H][2] PROGMEM = {
    {{2000, 2000, 35, SFX_TONE}, {0, 0, 0, 0}},
    {{2300, 2300, 35, SFX_TONE}, {0, 0, 0, 0}},
    {{2650, 2650, 35, SFX_TONE}, {0, 0, 0, 0}},
    {{3050, 3050, 35, SFX_TONE}, {0, 0, 0, 0}},
    {{3500, 3500, 35, SFX_TONE}, {0, 0, 0, 0}},
};

/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  uint8_t wall[WALL_H][MATRIX_W];  // hits left
  uint8_t bricksLeft;
  uint8_t barX, barW;  // left pixel, width (3, then 2)
  int8_t ballX, ballY, dirX, dirY;
  uint8_t lives, level, phase, stuckOff, sinceBrick;
  bool stuck, byB;  // waiting on the paddle; held there by B
  uint16_t ballMs, ballAcc, phaseMs, hitsLevel;
  engine::Slide bar;
};
GAME_POOL(Pool);

static void loadWall() {
  P.bricksLeft = 0;
  for (uint8_t y = 0; y < WALL_H; y++) {
    for (uint8_t x = 0; x < MATRIX_W; x++) {
      uint8_t h = pgm_read_byte(&WALLS[P.level][y][x]) - '0';
      P.wall[y][x] = h;
      if (h) P.bricksLeft++;
    }
  }
  P.barW = P.level >= 2 ? 2 : 3;
  if (P.barX > MATRIX_W - P.barW) P.barX = MATRIX_W - P.barW;
  P.hitsLevel = 0;
}

static void setSpeed() {
  uint16_t base = pgm_read_byte(&BALL_BASE_MS[P.level]);
  uint16_t cut = (P.hitsLevel / 4) * 2;
  P.ballMs = (base > BALL_MIN_MS + cut) ? base - cut : BALL_MIN_MS;
}

/* The ball waits on the paddle, in the middle. */
static void serve() {
  P.stuck = true;
  P.byB = false;
  P.stuckOff = P.barW / 2;
  P.ballAcc = 0;
  P.sinceBrick = 0;
  P.dirX = 0;
  P.dirY = -1;
}

static void launch() {
  int8_t d = input::dx();
  if (d == 0 && !P.byB) d = random(2) ? 1 : -1;  // A with no aim: any slant
  P.dirX = d;
  P.dirY = -1;
  P.stuck = false;
  P.ballAcc = 0;
  sound::sfx(FX_LAUNCH);
}

static bool hitBrick(int8_t x, int8_t y) {
  int8_t r = y - WALL_TOP;
  if (x < 0 || x >= MATRIX_W || r < 0 || r >= WALL_H || P.wall[r][x] == 0) return false;
  engine::score++;
  P.hitsLevel++;
  P.sinceBrick = 0;
  if (--P.wall[r][x] == 0) {
    P.bricksLeft--;
    sound::sfx(FX_PING[WALL_H - 1 - r]);
  } else {
    sound::sfx(FX_HARD);
  }
  setSpeed();
  return true;
}

static bool brickAt(int8_t x, int8_t y) {
  int8_t r = y - WALL_TOP;
  return x >= 0 && x < MATRIX_W && r >= 0 && r < WALL_H && P.wall[r][x] != 0;
}

/* Would a ball leaving (x, y) upward, leaning dx, meet a brick before it is
   back at the paddle's row? The same steps as moveBall(), nothing changed. */
static bool pathHits(int8_t x, int8_t y, int8_t dx) {
  int8_t dy = -1;
  for (uint8_t n = 0; n < 60; n++) {
    if (brickAt(x, y + dy) || brickAt(x + dx, y) || brickAt(x + dx, y + dy)) return true;
    int8_t nx = x + dx, ny = y + dy;
    if (nx < 0) { nx = 0; dx = 1; }
    else if (nx >= MATRIX_W) { nx = MATRIX_W - 1; dx = -1; }
    if (ny < 0) { ny = 0; dy = 1; }
    if (dy > 0 && ny >= BAR_Y) return false;
    x = nx;
    y = ny;
  }
  return false;
}

/* One ball step: brick bounces resolved by axis, then walls, paddle, floor. */
static void moveBall() {
  bool hitV = false, hitH = false;
  if (P.dirY != 0 && hitBrick(P.ballX, P.ballY + P.dirY)) {
    P.dirY = -P.dirY;
    hitV = true;
  }
  if (P.dirX != 0 && hitBrick(P.ballX + P.dirX, P.ballY)) {
    P.dirX = -P.dirX;
    hitH = true;
  }
  if (!hitV && !hitH && P.dirY != 0 && P.dirX != 0 && hitBrick(P.ballX + P.dirX, P.ballY + P.dirY)) {
    /* A brick met on its corner turns the ball up or down only. Until 2026-11-22 it turned both
       ways, straight back along its path: the ball came back to the very pixel of the paddle it
       left from, and pressing A once and touching nothing scored 47 (found playing it as a
       newcomer). Now an idle paddle loses its balls in 15-25 s. */
    P.dirY = -P.dirY;
  }
  if (P.bricksLeft == 0) {
    engine::score += 10;
    if (P.level == N_WALLS - 1) return;  // frame() sees the empty wall
    P.phase = P_CLEAR;
    P.phaseMs = 0;
    sound::music(TUNE_CLEAR);
    return;
  }

  int8_t nx = P.ballX + P.dirX, ny = P.ballY + P.dirY;
  bool tick = false;
  if (nx < 0) { nx = 0; P.dirX = 1; tick = true; }
  else if (nx >= MATRIX_W) { nx = MATRIX_W - 1; P.dirX = -1; tick = true; }
  if (ny < 0) { ny = 0; P.dirY = 1; tick = true; }
  if (tick && !sound::busy()) sound::sfx(FX_WALL);

  if (P.dirY > 0 && ny >= BAR_Y) {
    int8_t pix = nx - (int8_t)P.barX;
    int8_t under = P.ballX - (int8_t)P.barX;
    if ((pix < 0 || pix >= P.barW) && under >= 0 && under < P.barW) {
      /* Over the paddle's end but heading past it: it takes the corner and goes back up
         that way (it looked like a catch, and on 12 pixels a person plays by where the
         ball is: found playing as a newcomer, 2026-11-22). */
      pix = under;
      nx = P.ballX;
    }
    if (pix >= 0 && pix < P.barW) {
      ny = BAR_Y - 1;
      P.dirY = -1;
      if (P.barW == 3 && pix == 1) {
        if (P.dirX == 0) P.dirX = random(2) ? 1 : -1;  // middle keeps the heading
      } else {
        P.dirX = pix == 0 ? -1 : 1;  // the edges send it out that way
      }
      if (++P.sinceBrick >= STALL_HITS) {  // a rally that goes nowhere: send it at a brick
        int8_t first = random(2) ? 1 : -1, bestX = nx, bestD = first;
        bool found = false;
        for (uint8_t k = 0; k < 6 && !found; k++) {  // as it is, then a pixel to either side
          static const int8_t SHIFT[3] = {0, -1, 1};
          int8_t x = nx + SHIFT[k / 2], d = (k & 1) ? -first : first;
          if (x < 0 || x >= MATRIX_W || !pathHits(x, BAR_Y - 1, d)) continue;
          bestX = x;
          bestD = d;
          found = true;
        }
        if (!found) bestX = constrain(nx + first, 0, MATRIX_W - 1);  // none: off the lattice
        nx = bestX;
        P.dirX = bestD;
        P.sinceBrick = 0;
      }
      if (input::held(BTN_B)) {  // B down: it sticks
        P.stuck = true;
        P.byB = true;
        P.stuckOff = pix;
        sound::sfx(FX_CATCH);
      } else {
        sound::sfx(FX_PADDLE);
      }
    } else {
      P.ballX = nx;
      P.ballY = BAR_Y;
      P.phase = P_LOST;
      P.phaseMs = 0;
      P.lives--;
      sound::sfx(FX_LOST);
      return;
    }
  }
  P.ballX = nx;
  P.ballY = ny;
}

/* A brick's light: BR_HIGH whole, a step down for each hit it has taken
   (the hits it started with are this wall's, in WALLS). */
static uint8_t brickLevel(uint8_t x, uint8_t y) {
  uint8_t taken = (uint8_t)(pgm_read_byte(&WALLS[P.level][y][x]) - '0' - P.wall[y][x]);
  return (uint8_t)(BR_HIGH - taken);
}

static void draw() {
  gfx::clear();
  for (uint8_t y = 0; y < WALL_H; y++) {
    for (uint8_t x = 0; x < MATRIX_W; x++) {
      if (P.wall[y][x]) gfx::px(x, WALL_TOP + y, brickLevel(x, y));
    }
  }
  if (P.phase == P_CLEAR) {  // a sweep down the screen
    for (uint8_t y = 0; y < MATRIX_H && y < P.phaseMs / 60; y++) gfx::hline(0, 11, y, BR_LOW);
  }
  if (P.phase == P_LOST || (P.phase == P_PLAY && P.stuck && !P.byB)) {  // the balls left, this one included
    for (uint8_t i = 0; i < P.lives; i++) gfx::px(6 - P.lives + 2 * i, LIVES_Y, BR_LOW);
  }
  for (uint8_t i = 0; i < P.barW; i++) gfx::px(P.barX + i, BAR_Y, BR_MAX);
  if (P.phase == P_LOST) {
    if ((P.phaseMs / 100) & 1) gfx::px(P.ballX, P.ballY, BR_MAX);
  } else {
    gfx::px(P.ballX, P.ballY, BR_MAX);
  }
}

void reset() {
  P.barX = 5;
  P.lives = 3;
  P.level = 0;
  P.phase = P_PLAY;
  loadWall();
  setSpeed();
  serve();
  P.ballX = P.barX + P.stuckOff;
  P.ballY = BAR_Y - 1;
  draw();
}

uint8_t frame() {
  bool aPress = input::pressed(BTN_A);
  bool bLift = input::released(BTN_B);

  int8_t d = engine::slide(P.bar, BAR_FIRST_MS, BAR_MS);
  if (d > 0 && P.barX < MATRIX_W - P.barW) P.barX++;
  else if (d < 0 && P.barX > 0) P.barX--;

  if (P.phase == P_LOST) {
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= 800) {
      if (P.lives == 0) { draw(); return GAME_LOSE; }
      P.phase = P_PLAY;
      serve();
    }
  } else if (P.phase == P_CLEAR) {
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= 800) {
      P.level++;
      loadWall();
      setSpeed();
      P.phase = P_PLAY;
      serve();
    }
  } else if (P.stuck) {
    if (aPress || (P.byB && bLift)) launch();
  } else {
    P.ballAcc += FRAME_MS;
    if (P.ballAcc >= P.ballMs) {
      P.ballAcc -= P.ballMs;
      moveBall();
      if (P.phase == P_PLAY && P.bricksLeft == 0) { draw(); return GAME_WIN; }
    }
  }
  if (P.stuck) {
    P.ballX = P.barX + P.stuckOff;
    P.ballY = BAR_Y - 1;
  }
  draw();
  return GAME_ON;
}

}  // namespace bricks

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "BRICKS";
static const char LABEL[] PROGMEM = "SCORE ";
/* Bricks: the wall, the ball, the paddle */
static const uint16_t ICON[12] PROGMEM = {
  0xFFF, 0xFFF, 0xFFF, 0xFFF, 0x000, 0x000,
  0x020, 0x000, 0x000, 0x000, 0x070, 0x000
};

extern const GameDef GAME_BRICKS = {bricks::reset, bricks::frame, NAME, LABEL, ICON,
                                    bricks::TUNE_INTRO, bricks::TUNE_LOSE, bricks::TUNE_WIN, 0};
