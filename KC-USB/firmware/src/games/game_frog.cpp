/*
 * FROG — the D-pad hops the frog one cell that way (one hop per press;
 * holding doesn't repeat). Cross four lanes of traffic, rest on the
 * median, ride the logs over five lanes of river and hop into one of the
 * four bays along the top. All four bays filled: they open again and the
 * lanes start quicker than the last time. Three lives; no last crossing.
 *
 * A car on your cell squashes you, open water drowns you, and a log that
 * carries you off the edge sweeps you away. A bay can be used once, and
 * the top wall between the bays is solid (the hop is refused).
 * Each bay filled speeds up all the lanes (lanePct()).
 *
 * Score: a point for each new row on the way to a bay, ten for the bay. A
 * row counts once a bay: a lost life doesn't make it new again, so dying
 * never pays (it did: a round won with two lives lost beat a perfect one).
 *
 * Levels: the frog BR_MAX; cars BR_HIGH; logs BR_MID; the water and the
 * road dark; the wall along the top, the median and the start BR_LOW (the
 * banks), so the screen reads as two dark strips, each with its own things
 * moving across: the river's logs (ride them) and the road's cars (keep off
 * them). Open bays are dark notches in the wall, filled bays BR_BRIGHT.
 * Until 2026-11-22 the water and the wall were BR_LOW with the logs one
 * light above, two to four logs a lane, some gaps one cell: six lit rows the
 * owner could not read ("the upper part is a mess"). Now one log a lane, 5 to
 * 7 cells, so each lane is one bar sliding over the dark (short logs read as
 * a shimmering texture when lanes slide past each other).
 *
 * Lanes are 12-bit masks that rotate at their own speeds, each round
 * starting at a random rotation. Row 0 is the bays, 1-5 the river, 6 the
 * median, 7-10 the road, 11 the start.
 */
#include "display.h"
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace frog {

#define START_X 5
#define START_ROW (MATRIX_H - 1)
#define MEDIAN_ROW 6
#define N_BAYS 4
#define LIVES 3
#define SPEEDUP_PCT 8   // each bay filled: the lanes' steps 8 % shorter
#define LEVEL_PCT 12    // each four bays: the next four start 12 % shorter than these did (a breather, then quicker)
#define MIN_PCT 50      // never shorter than half
#define HOME_MS 700     // in the bay before the next frog
#define CLEAR_MS 1500   // the four bays blink before they open again

/* The bays' columns. */
static const uint8_t BAY_X[N_BAYS] PROGMEM = {1, 4, 7, 10};

/* Lane contents: cars on the road (rows 7-10), logs in the river (1-5);
   bit x = cell x. Bays, median and start hold nothing. */
static const uint16_t LANE_PATTERN[MATRIX_H] PROGMEM = {
    0x000,
    0x03F, 0x01F, 0x03F, 0x01F, 0x07F,  // one log a lane: 6, 5, 6, 5, 7 long
    0x000,
    0x111, 0x0C3, 0x041, 0x221,  // cars: three singles, a truck, two singles, ...
    0x000};
/* ms per cell at the start. Odd rows drive left, even rows right. */
static const uint16_t LANE_MS[MATRIX_H] PROGMEM = {0, 640, 480, 720, 540, 420,
                                                   0, 400, 300, 500, 260, 0};

enum : uint8_t { P_PLAY, P_DEAD, P_HOME };

/* ---- sound ---- */
static const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(58), NT(G6, 2), NT(B6, 2), NT(D7, 2), NT(G6, 2), NT(B6, 2), NT(D7, 2), NT(E7, 2),
    RS(1), NT(D7, 2), NT(B6, 2), NT(G6, 6), TUNE_END};
static const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(85), NT(D7, 2), NT(B6, 2), NT(G6, 2), NT(E6, 3), RS(1), NT(D6, 3), NT(G5, 9), TUNE_END};
static const uint8_t TUNE_WIN[] PROGMEM = {
    TEMPO(58), NT(G6, 2), NT(B6, 2), NT(D7, 2), NT(G7, 4), NT(D7, 2), NT(G7, 2), NT(B7, 4),
    RS(1), NT(A7, 2), NT(D7, 2), NT(B7, 2), NT(G7, 10), TUNE_END};
