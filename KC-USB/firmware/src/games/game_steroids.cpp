/*
 * STEROIDS — fly a ship among drifting rocks and shoot them. Left/Right
 * turn the ship one of 8 headings (a tap turns one step, held it keeps
 * turning); Up fires the thruster, and the ship keeps its speed (a slow
 * drag only); the screen wraps all round. A fires along the heading
 * (held, it repeats slowly). B is hyperspace: a random spot, with a one in
 * eight risk that it kills you. 3 lives. Clear the screen and the next
 * wave comes, with more and faster rocks.
 *
 * A big rock (a 2 x 2 block) breaks into two medium ones (2 pixels), a
 * medium into two small (1 pixel). Score: 10, 20, 50 for big, medium,
 * small. Positions and speeds are in 1/256 pixel.
 *
 * Levels: the ship BR_MAX with its nose (the heading) a dimmer BR_MID
 * pixel next to it, the only BR_MID there is; shots BR_BRIGHT; every rock
 * BR_HIGH, its size told by its shape (2 x 2, 2 pixels, 1 pixel); a BR_LOW
 * flame behind the ship while thrusting. The lives are BR_LOW pips on row
 * 0, shown only while a ship is new or has just been lost (everything
 * else draws over them): in play, whatever is lit is a rock, a shot or the
 * ship. A new ship is safe for 1.5 s (the nose blinks).
 */
#include "display.h"
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace steroids {

#define W MATRIX_W
#define SCALE 256
#define WORLD (W * SCALE)
#define MAX_ROCKS 24
#define MAX_SHOTS 3
#define SHOT_MS 45
#define SHOT_LIFE 9
#define FIRE_COOL_MS 260
#define FIRE_HELD_MS 330
#define VMAX 34
#define SAFE_FRAMES 75
#define HYPER_COOL 30

enum : uint8_t { P_PLAY, P_DEAD, P_CLEAR };

static const int8_t DX[8] PROGMEM = {0, 1, 1, 1, 0, -1, -1, -1};
static const int8_t DY[8] PROGMEM = {-1, -1, 0, 1, 1, 1, 0, -1};
static const int8_t AX[8] PROGMEM = {0, 2, 3, 2, 0, -2, -3, -2};  // thrust per frame
static const int8_t AY[8] PROGMEM = {-3, -2, 0, 2, 3, 2, 0, -2};
static const uint8_t ROCK_PTS[4] PROGMEM = {0, 50, 20, 10};

struct Rock {
  int16_t x, y, vx, vy;
  uint8_t size;   // 3 big, 2 medium, 1 small, 0 free
  uint8_t horiz;  // medium: lying flat
};
struct Shot {
  int8_t x, y, dx, dy;
  uint8_t life;  // 0 = free
};

/* ---- sound ---- */
static const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(60), NT(D6, 2), NT(A5, 2), NT(D6, 2), NT(F6, 2), NT(E6, 2), NT(A6, 2), NT(G6, 2),
    NT(D7, 6), TUNE_END};
static const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(95), NT(F6, 2), NT(E6, 2), NT(D6, 2), NT(A5, 3), NT(D6 - 12, 3), NT(D6, 9), TUNE_END};
static const uint8_t TUNE_WAVE[] PROGMEM = {
    TEMPO(55), NT(D6, 2), NT(F6, 2), NT(A6, 2), NT(D7, 6), TUNE_END};

