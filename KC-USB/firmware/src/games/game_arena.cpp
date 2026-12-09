/*
 * ARENA — waves of enemies in a walled arena. The screen is the arena: a
 * BR_LOW border and a few pillars (a new layout every 3 waves).
 *
 * You (BR_MAX) walk 8 px/s with the D-pad (8 ways with two held), which also
 * sets your aim, shown by a BR_LOW pixel in front of you (it moves with you;
 * the border is BR_LOW too, and still). A fires a bullet
 * (BR_BRIGHT) along the aim every 220 ms; while A is down the aim is locked,
 * so you can strafe and keep firing. B dashes 3 px (the move direction, else
 * the aim), invulnerable meanwhile; 1.5 s cooldown, a BR_HIGH pip in the
 * bottom-left corner when it is ready.
 *
 * Enemies appear at the edges after a brief blink:
 *   chaser    BR_HIGH  walks toward you                       10
 *   shooter   BR_MID   keeps its distance, fires slow BR_MID shots; 2 hits  20
 *   splitter  BR_BRIGHT with a twitch down to BR_LOW (100 ms each 400 ms,
 *             2026-11-22: steady, it had the chaser's light and couldn't be
 *             told from one); splits into two chasers
 *             when hit                                            15 (+10 a half)
 *   big       BR_BRIGHT 2 x 2, every 5th wave, 8 hits, flashes  100
 * A wave clear pays 50 x wave. Waves bring more enemies, and faster ones.
 *
 * Three hearts (pips along the top border at a hit and at a wave's start). A
 * hit costs one and gives 1 s of blinking invulnerability; none left loses.
 * Pickups (dropped now and then, they fade): a heart (steady BR_BRIGHT),
 * a spread shot (blinking), 3 bullets for 8 s.
 *
 * B + A held is the engine's exit; nothing here needs both.
 */
#include "display.h"
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace arena {

#define MAX_E 14
#define MAX_PB 12
#define MAX_EB 8
#define MAX_HEARTS 3
#define MOVE_MS 125
#define SPLIT_TWITCH_MS 400  // a splitter dips to BR_LOW once in this...
#define SPLIT_DIP_MS 100     // ...for this long
#define MOVE_DIAG_MS 160
#define FIRE_MS 220
#define PB_MS 40
#define EB_MS 150
#define DASH_CD_MS 1500
#define DASH_LEN 3
#define INV_MS 1000
#define SPREAD_MS 8000
#define INTRO_MS 1500
#define CLEAR_MS 1400
#define WARN_MS 600
#define BIG_HP 8

enum : uint8_t { E_NONE, E_CHASER, E_SHOOTER, E_SPLITTER, E_BIG };
enum : uint8_t { PH_INTRO, PH_FIGHT, PH_CLEAR, PH_HOLD };  // HOLD: tests only (no spawns, no clear)
enum : uint8_t { PK_NONE, PK_HEART, PK_SPREAD };

struct Enemy {
  uint8_t type, hp, flash;
  int8_t x, y;
  uint16_t acc, shoot, warn;
};
struct Bullet {
  int8_t x, y, dx, dy;
  bool on;
};

static const int8_t DIRX[8] = {0, 1, 1, 1, 0, -1, -1, -1};
static const int8_t DIRY[8] = {-1, -1, 0, 1, 1, 1, 0, -1};

/* Pillars, bit x of row y, one layout per 3 waves. */
static const uint16_t LAYOUT[4][MATRIX_H] PROGMEM = {
    {0, 0, 0, 0x108, 0, 0, 0, 0, 0x108, 0, 0, 0},
    {0, 0, 0, 0, 0, 0x060, 0x060, 0, 0, 0, 0, 0},
    {0, 0, 0, 0, 0x108, 0x108, 0x108, 0x108, 0, 0, 0, 0},
    {0, 0, 0, 0x0F0, 0, 0, 0, 0, 0x0F0, 0, 0, 0},
};

/* ---- sound ---- */
static const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(70), NT(E6, 2), NT(E6, 1), RS(1), NT(G6, 2), NT(B6, 2), NT(A6, 2), NT(E7, 6), TUNE_END};
static const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(80), NT(B6, 2), NT(G6, 2), NT(E6, 2), NT(B5, 3), RS(1), NT(E5, 3), NT(E5, 9), TUNE_END};
static const uint8_t TUNE_WAVE[] PROGMEM = {
    TEMPO(55), NT(E6, 2), NT(G6, 2), NT(B6, 2), NT(E7, 3), NT(B6, 2), NT(E7, 6), TUNE_END};
