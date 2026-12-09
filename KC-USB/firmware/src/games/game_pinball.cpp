/*
 * PINBALL — a 12 x 24 table; the screen shows 12 rows of it and the view
 * scrolls to keep the ball in sight (it rests at the bottom when the ball
 * is low, near the flippers).
 *
 * Left (D-pad) raises the left flipper while held, A the right one. Down
 * is the plunger: the ball waits in the lane on the right; hold Down to
 * charge (a bar lights under the lane), let go to launch, harder the
 * longer the hold. B nudges the ball: more than 3 nudges in 4 s is a TILT
 * (flippers dead until the ball drains). Up and Right do nothing. Three
 * balls; score attack.
 *
 * The ball is BR_MAX, the one thing at that light while it rolls (a
 * bumper's flash is the moment it is hit). The table: walls in a 24 x 12
 * bitmap (BR_MID); three bumpers (BR_HIGH, flash BR_MAX and kick the ball
 * away); three drop targets on the left wall (unlit: a slow blink from the
 * wall's BR_MID down to BR_LOW; lit BR_BRIGHT when hit: all three lit = a
 * bonus of 200 x a multiplier that grows with every set, and they reset).
 * Flippers are BR_HIGH (so a ball on one still shows), BR_LOW when a TILT
 * kills them, drawn down at rest and up when held: a flipper that goes up under
 * the ball kicks it up and toward the middle, harder toward the tip; a
 * flipper held up is a ramp the ball can rest on (cradle). The ball drains
 * through the gap between the flippers.
 *
 * Physics in 1/256 px: gravity, four substeps a frame (the speed cap keeps
 * a substep under half a cell, so the ball never skips a wall), bounces
 * that lose energy, slides down the flipper slopes.
 */
#include "display.h"
#include "engine.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace pinball {

#define TBL_W 12
#define TBL_H 24
#define LANE_X 11
#define LANE_REST_Y 19  // the row the ball rests on in the lane
#define GRAV 6          // 1/256 px per frame^2
#define VMAX 380        // 1/256 px per frame
#define SUBSTEPS 4
#define SLIDE 2         // per substep, on a slope
#define BUMP_R 371      // bumper radius, 1/256 px
#define BUMP_KICK 200
#define CHARGE_MAX_MS 500
#define V_PLUNGE_MIN 250  // even a tap of Down gets the ball out of the lane (190 fell back)
#define V_PLUNGE_MAX 340
#define STILL_KICK_MS 3000
#define AUTO_LAUNCH_MS 6000
#define TILT_WINDOW_MS 4000
#define SWING_FRAMES 5

enum : uint8_t { P_PLAY, P_DRAIN };

/* The walls, row by row (bit x = column x). Column 10 is the divider of
   the launch lane (column 11); (10, 2) is the gap the ball leaves the lane
   by; the left wall (column 0) carries the three targets.
        0123456789AB
   r0   ############
   r1   ##........##
   r2   #...........
   r3   #.........#.     ... to r16
   r17  #........##.     ... to r19, the lane's floor is r20
   r20  #........###     ... to r23: the drain below the flippers */
static const uint16_t TABLE[TBL_H] PROGMEM = {
    0xFFF, 0xC03, 0x001, 0x401, 0x401, 0x401, 0x401, 0x401, 0x401, 0x401, 0x401, 0x401,
    0x401, 0x401, 0x401, 0x401, 0x401, 0x601, 0x601, 0x601, 0xE01, 0xE01, 0xE01, 0xE01};

static const int8_t REST_H[3] PROGMEM = {20, 21, 22};  // flipper surface row, from the pivot
static const int8_t UP_H[3] PROGMEM = {21, 20, 19};
static const int16_t KICK_V[3] PROGMEM = {250, 305, 360};

static const int8_t BUMP_X[3] PROGMEM = {3, 7, 5};  // centers (pixel corners)
static const int8_t BUMP_Y[3] PROGMEM = {9, 9, 5};
static const int8_t TARGET_Y[3] PROGMEM = {11, 13, 15};  // on column 0

