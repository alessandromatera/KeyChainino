/*
 * SNAKE — the D-pad steers the snake to a heading; hold A to sprint
 * (double speed, double points). Pressing back into your own neck does
 * nothing, and a second press inside one step is queued, so a quick
 * U-turn (Up then Left) is two clean turns instead of a lost press.
 * Eat the food to grow; the snake speeds up as it grows. The edges wrap.
 * Hit your own body and the round is lost; grow to 48 segments to win.
 *
 * Levels: the head is BR_MAX, the body fades from BR_HIGH behind it to
 * BR_LOW at the tail (a gradient that shows which way it goes), the food
 * blinks BR_BRIGHT.
 *
 * Body: ring buffer of packed positions (x high nibble, y low), 1 byte
 * per segment.
 */
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace snake {

#define MAX_LEN 48
#define START_LEN 3
#define MOVE_START_MS 260
#define MOVE_MIN_MS 110
#define PULSE_MS 140

/* ---- sound ---- */
static const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(60), NT(A5, 2), NT(C6, 2), NT(E6, 2), NT(A6, 3), RS(1), NT(G6, 2), NT(E6, 2),
    NT(F6, 2), NT(D6, 2), NT(E6, 6), TUNE_END};
static const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(80), NT(E6, 2), NT(DS6, 2), NT(D6, 2), NT(CS6, 2), NT(A5, 4), NT(E5, 8), TUNE_END};
static const uint8_t TUNE_WIN[] PROGMEM = {
    TEMPO(60), NT(A5, 2), NT(CS6, 2), NT(E6, 2), NT(A6, 4), NT(E6, 2), NT(A6, 2), NT(CS7, 4),
    RS(1), NT(B6, 2), NT(E7, 2), NT(A7, 10), TUNE_END};

/* eat chirps, rising with the snake's length (one per 8 segments) */
#define N_EAT 6
static const Sfx FX_EAT[N_EAT][3] PROGMEM = {
    {{1500, 2000, 40, SFX_TONE}, {0, 0, 0, 0}}, {{1700, 2300, 40, SFX_TONE}, {0, 0, 0, 0}},
    {{1900, 2600, 40, SFX_TONE}, {0, 0, 0, 0}}, {{2200, 2900, 40, SFX_TONE}, {0, 0, 0, 0}},
    {{2500, 3300, 40, SFX_TONE}, {0, 0, 0, 0}}, {{2800, 3800, 40, SFX_TONE}, {0, 0, 0, 0}},
};
static const Sfx FX_DIE[] PROGMEM = {{900, 250, 140, SFX_NOISE}, {0, 0, 0, 0}};

static inline uint8_t pack(uint8_t x, uint8_t y) { return (x << 4) | y; }
static inline uint8_t px_(uint8_t p) { return p >> 4; }
static inline uint8_t py_(uint8_t p) { return p & 0x0F; }
/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  uint8_t body[MAX_LEN];
  uint8_t headIdx, len;
  uint8_t heading;  // 0 up, 1 right, 2 down, 3 left
  bool turnLatched; // one turn per move step
  int8_t queue[2];  // next headings, oldest first
  uint8_t queued;
  uint8_t food;
  bool foodHot;
  uint16_t moveMs, moveAcc, pulseAcc;
};
GAME_POOL(Pool);

static inline uint8_t seg(uint8_t k) { return P.body[(P.headIdx + MAX_LEN - k) % MAX_LEN]; }

static bool onBody(uint8_t pos) {
  for (uint8_t k = 0; k < P.len; k++) {
    if (seg(k) == pos) return true;
  }
  return false;
}

static void placeFood() {
  do {
    P.food = pack(random(0, MATRIX_W), random(0, MATRIX_H));
  } while (onBody(P.food));
  P.foodHot = true;
  P.pulseAcc = 0;
}

