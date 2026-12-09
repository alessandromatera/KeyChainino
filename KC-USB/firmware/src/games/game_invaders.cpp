/*
 * INVADERS — Left/Right move the cannon (a tap steps, held it runs), A
 * fires (held, it auto-fires at a limited rate), B is the smart bomb:
 * once a wave, it clears the lowest row of aliens. 3 lives.
 *
 * Twelve aliens (4 x 3) march side to side and step down at the edges;
 * the lower they get and the fewer remain, the faster they march and the
 * faster the marching beat (four low blips, in turn). Each wave starts
 * lower and quicker. The aliens drop shots, aimed at you half the time.
 * You lose if the formation reaches your row or the lives run out.
 *
 * Levels: the cannon BR_MAX, your shots BR_BRIGHT, every alien BR_HIGH
 * (what you shoot: GAMES.md; the rows still score 3, 2 and 1 from the top),
 * each row with its own BR_LOW feelers (up, sideways, down: the rows told
 * apart by shape); the aliens' shots are BR_BRIGHT with a BR_LOW tail above
 * them (yours have none). Nothing but aliens and shots is drawn above the
 * cannon's row. The status is on that row, under the cannon: the lives as
 * BR_LOW pips at the left, only while a wave starts and after a hit; the
 * bomb as a BR_LOW pip in the right corner while it is unused this wave.
 */
#include "display.h"
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace invaders {

#define COLS 4
#define ROWS 3
#define FXMAX 5  // the formation is 7 pixels wide
#define SHIP_Y (MATRIX_H - 1)
#define NUB_Y (SHIP_Y - 1)
#define MAX_SHOTS 2
#define MAX_EVIL 2
#define NONE 0xFF
#define SHOT_MS 60
#define SHIP_MS 90        // held, the cannon runs a pixel this often...
#define SHIP_FIRST_MS 120 // ...after the press's own pixel and this long (engine::slide)
#define FALL_MIN_MS 600   // an alien's shot takes at least this long to reach the cannon's nub
#define FIRE_TAP_MS 170   // between shots when tapping
#define FIRE_HELD_MS 300  // between shots when held
#define HIT_MS 900
#define CLEAR_MS 1000
#define GRACE_MS 1800  // a new wave doesn't shoot at once

enum : uint8_t { P_PLAY, P_HIT, P_CLEAR };

static const uint8_t ROW_PTS[ROWS] PROGMEM = {3, 2, 1};

/* ---- sound ---- */
static const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(58), NT(A5, 2), NT(E6, 2), NT(A5, 2), NT(E6, 2), NT(C6, 2), NT(G6, 2), NT(E6, 2),
    NT(A6, 6), TUNE_END};
static const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(90), NT(A6, 2), NT(F6, 2), NT(D6, 2), NT(A5, 3), NT(D6, 3), NT(A5, 10), TUNE_END};
static const uint8_t TUNE_CLEAR[] PROGMEM = {
    TEMPO(60), NT(A5, 2), NT(C6, 2), NT(E6, 2), NT(A6, 2), NT(E6, 2), NT(A6, 6), TUNE_END};