/* ---- sound ---- */
static const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(58), NT(E6, 2), NT(B6, 2), NT(E7, 2), NT(G7, 2), NT(FS7, 2), NT(E7, 2), NT(B6, 2),
    NT(D7, 2), NT(A6, 2), NT(FS6, 2), NT(A6, 2), NT(D7, 2), NT(E7, 4), NT(B6, 2), NT(E7, 8),
    TUNE_END};
static const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(80), NT(B6, 2), NT(G6, 2), NT(E6, 2), NT(DS6, 2), NT(E6, 3), NT(B5, 12), TUNE_END};
static const uint8_t TUNE_SET[] PROGMEM = {
    TEMPO(50), NT(G6, 2), NT(C7, 2), NT(E7, 2), NT(G7, 4), NT(E7, 2), NT(G7, 2), NT(C8, 10),
    TUNE_END};

static const Sfx FX_CLACK[] PROGMEM = {{3200, 2400, 10, SFX_TONE}, {1500, 900, 12, SFX_NOISE},
                                       {0, 0, 0, 0}};
static const Sfx FX_PLUNGE[] PROGMEM = {{700, 3300, 130, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_DRAIN[] PROGMEM = {{2600, 1000, 150, SFX_TONE}, {1000, 350, 170, SFX_TONE}, {400, 250, 120, SFX_NOISE},
                                       {0, 0, 0, 0}};
static const Sfx FX_TILT[] PROGMEM = {{260, 200, 90, SFX_NOISE}, {180, 140, 120, SFX_TONE},
                                      {260, 200, 90, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_TARGET[] PROGMEM = {{3700, 4300, 45, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_NUDGE[] PROGMEM = {{900, 600, 25, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_KICK[] PROGMEM = {{1200, 2200, 40, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_DING[3][2] PROGMEM = {
    {{2300, 1900, 45, SFX_TONE}, {0, 0, 0, 0}},
    {{2900, 2400, 45, SFX_TONE}, {0, 0, 0, 0}},
    {{3500, 3000, 45, SFX_TONE}, {0, 0, 0, 0}},
};

/* ---- state ---- */

static void addScore(uint16_t n) {
  uint32_t s = (uint32_t)engine::score + n;
  engine::score = s > 65535 ? 65535 : (uint16_t)s;
}

static inline int8_t restH(uint8_t i) { return (int8_t)pgm_read_byte(&REST_H[i]); }
static inline int8_t upH(uint8_t i) { return (int8_t)pgm_read_byte(&UP_H[i]); }

/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  int32_t bx, by, vx, vy;  // the ball, 1/256 px
  bool fUp[2];             // flippers: 0 left, 1 right
  uint8_t swing[2];
  bool kicked[2];
  bool tilt;
  uint8_t phase, ballsLeft, mult;
  bool charging;
  uint16_t phaseMs, pipsMs, chargeMs, stillMs, waitMs;
  uint32_t clockMs, nudgeT[4];
  uint8_t nudgeN;
  bool lit[3];
  uint8_t bumpFlash[3];
  uint8_t setFlash;
  int8_t view;  // top table row on screen, 0..12
  uint16_t viewAcc;
  int32_t pbx, pby;
  bool grounded;
};
GAME_POOL(Pool);

static inline int8_t flipY(uint8_t s, uint8_t i) { return P.fUp[s] ? upH(i) : restH(i); }

static bool flipperCell(int cx, int cy) {
  if (cx >= 1 && cx <= 3) return cy == flipY(0, cx - 1);
  if (cx >= 6 && cx <= 8) return cy == flipY(1, 8 - cx);
  return false;
}

static bool solid(int cx, int cy) {
  if (cx < 0 || cx >= TBL_W || cy < 0) return true;
  if (cy >= TBL_H) return false;
  if (flipperCell(cx, cy)) return true;
  return (pgm_read_word(&TABLE[cy]) >> cx) & 1;
}

static uint16_t isqrt(uint32_t n) {
  uint32_t r = 0, b = 1u << 30;
  while (b > n) b >>= 2;
  while (b) {
    if (n >= r + b) {
      n -= r + b;
      r = (r >> 1) + b;
    } else {
      r >>= 1;
    }
    b >>= 2;
  }
  return (uint16_t)r;
}

static inline int32_t iabs(int32_t v) { return v < 0 ? -v : v; }

static void limitSpeed() {
  P.vx = constrain(P.vx, -VMAX, VMAX);
  P.vy = constrain(P.vy, -VMAX, VMAX);
}

/* ---- the game's events ---- */
static void hitTarget(uint8_t i) {
  if (P.lit[i]) return;
  P.lit[i] = true;
  addScore(25);
  if (P.lit[0] && P.lit[1] && P.lit[2]) {
    addScore(200 * P.mult);
    if (P.mult < 5) P.mult++;
    P.lit[0] = P.lit[1] = P.lit[2] = false;
    P.setFlash = 40;
    sound::music(TUNE_SET);
  } else {
    sound::sfx(FX_TARGET);
  }
}

static void touchWall(int cx, int cy) {
  if (cx != 0) return;
  for (uint8_t i = 0; i < 3; i++) {
    if (cy == (int8_t)pgm_read_byte(&TARGET_Y[i])) hitTarget(i);
  }
}

/* The ball has come down on the top of solid cell (cx, cy): slopes push it. */
static void landed(int cx, int cy) {
  int row = cy - 1;  // the ball's row
  int dir = 0;
  if (flipperCell(cx, cy)) {
    uint8_t side = cx <= 4 ? 0 : 1;
    int toTip = side == 0 ? 1 : -1;
    dir = P.fUp[side] ? -toTip : toTip;  // down: to the tip; up: to the pivot
    if (solid(cx + dir, row)) dir = 0;
  } else {
    bool canL = !solid(cx - 1, row) && !solid(cx - 1, cy);
    bool canR = !solid(cx + 1, row) && !solid(cx + 1, cy);
    if (canL && canR) dir = cx < 5 ? 1 : -1;
    else if (canL) dir = -1;
    else if (canR) dir = 1;
  }
  P.vx += dir * SLIDE;
}

static void substep() {
  int32_t nx = P.bx + P.vx / SUBSTEPS;
  int cx = nx >> 8, cy = P.by >> 8;
  if (solid(cx, cy) || (cx == 10 && cy == 2 && P.vx > 0)) {  // (10, 2): the gate, one way
    if (P.vx > 12 || P.vx < -12) touchWall(cx, cy);
    P.bx = P.vx > 0 ? ((int32_t)cx << 8) - 1 : ((int32_t)(cx + 1) << 8);
    P.vx = -(P.vx * 5) / 8;
  } else {
    P.bx = nx;
  }
  int32_t ny = P.by + P.vy / SUBSTEPS;
  cx = P.bx >> 8;
  cy = ny >> 8;
  if (solid(cx, cy)) {
    if (P.vy > 0) {
      P.by = ((int32_t)cy << 8) - 1;
      landed(cx, cy);
      P.grounded = true;
      P.vy = -P.vy / 2;
      if (P.vy > -40) P.vy = 0;
    } else {
      P.by = (int32_t)(cy + 1) << 8;
      if (cx == LANE_X && cy <= 1 && !solid(LANE_X - 1, P.by >> 8)) {  // the arc at the lane's top
        /* The rise turns into a roll to the left. Until 2026-11-22 a quarter of the rise was kept
           (vy / 4), so the next substeps met the arc again and each time set vx from that smaller
           rise: the ball crept out only from a full charge, and a plunge under 0.5 s (and the
           6 s automatic launch) fell back down the lane. */
        int32_t up = -P.vy;
        P.vx = -(up * 3) / 4;
        P.vy = 0;
      } else {
        P.vy = -(P.vy * 3) / 4;
      }
    }
  } else {
    P.by = ny;
  }
}

static void bumpers() {
  for (uint8_t i = 0; i < 3; i++) {
    int32_t cxp = (int32_t)(int8_t)pgm_read_byte(&BUMP_X[i]) << 8;
    int32_t cyp = (int32_t)(int8_t)pgm_read_byte(&BUMP_Y[i]) << 8;
    int32_t dx = P.bx - cxp, dy = P.by - cyp;
    uint32_t d2 = (uint32_t)(dx * dx + dy * dy);
    if (d2 >= (uint32_t)BUMP_R * BUMP_R) continue;
    int32_t d = isqrt(d2);
    if (d < 1) {
      d = 1;
      dx = 1;
      dy = 0;
    }
    int32_t nx = cxp + dx * (BUMP_R + 10) / d, ny = cyp + dy * (BUMP_R + 10) / d;
    if (!solid(nx >> 8, ny >> 8)) {
      P.bx = nx;
      P.by = ny;
    }
    P.vx = (dx + random(-90, 91)) * BUMP_KICK / d;  // the jitter: a straight-up bounce would juggle the ball forever
    P.vy = dy * BUMP_KICK / d;
    P.bumpFlash[i] = 8;
    addScore(10);
    sound::sfx(FX_DING[i]);
  }
}

static void serve() {
  P.phase = P_PLAY;
  P.bx = ((int32_t)LANE_X << 8) + 128;
  P.by = ((int32_t)(LANE_REST_Y + 1) << 8) - 1;
  P.vx = P.vy = 0;
  P.tilt = false;
  P.nudgeN = 0;
  for (uint8_t i = 0; i < 4; i++) P.nudgeT[i] = 0;
  P.chargeMs = 0;
  P.charging = false;
  P.stillMs = 0;
  P.waitMs = 0;
  P.pipsMs = 1600;
  P.pbx = P.bx;
  P.pby = P.by;
}

static bool onLaneFloor() {
  return (P.bx >> 8) == LANE_X && (P.by >> 8) == LANE_REST_Y && P.vy > -20 && P.vy < 20;
}

static void launch(int32_t v) {
  P.vy = -v;
  P.vx = 0;
  P.chargeMs = 0;
  P.charging = false;
  P.waitMs = 0;
  sound::sfx(FX_PLUNGE);
}

static void tryKick(uint8_t s) {
  if (P.kicked[s] || P.swing[s] >= SWING_FRAMES) return;
  int cx = P.bx >> 8, cy = P.by >> 8;
  int i = s == 0 ? cx - 1 : 8 - cx;
  if (i < 0 || i > 2) return;
  if (cy < upH(i) - 3 || cy > restH(i)) return;
  if (cy >= upH(i)) P.by = ((int32_t)upH(i) << 8) - 1;  // the flipper sweeps it up from beneath
  int dir = s == 0 ? 1 : -1;
  P.vy = -(int32_t)(int16_t)pgm_read_word(&KICK_V[i]);
  P.vx = P.vx / 2 + dir * (40 + 35 * i);
  limitSpeed();
  P.kicked[s] = true;
  sound::sfx(FX_KICK);
}

static void eject() {
  for (uint8_t n = 0; n < 4 && P.by > 0 && solid(P.bx >> 8, P.by >> 8); n++) P.by -= 256;
}

static void flippers() {
  bool want[2] = {input::held(BTN_LEFT), input::held(BTN_A)};
  for (uint8_t s = 0; s < 2; s++) {
    bool up = want[s] && !P.tilt;
    if (up && !P.fUp[s]) {
      P.fUp[s] = true;
      P.swing[s] = 0;
      P.kicked[s] = false;
      sound::sfx(FX_CLACK);
    } else if (!up && P.fUp[s]) {
      P.fUp[s] = false;
      sound::sfx(FX_CLACK);
    }
    if (P.fUp[s]) {
      if (P.phase == P_PLAY) tryKick(s);
      if (P.swing[s] < 255) P.swing[s]++;
    }
  }
  if (P.phase == P_PLAY) eject();
}

static bool cradled() {
  int cx = P.bx >> 8, cy = P.by >> 8;
  for (uint8_t s = 0; s < 2; s++) {
    if (!P.fUp[s] || P.swing[s] < SWING_FRAMES) continue;
    int i = s == 0 ? cx - 1 : 8 - cx;
    if (i >= 0 && i <= 2 && cy >= upH(i) - 2 && cy <= upH(i)) return true;
  }
  return false;
}

static void nudge() {
  int32_t k = 40 + random(60);
  P.vx += random(2) ? k : -k;
  P.vy -= 30 + random(50);
  limitSpeed();
  sound::sfx(FX_NUDGE);
  P.nudgeT[P.nudgeN & 3] = P.clockMs;
  P.nudgeN++;
  if (P.nudgeN >= 4 && P.clockMs - P.nudgeT[P.nudgeN & 3] <= TILT_WINDOW_MS) {
    P.tilt = true;
    sound::sfx(FX_TILT);
  }
  if (P.nudgeN >= 8) P.nudgeN -= 4;
}

static void physics() {
  bool wasLane = onLaneFloor();
  if (wasLane) {  // the plunger
    if (input::held(BTN_DOWN)) {
      P.charging = true;
      P.chargeMs = (uint16_t)min<uint32_t>(input::heldMs(BTN_DOWN), CHARGE_MAX_MS);
      P.waitMs = 0;
    } else {
      P.waitMs += FRAME_MS;
      if (P.charging && input::released(BTN_DOWN)) {
        launch(V_PLUNGE_MIN + (int32_t)P.chargeMs * (V_PLUNGE_MAX - V_PLUNGE_MIN) / CHARGE_MAX_MS);
      } else if (P.waitMs >= AUTO_LAUNCH_MS) {
        launch(310);
      }
    }
  } else {
    P.chargeMs = 0;
    P.charging = false;
  }
  if (!P.tilt && input::pressed(BTN_B) && !wasLane) nudge();
  else input::pressed(BTN_B);

  if (wasLane && P.vy == 0) {
    P.pbx = P.bx;
    P.pby = P.by;
    return;
  }
  P.vy += GRAV;
  P.grounded = false;
  for (uint8_t i = 0; i < SUBSTEPS; i++) substep();
  limitSpeed();
  if (P.grounded) P.vx -= P.vx / 32;
  bumpers();

  /* a ball that sits still for 3 s is kicked, unless it rests on a flipper */
  int32_t moved = iabs(P.bx - P.pbx) + iabs(P.by - P.pby);
  P.pbx = P.bx;
  P.pby = P.by;
  if (moved < 6 && !cradled() && !onLaneFloor()) {
    P.stillMs += FRAME_MS;
    if (P.stillMs >= STILL_KICK_MS) {
      P.stillMs = 0;
      P.vy = -230;
      P.vx = random(2) ? 60 + random(60) : -60 - random(60);
      sound::sfx(FX_KICK);
    }
  } else {
    P.stillMs = 0;
  }

  if ((P.by >> 8) >= TBL_H - 1) {  // down the drain
    P.phase = P_DRAIN;
    P.phaseMs = 0;
    P.ballsLeft--;
    sound::sfx(FX_DRAIN);
  }
}

static void updateView() {
  int y = (int)(P.by >> 8);
  int lead = constrain(P.vy >> 6, -3, 3);
  int target = y >= 17 ? 12 : constrain(y + lead - 6, 0, TBL_H - 12);
  int diff = target - P.view;
  int row = y - P.view;
  P.viewAcc += FRAME_MS;
  if (diff == 0 || (iabs(diff) <= 1 && row >= 2 && row <= 9)) return;
  if (P.viewAcc >= (iabs(diff) >= 3 ? 20 : 50)) {
    P.viewAcc = 0;
    P.view += diff > 0 ? 1 : -1;
  }
}

static void draw() {
  gfx::clear();
  for (int8_t sy = 0; sy < MATRIX_H; sy++) {
    uint16_t row = pgm_read_word(&TABLE[P.view + sy]);
    for (int8_t x = 0; x < TBL_W; x++) {
      if ((row >> x) & 1) gfx::px(x, sy, BR_MID);
    }
  }
  gfx::px(10, 2 - P.view, BR_LOW);  // the one-way gate out of the lane
  for (uint8_t i = 0; i < 3; i++) {
    uint8_t v = P.lit[i] ? BR_BRIGHT : ((P.clockMs / 500) & 1) ? BR_LOW : BR_MID;
    if (P.setFlash && (P.setFlash / 4) % 2) v = BR_MAX;
    gfx::px(0, (int8_t)pgm_read_byte(&TARGET_Y[i]) - P.view, v);
  }
  for (uint8_t i = 0; i < 3; i++) {
    int8_t x = (int8_t)pgm_read_byte(&BUMP_X[i]) - 1;
    int8_t y = (int8_t)pgm_read_byte(&BUMP_Y[i]) - 1 - P.view;
    gfx::fillRect(x, y, 2, 2, P.bumpFlash[i] ? BR_MAX : BR_HIGH);
  }
  uint8_t fv = P.tilt ? BR_LOW : BR_HIGH;  // dead flippers are dim
  for (uint8_t i = 0; i < 3; i++) {
    gfx::px(1 + i, flipY(0, i) - P.view, fv);
    gfx::px(8 - i, flipY(1, i) - P.view, fv);
  }
  if (P.chargeMs) {  // the plunger pulled back: a light a step, full is BR_MAX
    static const uint8_t CHARGE_LV[4] = {BR_LOW, BR_MID, BR_HIGH, BR_MAX};
    gfx::px(LANE_X, LANE_REST_Y + 2 - P.view, CHARGE_LV[(uint32_t)P.chargeMs * 3 / CHARGE_MAX_MS]);
  }
  if (P.pipsMs) {
    for (uint8_t i = 0; i < P.ballsLeft; i++) gfx::px(2 + 2 * i, 0, BR_LOW);  // not BR_HIGH: that is a bumper
  }
  if (P.phase == P_PLAY) gfx::px(P.bx >> 8, (P.by >> 8) - P.view, BR_MAX);
}

void reset() {
  engine::score = 0;
  P.ballsLeft = 3;
  P.mult = 1;
  P.lit[0] = P.lit[1] = P.lit[2] = false;
  P.fUp[0] = P.fUp[1] = false;
  P.swing[0] = P.swing[1] = 0;
  P.kicked[0] = P.kicked[1] = false;
  for (uint8_t i = 0; i < 3; i++) P.bumpFlash[i] = 0;
  P.setFlash = 0;
  P.clockMs = 0;
  P.view = TBL_H - 12;
  P.viewAcc = 0;
  serve();
  draw();
}

uint8_t frame() {
  P.clockMs += FRAME_MS;
  for (uint8_t i = 0; i < 3; i++) {
    if (P.bumpFlash[i]) P.bumpFlash[i]--;
  }
  if (P.setFlash) P.setFlash--;
  if (P.pipsMs) P.pipsMs = P.pipsMs > FRAME_MS ? P.pipsMs - FRAME_MS : 0;

  flippers();
  if (P.phase == P_PLAY) {
    physics();
  } else {
    input::pressed(BTN_B);
    input::released(BTN_DOWN);
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= 900) {
      if (P.ballsLeft == 0) {
        draw();
        return GAME_LOSE;
      }
      serve();
    }
  }
  updateView();
  draw();
  return GAME_ON;
}

/* ---- for the tests ---- */
void testPlace(int32_t x, int32_t y, int32_t sx, int32_t sy) {
  P.phase = P_PLAY;
  P.ballsLeft = 3;
  P.bx = x;
  P.by = y;
  P.vx = sx;
  P.vy = sy;
  P.pbx = P.bx;
  P.pby = P.by;
  P.stillMs = 0;
  P.waitMs = 0;
  P.chargeMs = 0;
}
int32_t testBallX() { return P.bx; }
int32_t testBallY() { return P.by; }
int32_t testVx() { return P.vx; }
int32_t testVy() { return P.vy; }
int testView() { return P.view; }
int testBalls() { return P.ballsLeft; }
bool testTilt() { return P.tilt; }
bool testDrained() { return P.phase == P_DRAIN; }

}  // namespace pinball

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "PINBALL";
static const char LABEL[] PROGMEM = "SCORE ";
/* Pinball: a table with bumpers, a ball, the flippers */
static const uint16_t ICON[12] PROGMEM = {
  0x3FC, 0x402, 0x432, 0x5B2, 0x582, 0x41A,
  0x51A, 0x402, 0x40A, 0x61A, 0x332, 0x000
};

extern const GameDef GAME_PINBALL = {pinball::reset, pinball::frame, NAME, LABEL, ICON,
                                     pinball::TUNE_INTRO, pinball::TUNE_LOSE, 0, 0};