static const Sfx FX_SHOT[] PROGMEM = {{3600, 1600, 35, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_BREAK[4][2] PROGMEM = {
    {{0, 0, 0, 0}, {0, 0, 0, 0}},
    {{2800, 1400, 55, SFX_NOISE}, {0, 0, 0, 0}},   // small
    {{1900, 700, 90, SFX_NOISE}, {0, 0, 0, 0}},    // medium
    {{1300, 300, 150, SFX_NOISE}, {0, 0, 0, 0}},   // big
};
static const Sfx FX_THRUST[] PROGMEM = {{3000, 2400, 45, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_HYPER[] PROGMEM = {{600, 3600, 120, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_DEATH[] PROGMEM = {{2600, 300, 200, SFX_TONE}, {1400, 200, 250, SFX_NOISE},
                                       {0, 0, 0, 0}};

static inline int8_t dxOf(uint8_t h) { return (int8_t)pgm_read_byte(&DX[h]); }
static inline int8_t dyOf(uint8_t h) { return (int8_t)pgm_read_byte(&DY[h]); }
static inline int8_t wrap(int8_t v) { return (int8_t)(((v % W) + W) % W); }
static inline int16_t wrapWorld(int16_t v) {
  while (v < 0) v += WORLD;
  while (v >= WORLD) v -= WORLD;
  return v;
}
/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  Rock rocks[MAX_ROCKS];
  Shot shots[MAX_SHOTS];
  int16_t px, py, vx, vy;
  uint8_t heading, lives, wave, phase, safe, hyperCool, dragN;
  bool thrusting;
  uint16_t shotAcc, fireCool, phaseMs;
};
GAME_POOL(Pool);

static inline int8_t shipX() { return (int8_t)(P.px >> 8); }
static inline int8_t shipY() { return (int8_t)(P.py >> 8); }

static bool rockCovers(const Rock& r, int8_t x, int8_t y) {
  int8_t dx = wrap(x - (r.x >> 8)), dy = wrap(y - (r.y >> 8));
  switch (r.size) {
    case 3: return dx < 2 && dy < 2;
    case 2: return r.horiz ? (dy == 0 && dx < 2) : (dx == 0 && dy < 2);
    case 1: return dx == 0 && dy == 0;
  }
  return false;
}

static int8_t rockAt(int8_t x, int8_t y) {
  for (uint8_t i = 0; i < MAX_ROCKS; i++) {
    if (P.rocks[i].size && rockCovers(P.rocks[i], x, y)) return i;
  }
  return -1;
}

static uint8_t rockCount() {
  uint8_t n = 0;
  for (uint8_t i = 0; i < MAX_ROCKS; i++) n += P.rocks[i].size != 0;
  return n;
}

static int16_t pickSpeed(uint8_t size) {
  int16_t sp = 8 + 4 * size + 3 * (P.wave < 6 ? P.wave : 6);
  return sp;
}

static void giveVelocity(Rock& r) {
  int16_t sp = pickSpeed(4 - r.size);
  do {
    r.vx = (int16_t)random(-sp, sp + 1);
    r.vy = (int16_t)random(-sp, sp + 1);
  } while (abs(r.vx) + abs(r.vy) < sp / 2 + 3);
}

static void addRock(uint8_t size, int16_t x, int16_t y) {
  for (uint8_t i = 0; i < MAX_ROCKS; i++) {
    if (P.rocks[i].size) continue;
    P.rocks[i].size = size;
    P.rocks[i].horiz = (uint8_t)random(2);
    P.rocks[i].x = x;
    P.rocks[i].y = y;
    giveVelocity(P.rocks[i]);
    return;
  }
}

static void newWave() {
  uint8_t n = 2 + P.wave;
  if (n > 6) n = 6;
  for (uint8_t i = 0; i < n; i++) {
    for (uint8_t tries = 0; tries < 30; tries++) {
      int8_t cx = (int8_t)random(W), cy = (int8_t)random(W);
      int8_t ddx = abs(wrap(cx - shipX() + 6) - 6), ddy = abs(wrap(cy - shipY() + 6) - 6);
      if (ddx >= 4 || ddy >= 4 || tries == 29) {
        addRock(3, cx * SCALE, cy * SCALE);
        break;
      }
    }
  }
}

static void spawnShip() {
  P.px = P.py = (W / 2) * SCALE;
  P.vx = P.vy = 0;
  P.heading = 0;
  P.safe = SAFE_FRAMES;
  P.hyperCool = 0;
}

void reset() {
  for (uint8_t i = 0; i < MAX_ROCKS; i++) P.rocks[i].size = 0;
  for (uint8_t i = 0; i < MAX_SHOTS; i++) P.shots[i].life = 0;
  P.lives = 3;
  P.wave = 0;
  P.phase = P_PLAY;
  P.dragN = 0;
  P.thrusting = false;
  P.shotAcc = P.fireCool = 0;
  spawnShip();
  newWave();
}

static void breakRock(uint8_t i) {
  Rock r = P.rocks[i];
  P.rocks[i].size = 0;
  uint32_t pts = engine::score + pgm_read_byte(&ROCK_PTS[r.size]);
  engine::score = pts > 65535 ? 65535 : pts;
  sound::sfx(FX_BREAK[r.size]);
  if (r.size > 1) {
    addRock(r.size - 1, r.x, r.y);
    addRock(r.size - 1, r.x + (r.horiz ? 0 : SCALE) , r.y + (r.horiz ? SCALE : 0));
  }
}

static void killShip() {
  P.phase = P_DEAD;
  P.phaseMs = 0;
  P.thrusting = false;
  sound::sfx(FX_DEATH);
}

static void fire() {
  for (uint8_t i = 0; i < MAX_SHOTS; i++) {
    if (P.shots[i].life) continue;
    P.shots[i].dx = dxOf(P.heading);
    P.shots[i].dy = dyOf(P.heading);
    P.shots[i].x = wrap(shipX() + P.shots[i].dx);
    P.shots[i].y = wrap(shipY() + P.shots[i].dy);
    P.shots[i].life = SHOT_LIFE;
    sound::sfx(FX_SHOT);
    int8_t r = rockAt(P.shots[i].x, P.shots[i].y);
    if (r >= 0) {
      breakRock(r);
      P.shots[i].life = 0;
    }
    return;
  }
}

static void shotsVsRocks() {
  for (uint8_t i = 0; i < MAX_SHOTS; i++) {
    if (!P.shots[i].life) continue;
    int8_t r = rockAt(P.shots[i].x, P.shots[i].y);
    if (r >= 0) {
      breakRock(r);
      P.shots[i].life = 0;
    }
  }
}

static void draw() {
  gfx::clear();
  if (P.safe || P.phase == P_DEAD) {
    for (uint8_t i = 0; i < P.lives; i++) gfx::px(i, 0, BR_LOW);
  }
  for (uint8_t i = 0; i < MAX_ROCKS; i++) {
    const Rock& r = P.rocks[i];
    if (!r.size) continue;
    int8_t cx = r.x >> 8, cy = r.y >> 8;
    for (uint8_t dy = 0; dy < 2; dy++) {
      for (uint8_t dx = 0; dx < 2; dx++) {
        if (rockCovers(r, wrap(cx + dx), wrap(cy + dy))) gfx::px(wrap(cx + dx), wrap(cy + dy), BR_HIGH);
      }
    }
  }
  for (uint8_t i = 0; i < MAX_SHOTS; i++) {
    if (P.shots[i].life) gfx::px(P.shots[i].x, P.shots[i].y, BR_BRIGHT);
  }
  int8_t sx = shipX(), sy = shipY();
  if (P.phase == P_DEAD) {  // a ring of sparks
    uint8_t rad = 1 + P.phaseMs / 120;
    if (rad < 6 && P.phaseMs < 700) {
      for (uint8_t h = 0; h < 8; h++) {
        gfx::px(wrap(sx + dxOf(h) * rad), wrap(sy + dyOf(h) * rad), (P.phaseMs / 40) & 1 ? BR_BRIGHT : BR_MID);
      }
    }
    return;
  }
  if (P.thrusting) gfx::px(wrap(sx - dxOf(P.heading)), wrap(sy - dyOf(P.heading)), BR_LOW);
  if (!P.safe || !((P.safe / 6) & 1)) gfx::px(wrap(sx + dxOf(P.heading)), wrap(sy + dyOf(P.heading)), BR_MID);
  gfx::px(sx, sy, BR_MAX);
}

uint8_t frame() {
  /* the rocks drift in every phase */
  for (uint8_t i = 0; i < MAX_ROCKS; i++) {
    if (!P.rocks[i].size) continue;
    P.rocks[i].x = wrapWorld(P.rocks[i].x + P.rocks[i].vx);
    P.rocks[i].y = wrapWorld(P.rocks[i].y + P.rocks[i].vy);
  }

  if (P.phase == P_DEAD) {
    input::pressed(BTN_ALL);
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= 1000) {
      if (P.lives == 0) { draw(); return GAME_LOSE; }
      spawnShip();
      P.phase = P_PLAY;
    }
    draw();
    return GAME_ON;
  }
  if (P.phase == P_CLEAR) {
    input::pressed(BTN_ALL);
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= 900) {
      P.wave++;
      newWave();
      P.phase = P_PLAY;
    }
    draw();
    for (uint8_t y = 0; y < W && y < P.phaseMs / 70; y++) gfx::hline(0, W - 1, y, BR_LOW);
    gfx::px(shipX(), shipY(), BR_MAX);
    return GAME_ON;
  }

  /* turn */
  if (input::repeated(BTN_RIGHT)) P.heading = (P.heading + 1) & 7;
  if (input::repeated(BTN_LEFT)) P.heading = (P.heading + 7) & 7;

  /* thrust, with inertia and a slow drag */
  P.thrusting = input::held(BTN_UP);
  if (P.thrusting) {
    P.vx += (int8_t)pgm_read_byte(&AX[P.heading]);
    P.vy += (int8_t)pgm_read_byte(&AY[P.heading]);
    P.vx = constrain(P.vx, -VMAX, VMAX);
    P.vy = constrain(P.vy, -VMAX, VMAX);
    if (!sound::busy()) sound::sfx(FX_THRUST);
  }
  if (++P.dragN >= 6) {
    P.dragN = 0;
    int16_t dxx = 1 + abs(P.vx) / 24, dyy = 1 + abs(P.vy) / 24;
    if (abs(P.vx) <= dxx) P.vx = 0; else P.vx -= P.vx > 0 ? dxx : -dxx;
    if (abs(P.vy) <= dyy) P.vy = 0; else P.vy -= P.vy > 0 ? dyy : -dyy;
  }
  P.px = wrapWorld(P.px + P.vx);
  P.py = wrapWorld(P.py + P.vy);

  /* hyperspace */
  if (P.hyperCool) P.hyperCool--;
  if (input::pressed(BTN_B) && P.hyperCool == 0) {
    P.hyperCool = HYPER_COOL;
    sound::sfx(FX_HYPER);
    P.px = (int16_t)random(W) * SCALE;
    P.py = (int16_t)random(W) * SCALE;
    if (random(8) == 0) {  // the risk
      killShip();
      if (P.lives) P.lives--;
      draw();
      return GAME_ON;
    }
  }

  /* fire */
  if (P.fireCool >= FRAME_MS) P.fireCool -= FRAME_MS; else P.fireCool = 0;
  bool aPress = input::pressed(BTN_A);
  if (P.fireCool == 0 && (aPress || input::held(BTN_A))) {
    fire();
    P.fireCool = aPress ? FIRE_COOL_MS : FIRE_HELD_MS;
  }

  /* shots fly */
  P.shotAcc += FRAME_MS;
  if (P.shotAcc >= SHOT_MS) {
    P.shotAcc = 0;
    for (uint8_t i = 0; i < MAX_SHOTS; i++) {
      if (!P.shots[i].life) continue;
      P.shots[i].x = wrap(P.shots[i].x + P.shots[i].dx);
      P.shots[i].y = wrap(P.shots[i].y + P.shots[i].dy);
      P.shots[i].life--;
    }
  }
  shotsVsRocks();

  /* rocks against the ship */
  if (P.safe) P.safe--;
  if (!P.safe) {
    if (rockAt(shipX(), shipY()) >= 0) {
      if (P.lives) P.lives--;
      killShip();
      draw();
      return GAME_ON;
    }
  }

  if (rockCount() == 0) {
    P.phase = P_CLEAR;
    P.phaseMs = 0;
    engine::score = engine::score > 65525 ? 65535 : engine::score + 10;
    sound::music(TUNE_WAVE);
  }
  draw();
  return GAME_ON;
}

}  // namespace steroids

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "STEROIDS";
static const char LABEL[] PROGMEM = "SCORE ";
/* Steroids: rocks above a ship with its nose */
static const uint16_t ICON[12] PROGMEM = {
  0x008, 0x000, 0x40C, 0x000, 0x0C0, 0x002,
  0x000, 0x220, 0x000, 0x040, 0x0E0, 0x000
};

extern const GameDef GAME_STEROIDS = {steroids::reset, steroids::frame, NAME, LABEL, ICON,
                                      steroids::TUNE_INTRO, steroids::TUNE_LOSE, NULL, 0};