static const Sfx FX_SHOT[] PROGMEM = {{3200, 1800, 22, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_HIT[] PROGMEM = {{1400, 1400, 25, SFX_TONE}, {900, 900, 20, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_DIE[] PROGMEM = {{2400, 700, 90, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_HURT[] PROGMEM = {{1200, 300, 120, SFX_NOISE}, {400, 200, 100, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_DASH[] PROGMEM = {{800, 3200, 70, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_PICK[] PROGMEM = {{2000, 2000, 35, SFX_TONE}, {3000, 3000, 55, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_BIG[] PROGMEM = {
    {300, 300, 90, SFX_TONE}, {0, 0, 20, SFX_TONE}, {300, 600, 90, SFX_TONE}, {600, 2400, 120, SFX_TONE},
    {0, 0, 0, 0}};

/* ---- helpers ---- */
static int sgn(int v) { return (v > 0) - (v < 0); }
static int absi(int v) { return v < 0 ? -v : v; }
static uint16_t dec(uint16_t v) { return v > FRAME_MS ? v - FRAME_MS : 0; }

/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  Enemy en[MAX_E];
  Bullet pb[MAX_PB], eb[MAX_EB];
  uint16_t pillar[MATRIX_H];
  int8_t px_, py_, aimX, aimY;
  uint8_t hearts, wave, phase, left_[4];  // left_: chasers, shooters, splitters, big
  uint16_t moveAcc, fireCd, pbAcc, ebAcc, dashCd, invMs, dashInv, heartsShow, spreadMs, phaseMs,
      spawnMs, animMs;
  uint8_t dashLeft;
  int8_t dashX, dashY;
  struct { uint8_t type; int8_t x, y; uint16_t ttl; } pick;
  bool dead;
  uint16_t shots;
};
GAME_POOL(Pool);

static bool solid(int x, int y) {
  if (x < 1 || y < 1 || x > 10 || y > 10) return true;
  return (P.pillar[y] >> x) & 1;
}
static int sizeOf(const Enemy& e) { return e.type == E_BIG ? 2 : 1; }
static bool covers(const Enemy& e, int x, int y) {
  int s = sizeOf(e);
  return x >= e.x && x < e.x + s && y >= e.y && y < e.y + s;
}
static int enemyAt(int x, int y, int skip, bool activeOnly) {
  for (int i = 0; i < MAX_E; i++)
    if (P.en[i].type && i != skip && (!activeOnly || !P.en[i].warn) && covers(P.en[i], x, y)) return i;
  return -1;
}
static bool fits(int s, int x, int y, int skip) {
  for (int j = 0; j < s; j++)
    for (int i = 0; i < s; i++) {
      if (solid(x + i, y + j)) return false;
      if (enemyAt(x + i, y + j, skip, false) >= 0) return false;
    }
  return true;
}
static int aimIndex() {
  for (int i = 0; i < 8; i++)
    if (DIRX[i] == P.aimX && DIRY[i] == P.aimY) return i;
  return 0;
}
static int enemiesAlive() {
  int n = 0;
  for (int i = 0; i < MAX_E; i++) n += P.en[i].type != 0;
  return n;
}
static int queued() { return P.left_[0] + P.left_[1] + P.left_[2] + P.left_[3]; }

static void addScore(int n) {
  int v = engine::score + n;
  engine::score = (uint16_t)(v > 65535 ? 65535 : v);
}

static void hurtPlayer() {
  if (P.invMs || P.dashInv || P.dead) return;
  P.hearts--;
  P.invMs = INV_MS;
  P.heartsShow = 1500;
  sound::sfx(FX_HURT);
  if (!P.hearts) P.dead = true;
}

static void shootEnemy(const Enemy& e) {
  int dx = P.px_ - e.x, dy = P.py_ - e.y;
  int ax = absi(dx), ay = absi(dy);
  int sx = ax * 2 >= ay ? sgn(dx) : 0, sy = ay * 2 >= ax ? sgn(dy) : 0;
  if (!sx && !sy) return;
  for (int i = 0; i < MAX_EB; i++)
    if (!P.eb[i].on) {
      int x = e.x + sx, y = e.y + sy;
      if (solid(x, y)) return;
      P.eb[i] = {(int8_t)x, (int8_t)y, (int8_t)sx, (int8_t)sy, true};
      return;
    }
}

static void maybeDrop(int x, int y) {
  if (P.pick.type || random(100) >= 14) return;
  if (solid(x, y)) return;
  P.pick.type = (P.hearts < MAX_HEARTS && random(2)) ? PK_HEART : PK_SPREAD;
  P.pick.x = (int8_t)x;
  P.pick.y = (int8_t)y;
  P.pick.ttl = 7000;
}

static void killEnemy(int i, int pts) {
  Enemy& e = P.en[i];
  addScore(pts);
  sound::sfx(FX_DIE);
  maybeDrop(e.x, e.y);
  e.type = E_NONE;
}

static void spawnChaser(int x, int y) {
  for (int i = 0; i < MAX_E; i++)
    if (!P.en[i].type) {
      P.en[i] = {E_CHASER, 1, 0, (int8_t)x, (int8_t)y, 0, 0, 0};
      P.en[i].acc = 0;
      return;
    }
}

static void hitEnemy(int i) {
  Enemy& e = P.en[i];
  switch (e.type) {
    case E_CHASER: killEnemy(i, 10); break;
    case E_SHOOTER:
      if (--e.hp == 0) killEnemy(i, 20);
      else { e.flash = 8; sound::sfx(FX_HIT); }
      break;
    case E_SPLITTER: {
      int x = e.x, y = e.y;
      killEnemy(i, 15);
      int made = 0;
      static const int8_t DX[4] = {1, -1, 0, 0}, DY[4] = {0, 0, 1, -1};
      int start = random(4);
      for (int k = 0; k < 4 && made < 2; k++) {
        int d = (start + k) & 3, nx = x + DX[d], ny = y + DY[d];
        if (fits(1, nx, ny, -1)) { spawnChaser(nx, ny); made++; }
      }
      if (!made) spawnChaser(x, y);
      break;
    }
    case E_BIG:
      e.flash = 10;
      if (--e.hp == 0) killEnemy(i, 100);
      else sound::sfx(FX_HIT);
      break;
  }
}

/* ---- waves ---- */
static void buildLayout(uint8_t l) {
  for (int y = 0; y < MATRIX_H; y++) P.pillar[y] = pgm_read_word(&LAYOUT[l][y]);
}

static void relocatePlayer() {
  if (!solid(P.px_, P.py_)) return;
  int best = 999, bx = 5, by = 9;
  for (int y = 1; y <= 10; y++)
    for (int x = 1; x <= 10; x++)
      if (!solid(x, y)) {
        int d = absi(x - P.px_) + absi(y - P.py_);
        if (d < best) { best = d; bx = x; by = y; }
      }
  P.px_ = (int8_t)bx;
  P.py_ = (int8_t)by;
}

static void startWave(uint8_t w) {
  P.wave = w;
  buildLayout((uint8_t)(((w - 1) / 3) & 3));
  relocatePlayer();
  memset(P.en, 0, sizeof(P.en));
  memset(P.pb, 0, sizeof(P.pb));
  memset(P.eb, 0, sizeof(P.eb));
  P.pick.type = PK_NONE;
  int c = 3 + w;
  P.left_[0] = (uint8_t)(c > 9 ? 9 : c);
  P.left_[1] = (uint8_t)(w >= 2 ? (w / 2 > 4 ? 4 : w / 2) : 0);
  P.left_[2] = (uint8_t)(w >= 3 ? ((w - 1) / 2 > 4 ? 4 : (w - 1) / 2) : 0);
  P.left_[3] = (uint8_t)(w % 5 == 0 ? 1 : 0);
  P.phase = PH_INTRO;
  P.phaseMs = 0;
  P.heartsShow = INTRO_MS;
  P.spawnMs = 0;
}

static uint16_t chaserPeriod() {
  int p = 520 - 28 * (P.wave - 1);
  return (uint16_t)(p < 200 ? 200 : p);
}
static uint16_t bigPeriod() {
  int p = 760 - 20 * P.wave;
  return (uint16_t)(p < 400 ? 400 : p);
}

static bool spawnOne() {
  int total = queued();
  if (!total) return false;
  uint8_t t;
  if (P.left_[3]) t = 3;
  else {
    int r = random(total);
    t = 0;
    while (r >= P.left_[t]) r -= P.left_[t++];
  }
  int s = t == 3 ? 2 : 1;
  for (int tries = 0; tries < 14; tries++) {
    int side = random(4), a = random(11 - s) + 1, x, y;
    if (side == 0) { x = a; y = 1; }
    else if (side == 1) { x = a; y = 11 - s; }
    else if (side == 2) { x = 1; y = a; }
    else { x = 11 - s; y = a; }
    if (!fits(s, x, y, -1)) continue;
    if (tries < 10 && absi(x - P.px_) < 4 && absi(y - P.py_) < 4) continue;
    for (int i = 0; i < MAX_E; i++)
      if (!P.en[i].type) {
        Enemy& e = P.en[i];
        e = {(uint8_t)(t + 1), (uint8_t)(t == 1 ? 2 : t == 3 ? BIG_HP : 1), 0, (int8_t)x, (int8_t)y,
             0, (uint16_t)(1500 + random(1500)), WARN_MS};
        P.left_[t]--;
        return true;
      }
    return false;
  }
  return false;
}

void reset() {
  engine::score = 0;
  P.hearts = MAX_HEARTS;
  P.px_ = 5;
  P.py_ = 9;
  P.aimX = 0;
  P.aimY = -1;
  P.moveAcc = MOVE_DIAG_MS;
  P.fireCd = P.pbAcc = P.ebAcc = P.dashCd = P.invMs = P.dashInv = P.spreadMs = P.animMs = 0;
  P.dashLeft = 0;
  P.dead = false;
  P.shots = 0;
  startWave(1);
}

/* An enemy tries one step; returns whether it moved. */
static bool stepEnemy(int i, int dx, int dy) {
  Enemy& e = P.en[i];
  if ((!dx && !dy) || !fits(sizeOf(e), e.x + dx, e.y + dy, i)) return false;
  e.x = (int8_t)(e.x + dx);
  e.y = (int8_t)(e.y + dy);
  return true;
}

/* Toward (sign 1) or away (sign -1) from the player along the longer axis,
   else the other, else a sidestep. */
static void approach(int i, int sign) {
  Enemy& e = P.en[i];
  int dx = sgn(P.px_ - e.x) * sign, dy = sgn(P.py_ - e.y) * sign;
  bool xFirst = absi(P.px_ - e.x) >= absi(P.py_ - e.y);
  if (xFirst) {
    if (dx && stepEnemy(i, dx, 0)) return;
    if (dy && stepEnemy(i, 0, dy)) return;
  } else {
    if (dy && stepEnemy(i, 0, dy)) return;
    if (dx && stepEnemy(i, dx, 0)) return;
  }
  // blocked: slip sideways
  if (xFirst) { if (!stepEnemy(i, 0, random(2) ? 1 : -1)) stepEnemy(i, 0, -1); }
  else { if (!stepEnemy(i, random(2) ? 1 : -1, 0)) stepEnemy(i, -1, 0); }
}

static void firePlayer() {
  int a = aimIndex();
  int n = P.spreadMs ? 3 : 1;
  for (int k = 0; k < n; k++) {
    int d = (a + (n == 3 ? k - 1 : 0) + 8) & 7;
    int x = P.px_ + DIRX[d], y = P.py_ + DIRY[d];
    if (solid(x, y)) continue;
    for (int i = 0; i < MAX_PB; i++)
      if (!P.pb[i].on) {
        P.pb[i] = {(int8_t)x, (int8_t)y, DIRX[d], DIRY[d], true};
        int e = enemyAt(x, y, -1, true);
        if (e >= 0) { P.pb[i].on = false; hitEnemy(e); }
        break;
      }
  }
  P.shots++;
  sound::sfx(FX_SHOT);
}

static void touching() {
  for (int i = 0; i < MAX_E; i++)
    if (P.en[i].type && !P.en[i].warn && covers(P.en[i], P.px_, P.py_)) { hurtPlayer(); return; }
}

static bool tryMove(int dx, int dy) {
  bool moved = false;
  if (dx && !solid(P.px_ + dx, P.py_)) { P.px_ = (int8_t)(P.px_ + dx); moved = true; }
  if (dy && !solid(P.px_, P.py_ + dy)) { P.py_ = (int8_t)(P.py_ + dy); moved = true; }
  return moved;
}

static void draw() {
  gfx::clear();
  for (int i = 0; i < MATRIX_W; i++) {
    gfx::px((int8_t)i, 0, BR_LOW);
    gfx::px((int8_t)i, 11, BR_LOW);
    gfx::px(0, (int8_t)i, BR_LOW);
    gfx::px(11, (int8_t)i, BR_LOW);
  }
  gfx::px(0, 11, P.dashCd == 0 ? BR_HIGH : BR_OFF);
  for (int y = 1; y < 11; y++)
    for (int x = 1; x < 11; x++)
      if ((P.pillar[y] >> x) & 1) gfx::px((int8_t)x, (int8_t)y, BR_LOW);
  // aim
  int a = aimIndex();
  for (int k = 0; k < (P.spreadMs ? 3 : 1); k++) {
    int d = (a + (P.spreadMs ? k - 1 : 0) + 8) & 7;
    int x = P.px_ + DIRX[d], y = P.py_ + DIRY[d];
    if (!solid(x, y)) gfx::px((int8_t)x, (int8_t)y, BR_LOW);
  }
  if (P.pick.type) {
    bool on = P.pick.type == PK_HEART ? true : ((P.animMs / 120) & 1);
    if (P.pick.ttl < 2000 && ((P.animMs / 80) & 1)) on = false;
    if (on) gfx::px(P.pick.x, P.pick.y, BR_BRIGHT);
  }
  for (int i = 0; i < MAX_EB; i++)
    if (P.eb[i].on) gfx::px(P.eb[i].x, P.eb[i].y, BR_MID);
  for (int i = 0; i < MAX_E; i++) {
    const Enemy& e = P.en[i];
    if (!e.type) continue;
    uint8_t v = e.type == E_CHASER ? BR_HIGH : e.type == E_SHOOTER ? BR_MID : BR_BRIGHT;
    if (e.type == E_SPLITTER && (P.animMs % SPLIT_TWITCH_MS) < SPLIT_DIP_MS) v = BR_LOW;  // its twitch
    if (e.warn) {
      v = ((e.warn / 80) & 1) ? v : BR_LOW;
    } else if (e.flash && ((e.flash) & 1)) {
      v = BR_MAX;
    }
    int s = sizeOf(e);
    for (int j = 0; j < s; j++)
      for (int k = 0; k < s; k++) gfx::px((int8_t)(e.x + k), (int8_t)(e.y + j), v);
  }
  for (int i = 0; i < MAX_PB; i++)
    if (P.pb[i].on) gfx::px(P.pb[i].x, P.pb[i].y, BR_BRIGHT);
  if (!P.invMs || ((P.invMs / 80) & 1)) gfx::px(P.px_, P.py_, BR_MAX);
  if (P.heartsShow)
    for (int h = 0; h < P.hearts; h++) gfx::px((int8_t)(4 + h), 0, BR_HIGH);
}

uint8_t frame() {
  P.animMs += FRAME_MS;
  if (P.animMs >= 60000) P.animMs = 0;
  P.fireCd = dec(P.fireCd);
  P.dashCd = dec(P.dashCd);
  P.invMs = dec(P.invMs);
  P.dashInv = dec(P.dashInv);
  P.heartsShow = dec(P.heartsShow);
  P.spreadMs = dec(P.spreadMs);
  for (int i = 0; i < MAX_E; i++)
    if (P.en[i].flash) P.en[i].flash--;

  if (P.phase == PH_CLEAR) {
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= CLEAR_MS) startWave((uint8_t)(P.wave + 1));
    draw();
    return GAME_ON;
  }

  /* ---- player ---- */
  int dx = input::dx(), dy = input::dy();
  bool aPressed = input::pressed(BTN_A), aHeld = input::held(BTN_A);
  if ((dx || dy) && (!aHeld || aPressed)) {
    P.aimX = (int8_t)dx;
    P.aimY = (int8_t)dy;
  }
  if (input::pressed(BTN_B) && P.dashCd == 0 && P.dashLeft == 0) {
    P.dashX = (int8_t)(dx || dy ? dx : P.aimX);
    P.dashY = (int8_t)(dx || dy ? dy : P.aimY);
    P.dashLeft = DASH_LEN;
    P.dashCd = DASH_CD_MS;
    P.dashInv = 160;
    sound::sfx(FX_DASH);
  }
  if (P.dashLeft) {
    P.dashLeft--;
    if (!tryMove(P.dashX, P.dashY)) P.dashLeft = 0;
  } else {
    if (P.moveAcc < MOVE_DIAG_MS) P.moveAcc += FRAME_MS;
    uint16_t period = (dx && dy) ? MOVE_DIAG_MS : MOVE_MS;
    if ((dx || dy) && P.moveAcc >= period) {
      if (tryMove(dx, dy)) P.moveAcc = 0;
    }
  }
  if ((aPressed || aHeld) && P.fireCd == 0 && P.dashLeft == 0) {
    firePlayer();
    P.fireCd = FIRE_MS;
  }

  if (P.pick.type) {
    P.pick.ttl = dec(P.pick.ttl);
    if (!P.pick.ttl) P.pick.type = PK_NONE;
    else if (P.pick.x == P.px_ && P.pick.y == P.py_) {
      if (P.pick.type == PK_HEART) { if (P.hearts < MAX_HEARTS) P.hearts++; P.heartsShow = 1500; }
      else P.spreadMs = SPREAD_MS;
      P.pick.type = PK_NONE;
      sound::sfx(FX_PICK);
    }
  }

  /* ---- bullets ---- */
  P.pbAcc += FRAME_MS;
  while (P.pbAcc >= PB_MS) {
    P.pbAcc -= PB_MS;
    for (int i = 0; i < MAX_PB; i++) {
      Bullet& b = P.pb[i];
      if (!b.on) continue;
      b.x = (int8_t)(b.x + b.dx);
      b.y = (int8_t)(b.y + b.dy);
      if (solid(b.x, b.y)) { b.on = false; continue; }
      int e = enemyAt(b.x, b.y, -1, true);
      if (e >= 0) { b.on = false; hitEnemy(e); }
    }
  }
  P.ebAcc += FRAME_MS;
  while (P.ebAcc >= EB_MS) {
    P.ebAcc -= EB_MS;
    for (int i = 0; i < MAX_EB; i++) {
      Bullet& b = P.eb[i];
      if (!b.on) continue;
      b.x = (int8_t)(b.x + b.dx);
      b.y = (int8_t)(b.y + b.dy);
      if (solid(b.x, b.y)) { b.on = false; continue; }
      if (b.x == P.px_ && b.y == P.py_) { b.on = false; hurtPlayer(); }
    }
  }

  /* ---- enemies ---- */
  if (P.phase == PH_INTRO) {
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= INTRO_MS) P.phase = PH_FIGHT;
  } else {
    P.spawnMs += FRAME_MS;
    int per = 700 - 20 * P.wave;
    if (per < 350) per = 350;
    int active = enemiesAlive();
    if (P.phase == PH_FIGHT && P.spawnMs >= per && active < 8 && queued()) {
      if (spawnOne()) P.spawnMs = 0;
    }
    for (int i = 0; i < MAX_E; i++) {
      Enemy& e = P.en[i];
      if (!e.type) continue;
      if (e.warn) {
        e.warn = dec(e.warn);
        if (!e.warn && e.type == E_BIG) sound::sfx(FX_BIG);
        continue;
      }
      e.acc += FRAME_MS;
      if (e.type == E_CHASER || e.type == E_SPLITTER) {
        uint16_t p = e.type == E_SPLITTER ? chaserPeriod() + chaserPeriod() / 3 : chaserPeriod();
        if (e.acc >= p) { e.acc = 0; approach(i, 1); }
      } else if (e.type == E_BIG) {
        if (e.acc >= bigPeriod()) { e.acc = 0; approach(i, 1); }
      } else {  // shooter
        if (e.acc >= 620) {
          e.acc = 0;
          int dist = absi(P.px_ - e.x) + absi(P.py_ - e.y);
          if (dist < 5) approach(i, -1);
          else if (dist > 7) approach(i, 1);
          else if (random(3) == 0) stepEnemy(i, 0, random(2) ? 1 : -1);
        }
        e.shoot = dec(e.shoot);
        if (!e.shoot) {
          shootEnemy(e);
          e.shoot = (uint16_t)(1800 + random(1200));
        }
      }
    }
  }
  touching();
  if (P.dead) { draw(); return GAME_LOSE; }

  /* ---- wave clear ---- */
  if (P.phase == PH_FIGHT && !queued() && !enemiesAlive()) {
    addScore(50 * P.wave);
    P.phase = PH_CLEAR;
    P.phaseMs = 0;
    sound::music(TUNE_WAVE);
    for (int i = 0; i < MAX_EB; i++) P.eb[i].on = false;
  }
  draw();
  return GAME_ON;
}

/* ---- test accessors ---- */
int testX() { return P.px_; }
int testY() { return P.py_; }
int testAimX() { return P.aimX; }
int testAimY() { return P.aimY; }
int testHearts() { return P.hearts; }
void testSetHearts(int h) { P.hearts = (uint8_t)h; }
int testWave() { return P.wave; }
bool testInvulnerable() { return P.invMs > 0 || P.dashInv > 0; }
int testDashCd() { return P.dashCd; }
bool testSpread() { return P.spreadMs > 0; }
int testPlayerBullets() {
  int n = 0;
  for (int i = 0; i < MAX_PB; i++) n += P.pb[i].on;
  return n;
}
int testEnemyShots() {
  int n = 0;
  for (int i = 0; i < MAX_EB; i++) n += P.eb[i].on;
  return n;
}
int testCount(int type) {
  int n = 0;
  for (int i = 0; i < MAX_E; i++) n += P.en[i].type == type;
  return n;
}
int testEnemies() { return enemiesAlive(); }
int testQueued() { return queued(); }
int testEnemyType(int i) { return P.en[i].type; }
int testEnemyX(int i) { return P.en[i].x; }
int testEnemyY(int i) { return P.en[i].y; }
int testEnemyHp(int i) { return P.en[i].hp; }
bool testEnemyActive(int i) { return P.en[i].type && !P.en[i].warn; }
bool testPillar(int x, int y) { return (P.pillar[y] >> x) & 1; }
void testClearEnemies() {
  memset(P.en, 0, sizeof(P.en));
  memset(P.eb, 0, sizeof(P.eb));
  P.left_[0] = P.left_[1] = P.left_[2] = P.left_[3] = 0;
  P.pick.type = PK_NONE;
}
int testPlace(int type, int x, int y) {
  for (int i = 0; i < MAX_E; i++)
    if (!P.en[i].type) {
      P.en[i] = {(uint8_t)type, (uint8_t)(type == E_SHOOTER ? 2 : type == E_BIG ? BIG_HP : 1), 0,
               (int8_t)x, (int8_t)y, 0, 1000, 0};
      return i;
    }
  return -1;
}
void testSetPos(int x, int y) { P.px_ = (int8_t)x; P.py_ = (int8_t)y; }
void testSetAim(int x, int y) { P.aimX = (int8_t)x; P.aimY = (int8_t)y; }
void testGiveSpread() { P.spreadMs = SPREAD_MS; }
void testStartWave(int w) { startWave((uint8_t)w); P.phase = PH_FIGHT; }
void testSkipIntro() { P.phase = PH_FIGHT; }
void testHold() {
  P.phase = PH_HOLD;
  testClearEnemies();
}
int testShots() { return P.shots; }
void testShoot(int x, int y, int dx, int dy) {
  for (int i = 0; i < MAX_EB; i++)
    if (!P.eb[i].on) { P.eb[i] = {(int8_t)x, (int8_t)y, (int8_t)dx, (int8_t)dy, true}; return; }
}
void testSetEnemyHp(int i, int hp) { P.en[i].hp = (uint8_t)hp; }
int testPhase() { return P.phase; }
void testPickup(int type, int x, int y) {
  P.pick.type = (uint8_t)type;
  P.pick.x = (int8_t)x;
  P.pick.y = (int8_t)y;
  P.pick.ttl = 7000;
}

}  // namespace arena

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "ARENA";
static const char LABEL[] PROGMEM = "SCORE ";
/* Arena: a walled box with pillars and a few figures */
static const uint16_t ICON[12] PROGMEM = {
  0xFFF, 0x801, 0xA05, 0x801, 0x821, 0x8AD, 0x801, 0x881, 0x805, 0x801, 0xFFF, 0x000
};

extern const GameDef GAME_ARENA = {arena::reset, arena::frame, NAME, LABEL, ICON,
                                   arena::TUNE_INTRO, arena::TUNE_LOSE, NULL, 0};