static const uint8_t TUNE_HOME[] PROGMEM = {
    TEMPO(55), NT(D6, 2), NT(G6, 2), NT(B6, 2), NT(D7, 6), TUNE_END};

static const Sfx FX_HOP[] PROGMEM = {{1800, 2700, 28, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_SQUASH[] PROGMEM = {{1200, 300, 60, SFX_NOISE}, {400, 200, 90, SFX_TONE},
                                        {0, 0, 0, 0}};
static const Sfx FX_SPLASH[] PROGMEM = {{2800, 900, 60, SFX_NOISE}, {900, 400, 120, SFX_NOISE},
                                        {0, 0, 0, 0}};

/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  uint16_t lane[MATRIX_H], laneAcc[MATRIX_H];
  int8_t frogX, frogY, bestRow;
  uint8_t lives, bays, phase;  // bays: bit i = bay i is filled
  uint16_t phaseMs;
  uint8_t level;  // how many times the four bays were filled
};
GAME_POOL(Pool);

static inline bool cellSet(int8_t x, int8_t y) {
  return (uint8_t)x < MATRIX_W && (uint8_t)y < MATRIX_H && (P.lane[y] & ((uint16_t)1 << x)) != 0;
}
static inline bool isRiver(int8_t y) { return y >= 1 && y <= 5; }
static inline bool isRoad(int8_t y) { return y >= 7 && y <= 10; }
static inline bool allHome() { return P.bays == (1 << N_BAYS) - 1; }
static inline uint8_t bayX(uint8_t i) { return pgm_read_byte(&BAY_X[i]); }

/* The lanes' step now, in % of LANE_MS. */
static uint8_t lanePct() {
  uint16_t cut = (uint16_t)(LEVEL_PCT * P.level + SPEEDUP_PCT * __builtin_popcount(P.bays));
  return cut > 100 - MIN_PCT ? MIN_PCT : (uint8_t)(100 - cut);
}

/* Is the frog's cell deadly? 0 = no, 1 = a car, 2 = water. */
static uint8_t hazard() {
  if (isRoad(P.frogY) && cellSet(P.frogX, P.frogY)) return 1;
  if (isRiver(P.frogY) && !cellSet(P.frogX, P.frogY)) return 2;
  return 0;
}

static void die(uint8_t how) {
  P.phase = P_DEAD;
  P.phaseMs = 0;
  sound::sfx(how == 1 ? FX_SQUASH : FX_SPLASH);
}

static void spawn() {
  P.frogX = START_X;
  P.frogY = START_ROW;
  P.phase = P_PLAY;
}

static void draw() {
  gfx::clear();
  gfx::hline(0, 11, 0, BR_LOW);  // the banks: the wall, the median, the start
  gfx::hline(0, 11, MEDIAN_ROW, BR_LOW);
  gfx::hline(0, 11, START_ROW, BR_LOW);
  bool dark = allHome() && ((P.phaseMs / 150) & 1);  // the four filled: they blink
  for (uint8_t i = 0; i < N_BAYS; i++) gfx::px(bayX(i), 0, ((P.bays >> i) & 1) && !dark ? BR_BRIGHT : BR_OFF);
  for (uint8_t r = 1; r < START_ROW; r++) {
    if (r == MEDIAN_ROW) continue;
    uint8_t lv = isRiver(r) ? BR_MID : BR_HIGH;
    for (uint8_t x = 0; x < MATRIX_W; x++) {
      if (P.lane[r] & ((uint16_t)1 << x)) gfx::px(x, r, lv);
    }
  }
  if (P.phase != P_DEAD || ((P.phaseMs / 100) & 1) == 0) gfx::px(P.frogX, P.frogY, BR_MAX);
}

void reset() {
  for (uint8_t r = 0; r < MATRIX_H; r++) {
    uint16_t p = pgm_read_word(&LANE_PATTERN[r]);
    uint8_t rot = random(0, 12);
    P.lane[r] = (uint16_t)(((p << rot) | (p >> (12 - rot))) & 0x0FFF);
    P.laneAcc[r] = 0;
  }
  P.lives = LIVES;
  P.bays = 0;
  P.bestRow = START_ROW;
  P.level = 0;
  P.phaseMs = 0;
  spawn();
  draw();
}

/* Try a hop; returns true if the frog moved. */
static void hop(int8_t h) {
  int8_t nx = P.frogX, ny = P.frogY;
  if (h == 0) ny--;
  else if (h == 2) ny++;
  else if (h == 1) nx++;
  else nx--;
  if ((uint8_t)nx >= MATRIX_W || ny > START_ROW) return;
  if (ny == 0) {  // only an empty bay takes you
    for (uint8_t i = 0; i < N_BAYS; i++) {
      if (bayX(i) == nx && !((P.bays >> i) & 1)) {
        P.bays |= 1 << i;
        P.frogX = nx;
        P.frogY = 0;
        engine::score += 10;
        P.phase = P_HOME;
        P.phaseMs = 0;
        sound::music(allHome() ? TUNE_WIN : TUNE_HOME);
        return;
      }
    }
    return;  // the wall
  }
  P.frogX = nx;
  P.frogY = ny;
  sound::sfx(FX_HOP);
  if (ny < P.bestRow) {
    P.bestRow = ny;
    engine::score++;
  }
  uint8_t hz = hazard();
  if (hz) die(hz);
}

static void shiftLane(uint8_t r) {
  uint16_t m = P.lane[r];
  bool right = !(r & 1);
  m = right ? (uint16_t)(((m << 1) | (m >> 11)) & 0x0FFF) : (uint16_t)(((m >> 1) | (m << 11)) & 0x0FFF);
  P.lane[r] = m;
  if (P.frogY == (int8_t)r && P.phase == P_PLAY) {
    if (isRiver(r)) {  // the log carries the frog
      P.frogX += right ? 1 : -1;
      if ((uint8_t)P.frogX >= MATRIX_W) {
        P.frogX = constrain(P.frogX, 0, MATRIX_W - 1);
        die(2);
        return;
      }
    }
    uint8_t hz = hazard();
    if (hz) die(hz);
  }
}

uint8_t frame() {
  int8_t h = input::heading();

  if (P.phase == P_DEAD) {
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= 900) {
      if (--P.lives == 0) {
        draw();
        return GAME_LOSE;
      }
      spawn();
    }
    draw();
    return GAME_ON;
  }
  if (P.phase == P_HOME) {
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= (allHome() ? CLEAR_MS : HOME_MS)) {
      if (allHome()) {  // the bays open again, the lanes quicker
        P.bays = 0;
        if (P.level < 255) P.level++;
      }
      P.bestRow = START_ROW;  // the way to the next bay: its rows count again
      spawn();
    }
    draw();
    return GAME_ON;
  }

  if (h >= 0) hop(h);

  uint8_t pct = lanePct();
  for (uint8_t r = 1; r < START_ROW && P.phase == P_PLAY; r++) {
    uint16_t ms = pgm_read_word(&LANE_MS[r]);
    if (!ms) continue;
    P.laneAcc[r] += FRAME_MS;
    if (P.laneAcc[r] >= (uint32_t)ms * pct / 100) {
      P.laneAcc[r] = 0;
      shiftLane(r);
    }
  }
  draw();
  return GAME_ON;
}

}  // namespace frog

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "FROG";
static const char LABEL[] PROGMEM = "SCORE ";
/* Frog: single-dot frog at the bottom, traffic above */
static const uint16_t ICON[12] PROGMEM = {
  0x000, 0x0C6, 0x000, 0x618, 0x000, 0x0C3,
  0x000, 0xC60, 0x000, 0x000, 0x020, 0x000
};

extern const GameDef GAME_FROG = {frog::reset, frog::frame, NAME, LABEL, ICON,
                                  frog::TUNE_INTRO, frog::TUNE_LOSE, NULL, 0};