static void draw() {
  gfx::clear();
  if (P.foodHot) gfx::px(px_(P.food), py_(P.food), BR_BRIGHT);
  for (uint8_t k = P.len; k-- > 0;) {
    uint8_t lv = BR_MAX;
    if (k > 0) lv = BR_HIGH - (uint8_t)(((k - 1) * 2) / (P.len > 2 ? P.len - 2 : 1));
    gfx::px(px_(seg(k)), py_(seg(k)), lv);
  }
}

/* Take the oldest queued heading that is not a reversal or the same. */
static void takeTurn() {
  while (P.queued > 0 && !P.turnLatched) {
    int8_t h = P.queue[0];
    P.queue[0] = P.queue[1];
    P.queued--;
    if (h != P.heading && h != ((P.heading + 2) & 3)) {
      P.heading = h;
      P.turnLatched = true;
    }
  }
}

static uint8_t move() {
  P.turnLatched = false;

  int8_t x = px_(seg(0));
  int8_t y = py_(seg(0));
  switch (P.heading) {
    case 0: y--; break;
    case 1: x++; break;
    case 2: y++; break;
    case 3: x--; break;
  }
  if (x < 0) x = MATRIX_W - 1;
  else if (x >= MATRIX_W) x = 0;
  if (y < 0) y = MATRIX_H - 1;
  else if (y >= MATRIX_H) y = 0;

  uint8_t newPos = pack(x, y);
  bool growing = (newPos == P.food);

  /* Self collision; the cell the tail is leaving is free. */
  for (uint8_t k = 0; k < P.len; k++) {
    if (seg(k) == newPos && !(k == P.len - 1 && !growing)) {
      sound::sfx(FX_DIE);
      return GAME_LOSE;
    }
  }

  P.headIdx = (P.headIdx + 1) % MAX_LEN;
  P.body[P.headIdx] = newPos;
  if (growing) {
    P.len++;
    engine::score += input::held(BTN_A) ? 2 : 1;
    uint16_t cut = (uint16_t)(P.len - START_LEN) * 4;
    P.moveMs = MOVE_START_MS > MOVE_MIN_MS + cut ? MOVE_START_MS - cut : MOVE_MIN_MS;
    if (P.len >= MAX_LEN) return GAME_WIN;
    sound::sfx(FX_EAT[(P.len / 8) < N_EAT ? P.len / 8 : N_EAT - 1]);
    placeFood();
  }
  return GAME_ON;
}

void reset() {
  P.len = START_LEN;
  P.headIdx = P.len - 1;
  for (uint8_t i = 0; i < P.len; i++) P.body[i] = pack(4 + i, 6);  // tail (4,6) ... head (6,6)
  P.heading = 1;
  P.turnLatched = false;
  P.queued = 0;
  P.moveMs = MOVE_START_MS;
  P.moveAcc = 0;
  placeFood();
  draw();
}

uint8_t frame() {
  /* Remember each press (two fit in a step); the first applies at once,
     the next after the snake has moved. */
  int8_t want = input::heading();
  if (want >= 0 && P.queued < 2) P.queue[P.queued++] = want;
  takeTurn();

  P.moveAcc += input::held(BTN_A) ? 2 * FRAME_MS : FRAME_MS;  // A: sprint
  if (P.moveAcc >= P.moveMs) {
    P.moveAcc = 0;
    uint8_t r = move();
    if (r != GAME_ON) {
      draw();
      return r;
    }
  }

  P.pulseAcc += FRAME_MS;
  if (P.pulseAcc >= PULSE_MS) {
    P.pulseAcc = 0;
    P.foodHot = !P.foodHot;
  }
  draw();
  return GAME_ON;
}

}  // namespace snake

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "SNAKE";
static const char LABEL[] PROGMEM = "SCORE ";
/* Snake: winding body heading down, food dot bottom-left */
static const uint16_t ICON[12] PROGMEM = {
  0x000, 0x1FE, 0x100, 0x1FE, 0x002, 0x1FE,
  0x100, 0x100, 0x000, 0x004, 0x000, 0x000
};

extern const GameDef GAME_SNAKE = {snake::reset, snake::frame, NAME, LABEL, ICON,
                                   snake::TUNE_INTRO, snake::TUNE_LOSE, snake::TUNE_WIN, 0};