static const Sfx FX_BEAT[4][2] PROGMEM = {
    {{820, 820, 30, SFX_TONE}, {0, 0, 0, 0}},
    {{660, 660, 30, SFX_TONE}, {0, 0, 0, 0}},
    {{740, 740, 30, SFX_TONE}, {0, 0, 0, 0}},
    {{560, 560, 30, SFX_TONE}, {0, 0, 0, 0}},
};
static const Sfx FX_SHOT[] PROGMEM = {{3400, 1700, 40, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_HIT[] PROGMEM = {{2200, 700, 55, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_EVIL[] PROGMEM = {{1100, 800, 40, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_BOMB[] PROGMEM = {{2800, 400, 220, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_DEAD[] PROGMEM = {{2400, 300, 200, SFX_TONE}, {900, 200, 250, SFX_NOISE},
                                      {0, 0, 0, 0}};

/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  uint16_t alive;  // bit (r * COLS + c) = alien alive
  int8_t fx, fy, dir;
  uint8_t shipX;
  uint8_t shots[MAX_SHOTS];  // x << 4 | y
  uint8_t evil[MAX_EVIL];
  uint16_t evilStep[MAX_EVIL];  // each shot's ms a row (slower when it starts close: FALL_MIN_MS)
  uint16_t evilAccs[MAX_EVIL];
  engine::Slide ship;
  uint8_t lives, wave, phase, beat, march;
  bool bombUsed, dying;
  uint16_t stepAcc, shotAcc, evilAcc, fireCool, evilMs, phaseMs, bombFlash, grace;
  int8_t bombY;
};
GAME_POOL(Pool);

static uint8_t aliveCount() {
  uint8_t n = 0;
  for (uint8_t i = 0; i < COLS * ROWS; i++) n += (P.alive >> i) & 1;
  return n;
}

static int8_t lowestRow() {
  for (int8_t r = ROWS - 1; r >= 0; r--) {
    if ((P.alive >> (r * COLS)) & ((1 << COLS) - 1)) return r;
  }
  return -1;
}

/* The march's pace. Until 2026-11-22 it was 80 + 40 a living alien, at least 110: a player with a
   person's reaction time (the simulator's bot) lost the first wave to the landing in 11-20 s nearly
   every time; with these, it clears one to three waves. */
static uint16_t stepInterval() {
  int16_t ms = 160 + 40 * (int16_t)aliveCount() - 35 * (int16_t)P.wave;
  return ms < 180 ? 180 : ms;
}

static void kill(uint8_t bit) {
  P.alive &= ~((uint16_t)1 << bit);
  engine::score += pgm_read_byte(&ROW_PTS[bit / COLS]);
}

static void newWave() {
  P.alive = (uint16_t)((1UL << (COLS * ROWS)) - 1);
  P.fx = 2;
  P.fy = 1 + (P.wave < 3 ? P.wave : 3);
  P.dir = 1;
  P.stepAcc = 0;
  P.bombUsed = false;
  P.grace = GRACE_MS;
  P.evilAcc = 0;
  P.evilMs = P.wave < 6 ? 1300 - 130 * P.wave : 520;
  for (uint8_t s = 0; s < MAX_SHOTS; s++) P.shots[s] = NONE;
  for (uint8_t s = 0; s < MAX_EVIL; s++) P.evil[s] = NONE;
}

/* A shot at (sx, sy) kills the alien there, if any. */
static bool tryHit(int8_t sx, int8_t sy) {
  int8_t rx = sx - P.fx, ry = sy - P.fy;
  if (rx < 0 || rx > 2 * (COLS - 1) || (rx & 1)) return false;
  if (ry < 0 || ry > 2 * (ROWS - 1) || (ry & 1)) return false;
  uint8_t bit = (ry / 2) * COLS + (rx / 2);
  if (!((P.alive >> bit) & 1)) return false;
  kill(bit);
  sound::sfx(FX_HIT);
  return true;
}

static void draw() {
  gfx::clear();
  if (P.phase == P_HIT || P.grace) {
    for (uint8_t i = 0; i < P.lives; i++) gfx::px(i, SHIP_Y, BR_LOW);
  }
  if (!P.bombUsed) gfx::px(MATRIX_W - 1, SHIP_Y, BR_LOW);
  for (uint8_t r = 0; r < ROWS; r++) {
    for (uint8_t c = 0; c < COLS; c++) {
      if (!((P.alive >> (r * COLS + c)) & 1)) continue;
      int8_t x = P.fx + 2 * c, y = P.fy + 2 * r;
      gfx::px(x, y, BR_HIGH);
      /* each row's own feelers, wiggling with the march */
      if (r == 0 && (P.march & 1)) gfx::lighten(x, y - 1, BR_LOW);
      if (r == 1) gfx::lighten(x + ((P.march & 1) ? 1 : -1), y, BR_LOW);
      if (r == 2 && !(P.march & 1)) gfx::lighten(x, y + 1, BR_LOW);
    }
  }
  if (P.bombFlash) gfx::hline(0, MATRIX_W - 1, P.bombY, (P.bombFlash / 40) & 1 ? BR_BRIGHT : BR_LOW);
  for (uint8_t s = 0; s < MAX_EVIL; s++) {
    if (P.evil[s] == NONE) continue;
    gfx::px(P.evil[s] >> 4, P.evil[s] & 15, BR_BRIGHT);
    gfx::lighten(P.evil[s] >> 4, (P.evil[s] & 15) - 1, BR_LOW);
  }
  for (uint8_t s = 0; s < MAX_SHOTS; s++) {
    if (P.shots[s] != NONE) gfx::px(P.shots[s] >> 4, P.shots[s] & 15, BR_BRIGHT);
  }
  if (P.phase == P_HIT) {
    if ((P.phaseMs / 80) & 1) return;  // the cannon blinks out
    if (P.phaseMs < 240) {
      for (int8_t d = -2; d <= 2; d++) gfx::lighten(P.shipX + d, NUB_Y - 1 + (d & 1), BR_BRIGHT);
    }
  }
  gfx::px(P.shipX, NUB_Y, BR_MAX);
  gfx::hline(P.shipX - 1, P.shipX + 1, SHIP_Y, BR_MAX);
}

void reset() {
  P.shipX = MATRIX_W / 2;
  P.lives = 3;
  P.wave = 0;
  P.phase = P_PLAY;
  P.dying = false;
  P.beat = P.march = 0;
  P.shotAcc = P.fireCool = P.bombFlash = 0;
  newWave();
  draw();
}

static void hitShip() {
  P.phase = P_HIT;
  P.phaseMs = 0;
  if (P.lives) P.lives--;
  if (P.lives == 0) P.dying = true;
  sound::sfx(FX_DEAD);
  for (uint8_t s = 0; s < MAX_EVIL; s++) P.evil[s] = NONE;
}

/* An alien fires: half the time from the column nearest the cannon. */
static void evilFire() {
  uint8_t cols[COLS], n = 0;
  for (uint8_t c = 0; c < COLS; c++) {
    if (((P.alive >> c) | (P.alive >> (c + 4)) | (P.alive >> (c + 8))) & 1) cols[n++] = c;
  }
  if (!n) return;
  uint8_t pick = cols[random(n)];
  if (random(2)) {
    int16_t best = 99;
    for (uint8_t i = 0; i < n; i++) {
      int16_t d = abs(P.fx + 2 * cols[i] - (int16_t)P.shipX);
      if (d < best) { best = d; pick = cols[i]; }
    }
  }
  int8_t r = ROWS - 1;
  while (r >= 0 && !((P.alive >> (r * COLS + pick)) & 1)) r--;
  if (r < 0) return;
  for (uint8_t s = 0; s < MAX_EVIL; s++) {
    if (P.evil[s] != NONE) continue;
    int8_t y = P.fy + 2 * r + 1;
    P.evil[s] = ((P.fx + 2 * pick) << 4) | y;
    /* Its pace: the wave's, but never so quick that it reaches the nub in under FALL_MIN_MS: from
       low aliens a shot used to come one row above the cannon and hit it 0.1 s later, quicker
       than anyone can see it and step aside (found playing it, 2026-11-22). */
    uint16_t ms = P.wave < 6 ? 150 - 12 * P.wave : 80;
    int8_t rows = NUB_Y - y;
    if (rows < 1) rows = 1;
    if (ms * rows < FALL_MIN_MS) ms = FALL_MIN_MS / rows;
    P.evilStep[s] = ms;
    P.evilAccs[s] = 0;
    if (!sound::busy()) sound::sfx(FX_EVIL);
    return;
  }
}

uint8_t frame() {
  if (P.phase == P_HIT) {
    input::pressed(BTN_ALL);
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= HIT_MS) {
      if (P.dying) { draw(); return GAME_LOSE; }
      P.phase = P_PLAY;
    }
    draw();
    return GAME_ON;
  }
  if (P.phase == P_CLEAR) {
    input::pressed(BTN_ALL);
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= CLEAR_MS) {
      P.wave++;
      newWave();
      P.phase = P_PLAY;
    }
    draw();
    for (uint8_t y = 0; y < MATRIX_H && y < P.phaseMs / 60; y++) gfx::hline(0, MATRIX_W - 1, y, BR_LOW);
    gfx::px(P.shipX, NUB_Y, BR_MAX);
    gfx::hline(P.shipX - 1, P.shipX + 1, SHIP_Y, BR_MAX);
    return GAME_ON;
  }

  /* the cannon: a press steps at once, held it runs */
  int8_t d = engine::slide(P.ship, SHIP_FIRST_MS, SHIP_MS);
  if (d > 0 && P.shipX < MATRIX_W - 2) P.shipX++;
  else if (d < 0 && P.shipX > 1) P.shipX--;

  /* fire: a press now, held at a limited rate */
  if (P.fireCool >= FRAME_MS) P.fireCool -= FRAME_MS; else P.fireCool = 0;
  bool aPress = input::pressed(BTN_A);
  if (P.fireCool == 0 && (aPress || input::held(BTN_A))) {
    for (uint8_t s = 0; s < MAX_SHOTS; s++) {
      if (P.shots[s] != NONE) continue;
      P.fireCool = aPress ? FIRE_TAP_MS : FIRE_HELD_MS;
      if (!tryHit(P.shipX, NUB_Y - 1)) {
        P.shots[s] = (P.shipX << 4) | (NUB_Y - 1);
        sound::sfx(FX_SHOT);
      }
      break;
    }
  }

  /* the smart bomb: once a wave, the lowest row */
  if (input::pressed(BTN_B) && !P.bombUsed && P.alive) {
    int8_t r = lowestRow();
    P.bombUsed = true;
    P.bombY = P.fy + 2 * r;
    P.bombFlash = 280;
    for (uint8_t c = 0; c < COLS; c++) {
      if ((P.alive >> (r * COLS + c)) & 1) kill(r * COLS + c);
    }
    sound::sfx(FX_BOMB);
  }
  if (P.bombFlash) P.bombFlash = P.bombFlash > FRAME_MS ? P.bombFlash - FRAME_MS : 0;

  /* your shots climb */
  P.shotAcc += FRAME_MS;
  if (P.shotAcc >= SHOT_MS) {
    P.shotAcc = 0;
    for (uint8_t s = 0; s < MAX_SHOTS; s++) {
      if (P.shots[s] == NONE) continue;
      int8_t sx = P.shots[s] >> 4, sy = (P.shots[s] & 15) - 1;
      if (sy < 0 || tryHit(sx, sy)) {
        P.shots[s] = NONE;
      } else {
        P.shots[s] = (sx << 4) | sy;
        for (uint8_t e = 0; e < MAX_EVIL; e++) {  // a shot meets a shot: yours wins
          if (P.evil[e] == P.shots[s]) { P.evil[e] = NONE; P.shots[s] = NONE; break; }
        }
      }
    }
  }

  /* the formation marches; the beat follows */
  P.stepAcc += FRAME_MS;
  if (P.alive && P.stepAcc >= stepInterval()) {
    P.stepAcc = 0;
    P.march++;
    if (!sound::busy()) sound::sfx(FX_BEAT[P.beat & 3]);
    P.beat++;
    int8_t nx = P.fx + P.dir;
    if (nx < 0 || nx > FXMAX) {
      P.dir = -P.dir;
      P.fy++;
      int8_t r = lowestRow();
      if (r >= 0 && P.fy + 2 * r >= NUB_Y) {
        P.lives = 0;
        hitShip();
        draw();
        return GAME_ON;
      }
    } else {
      P.fx = nx;
    }
    for (uint8_t s = 0; s < MAX_SHOTS; s++) {  // an alien stepping onto a shot: the shot wins
      if (P.shots[s] != NONE && tryHit(P.shots[s] >> 4, P.shots[s] & 15)) P.shots[s] = NONE;
    }
  }

  /* their shots */
  if (P.grace > FRAME_MS) {
    P.grace -= FRAME_MS;
  } else {
    P.grace = 0;
    P.evilAcc += FRAME_MS;
    if (P.evilAcc >= P.evilMs) {
      P.evilAcc = 0;
      evilFire();
    }
  }
  for (uint8_t s = 0; s < MAX_EVIL; s++) {
    if (P.evil[s] == NONE) continue;
    P.evilAccs[s] += FRAME_MS;
    if (P.evilAccs[s] < P.evilStep[s]) continue;
    P.evilAccs[s] = 0;
    {
      int8_t ex = P.evil[s] >> 4, ey = (P.evil[s] & 15) + 1;
      if (ey > SHIP_Y) { P.evil[s] = NONE; continue; }
      P.evil[s] = (ex << 4) | ey;
      if ((ey == NUB_Y && ex == P.shipX) || (ey == SHIP_Y && abs(ex - P.shipX) <= 1)) {
        hitShip();
        draw();
        return GAME_ON;
      }
    }
  }

  if (P.alive == 0) {
    P.phase = P_CLEAR;
    P.phaseMs = 0;
    engine::score += 10;
    sound::music(TUNE_CLEAR);
  }
  draw();
  return GAME_ON;
}

}  // namespace invaders

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "INVADERS";
static const char LABEL[] PROGMEM = "SCORE ";
/* Invaders: a crab-like alien */
static const uint16_t ICON[12] PROGMEM = {
  0x000, 0x000, 0x204, 0x108, 0x3FC, 0x6F6,
  0x7FE, 0x5FA, 0x50A, 0x198, 0x000, 0x000
};

extern const GameDef GAME_INVADERS = {invaders::reset, invaders::frame, NAME, LABEL, ICON,
                                      invaders::TUNE_INTRO, invaders::TUNE_LOSE, NULL, 0};
