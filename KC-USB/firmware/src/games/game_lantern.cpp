/*
 * LANTERN — an adventure in one big world (240 x 220 pixels: 20 x 18
 * screens), seen through a 12 x 12 window that follows you. Find the
 * three shards, open the gate, put out the Dark Heart. Progress is kept:
 * leave with B + A, let the board sleep, change the cell, and the game
 * resumes where you were.
 *
 * Light is the look of it. Outdoors it is day: everything in view shows.
 * Under a roof (caves, the mine, the temple) only light shows things:
 * yours (a candle at first: about 3.5 pixels; the lantern: almost 6), which
 * walls cut into shadow, and what glows by itself: torches, lava,
 * shrines. Every level is a step of the same ladder: a thing drawn at
 * level L shows at L in full light, L-1 and L-2 toward the edge of it.
 *
 * D-pad: walk (a pixel every 110 ms, both axes at once). A: the sword
 * (once found): a slash over the two pixels ahead and the two beside the
 * first; it cuts brambles, and with the pick breaks cracked rock. B
 * tapped: hearts, keys and shards for a moment. B held: the map (a pixel
 * for every 20 x 20 of the world, the ones you have been in; you blink).
 *
 * Signs (a soft, slow pixel) show a thing dim, with a blinking arrow
 * toward where it lies; a chest (a bright, quick blink) gives the thing:
 * its picture bright, with a jingle.
 *
 * To find: the sword (the cellar by the Hearth), the lantern (the Hollow:
 * it also lets you through gloom), the pick (the Mine), the raft (the
 * cove: you walk on water), keys for doors (any key opens any door; every
 * door's own key lies before it), 4 heart containers, 24 gems. The
 * dungeons have mazes: the Warren, the Shafts, the Crypt, the Tangle. Shrines
 * heal you, save, and are where you wake after falling; what you killed
 * stays dead until you rest at one. There is no game over.
 *
 * Enemies: slime (slow, 1 hit), bat (fast, erratic), knight (2 hits,
 * knocked back), spitter (stays put, shoots along a row or column, 2
 * hits), wisp (drifts through walls, 1 hit). Four bosses, 2 x 2 each: the
 * Hollow's hops and sheds slimes, the Mine's charges, the Temple's
 * shoots in fours, the Heart does all three and moves when struck.
 *
 * Levels: you BR_MAX; the slash, keys, chests, gems BR_BRIGHT; enemies
 * and lava BR_HIGH; rock and walls BR_MID; trees and bridges BR_LOW,
 * brambles a slow shimmer BR_LOW / BR_MID; water moving BR_LOW ripples on
 * dark; the gloom BR_LOW with moving dark holes; the ground you walk on
 * (grass, paths, flowers, cave floor, temple tiles) dark. Until 2026-11-21
 * paths, flowers and water were drawn at 1 unit and grass, pebbles and
 * tiles too: barely visible, so the four lights leave them
 * out. BR_HIGH and BR_BRIGHT share a light (board.h), so torches flicker
 * and drops blink to BR_MID.
 *
 * The world is built by tools/lantern_world.py (lantern_world.h), which
 * also proves it can be finished. The score, shown on a win: 500, plus
 * 100 a gem and a heart container, plus half a point for every second
 * under 30 minutes, less 25 a fall (never under 100).
 *
 * Saved (engine::storeState): at shrines, on finding things, on opening
 * gates, and when the round is left or the board sleeps.
 */
#include "display.h"
#include "engine.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace lantern {

#include "lantern_world.h"

#define IT_SWORD 1
#define IT_LANTERN 2
#define IT_PICK 4
#define IT_RAFT 8

#define STATE_TAG 0x4C41  // "LA"
#define STATE_VER 2  // 2: the 240 x 220 world
#define STEP_MS 110
#define SLASH_MS 120
#define SLASH_COOL_MS 300
#define INVUL_MS 1000
#define HUD_MS 1500
#define MAP_HOLD_MS 400
#define NEW_HOLD_MS 2000
#define MAX_EN 8
#define MAX_SHOTS 8
#define MAX_DROPS 4
#define BOSS_FLAG 120
#define ALL_SHARDS 7

/* What is kept. */
struct State {
  uint8_t ver;
  uint8_t x, y, face;
  uint8_t hp, maxHp;
  uint8_t items, keys, shards, gems;
  uint8_t rx, ry;  // the shrine you wake at
  uint16_t deaths;
  uint32_t secs;
  uint8_t flags[16];  // things taken, gates open, bosses dead
  uint8_t seen[18];   // parts of the world visited, for the map
};
static_assert(sizeof(State) <= 112, "the state must fit a save record");

enum : uint8_t { M_TITLE, M_PLAY, M_PIC, M_DEAD };
enum : uint8_t { PIC_GOAL, PIC_SWORD, PIC_LANTERN, PIC_PICK, PIC_RAFT, PIC_KEY, PIC_HEART, PIC_SHARD,
                 PIC_GEM, PIC_SUN };

#define P_SOLID 1   // nothing walks through it
#define P_OPAQUE 2  // stops light
#define P_DARK 4    // under a roof: daylight doesn't reach it
#define P_GATE 8    // opens for good (a flag)
#define P_GLOW 16   // shows by its own light
static const uint8_t PROP[] PROGMEM = {
    0,                            // T_GRASS
    0,                            // T_FLOWER
    0,                            // T_PATH
    P_SOLID,                      // T_TREE
    0,                            // T_WATER (solid without the raft)
    0,                            // T_BRIDGE
    P_SOLID | P_OPAQUE,           // T_ROCK
    P_SOLID | P_OPAQUE | P_DARK,  // T_ROCKIN
    P_DARK,                       // T_CAVE
    P_DARK,                       // T_TILE
    P_DARK | P_GLOW,              // T_LAVA
    P_SOLID | P_OPAQUE | P_DARK | P_GLOW,  // T_TORCH
    P_DARK | P_GLOW,              // T_GLOOM (solid without the lantern)
    P_SOLID | P_GATE,             // T_BRAMBLE
    P_SOLID | P_OPAQUE | P_GATE,  // T_CRACK
    P_SOLID | P_OPAQUE | P_GATE | P_GLOW,  // T_DOOR
    P_SOLID | P_OPAQUE | P_GATE | P_GLOW,  // T_SGATE
    P_SOLID | P_OPAQUE | P_DARK,  // T_ROCKD
};

/* ---- pictures: 12 x 12, a level a pixel ---- */
static const char PICS[][12][13] PROGMEM = {
    {// PIC_GOAL: three shards open the gate
     "............", ".6...6...6..", "666.666.666.", ".6...6...6..", "............", ".....3......",
     "....333.....", "............", "..44444444..", "..4.7777.4..", "..4.7777.4..", "..4......4.."},
    {// PIC_SWORD
     ".........66.", "........666.", ".......666..", "......666...", ".....666....", ".3..666.....",
     ".33666......", "..336.......", ".3333.......", "33..33......", "3....3......", "............"},
    {// PIC_LANTERN
     "....3333....", "...3....3...", "....3333....", "...344443...", "..34566543..", "..34677643..",
     "..34677643..", "..34566543..", "...344443...", "...333333...", "..33333333..", "............"},
    {// PIC_PICK
     "..666666....", ".66....66...", "66..33...66.", "6...33....6.", "....33......", "....33......",
     "....33......", "....33......", "....33......", "....33......", "....33......", "............"},
    {// PIC_RAFT
     "............", ".....6......", ".....65.....", ".....655....", ".....6555...", ".....6......",
     ".4444444444.", ".4444444444.", "..44444444..", "3.3.3.3.3.3.", ".3.3.3.3.3.3", "............"},
    {// PIC_KEY
     "............", "............", "............", "..666.......", ".6...6......", ".6...666666.",
     ".6...6..6.6.", "..666...6.6.", "............", "............", "............", "............"},
    {// PIC_HEART
     "............", "............", "..55...55...", ".5665.5665..", ".566656665..", ".566666665..",
     "..5666665...", "...56665....", "....565.....", ".....5......", "............", "............"},
    {// PIC_SHARD
     "............", ".....6......", "....676.....", "...66766....", "..6667666...", "...66766....",
     "....676.....", ".....6......", "............", "...3...3....", ".3...3...3..", "............"},
    {// PIC_GEM
     "............", "............", "............", ".....6......", "....656.....", "...65756....",
     "....656.....", ".....6......", "............", "............", "............", "............"},
    {// PIC_SUN: day over the Heart
     "............", "..3..3..3...", "...3.3.3....", "....666.....", ".33677763...", "....666.....",
     "...3.3.3....", "..3..3..3...", "............", "444444444444", "..3...3...3.", "............"},
};

/* ---- sound ---- */
static const uint8_t TUNE_INTRO[] PROGMEM = {TEMPO(90), NT(A5, 2), NT(E6, 2), NT(D6, 1), NT(C6, 1),
                                             NT(E6, 2), NT(A6, 4), TUNE_END};
static const uint8_t TUNE_ITEM[] PROGMEM = {TEMPO(70), NT(C6, 1), NT(E6, 1), NT(G6, 1), NT(C7, 1),
                                            NT(E7, 3), TUNE_END};
static const uint8_t TUNE_SHARD[] PROGMEM = {TEMPO(80), NT(D6, 1), NT(FS6, 1), NT(A6, 1), NT(D7, 2),
                                             NT(A6, 1), NT(D7, 1), NT(FS7, 4), TUNE_END};
static const uint8_t TUNE_FALL[] PROGMEM = {TEMPO(110), NT(E6, 2), NT(C6, 2), NT(A5, 2), NT(E5, 4), TUNE_END};
static const uint8_t TUNE_GATE[] PROGMEM = {TEMPO(70), NT(A5, 1), NT(C6, 1), NT(E6, 1), NT(A6, 1),
                                            NT(C7, 1), NT(E7, 1), NT(A7, 4), TUNE_END};
static const uint8_t TUNE_WIN[] PROGMEM = {TEMPO(100), NT(C6, 2), NT(E6, 2), NT(G6, 2), NT(C7, 3), NT(G6, 1),
                                           NT(C7, 2), NT(E7, 2), NT(G7, 6), TUNE_END};
static const Sfx FX_SLASH[] PROGMEM = {{3600, 1800, 50, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_HIT[] PROGMEM = {{1500, 900, 40, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_KILL[] PROGMEM = {{2400, 600, 90, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_HURT[] PROGMEM = {{900, 500, 120, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_GEM[] PROGMEM = {{2600, 2600, 40, SFX_TONE}, {3900, 3900, 70, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_KEY[] PROGMEM = {{2000, 2000, 40, SFX_TONE}, {3000, 3000, 40, SFX_TONE},
                                     {4000, 4000, 60, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_DOOR[] PROGMEM = {{700, 1400, 150, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_LOCKED[] PROGMEM = {{600, 600, 50, SFX_TONE}, {0, 0, 30, SFX_TONE},
                                        {600, 600, 50, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_CUT[] PROGMEM = {{3000, 1500, 80, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_BREAK[] PROGMEM = {{1200, 400, 160, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_SHRINE[] PROGMEM = {{1568, 1568, 70, SFX_TONE}, {2093, 2093, 70, SFX_TONE},
                                        {3136, 3136, 120, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_HEART[] PROGMEM = {{1800, 2800, 80, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_SHOT[] PROGMEM = {{2800, 1400, 60, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_BOSS[] PROGMEM = {{500, 300, 200, SFX_TONE}, {400, 250, 200, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_MAP[] PROGMEM = {{2200, 2200, 25, SFX_TONE}, {0, 0, 0, 0}};

/* ---- state ---- */

struct En {
  uint8_t kind, x, y, hp, spawn, flash, st, n;
  int8_t dx, dy;
  int16_t acc;
};
struct Shot {
  uint8_t on, x, y;
  int8_t dx, dy;
  int16_t acc;
};
struct Drop {
  uint8_t x, y;
  uint16_t ms;  // 0 = none
};

/* The light and the drawing run from RAM (2026-11-15): from flash, 8 cycles
   a word, a frame took 26 ms and the game ran at 36 frames a second (the
   simulator's timing, which times code in flash as the chip does).
   Whatever these call in every pixel is marked too. */

static const int8_t DX[4] = {0, 1, 0, -1}, DY[4] = {-1, 0, 1, 0};

static int absi(int v) { return v < 0 ? -v : v; }
static int sgn(int v) { return v > 0 ? 1 : v < 0 ? -1 : 0; }

#define VM 3                 // the margin round the view that lights are looked for in
#define VW (MATRIX_W + 2 * VM)

/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  State S;
  uint8_t mode, pic;
  int8_t hintDx, hintDy;  // a sign's arrow
  bool hint;              // the picture is a sign's, not a find
  bool hadSave, won;
  uint16_t picMs, newMs, deadMs;
  uint32_t animMs;
  uint16_t secAcc, stepAcc, slashMs, slashCool, invulMs, hudMs, bMs, bumpCool, flickAcc, spawnAcc;
  bool hudFull, flick, mapOpen;
  uint8_t amb8;  // the daylight on you, 0..48 (16 a level)
  int px0, py0;  // where you stood before this step
  En en[MAX_EN];
  Shot shots[MAX_SHOTS];
  Drop drops[MAX_DROPS];
  uint8_t dead[(N_SPAWNS + 7) / 8];  // killed since the last rest
  uint8_t vt[VW][VW];   // the tiles in and round the view, [y][x]
  uint8_t lv[MATRIX_H][MATRIX_W];  // the light on each pixel 0..3; 0x80 = in sight
  int camX, camY;
};
GAME_POOL(Pool);

static bool flag(uint8_t i) { return P.S.flags[i >> 3] & (1 << (i & 7)); }
static void setFlag(uint8_t i) { P.S.flags[i >> 3] |= (uint8_t)(1 << (i & 7)); }
static bool isDead(uint8_t i) { return P.dead[i >> 3] & (1 << (i & 7)); }

KC_RAM static uint8_t hsh(int x, int y) {
  uint16_t h = (uint16_t)(x * 73 + y * 151);
  h ^= h >> 3;
  h = (uint16_t)(h * 45);
  return (uint8_t)(h ^ (h >> 5));
}

static void store() { engine::storeState(STATE_TAG, &P.S, sizeof(P.S)); }

/* ---- the world ---- */
KC_RAM static int gateAt(int x, int y) {
  for (uint8_t i = 0; i < N_GATES; i++) {
    const LObj& o = OBJS[i];
    if (x >= o.x && x < o.x + o.w && y >= o.y && y < o.y + o.h) return i;
  }
  return -1;
}

/* The tile at (x, y) as it is now: an opened gate is the floor under it. */
KC_RAM static uint8_t tileAt(int x, int y) {
  if ((unsigned)x >= LW || (unsigned)y >= LH) return T_ROCKIN;
  uint8_t t = pgm_read_byte(&LMAP[y * LW + x]);
  if (PROP[t] & P_GATE) {
    int gi = gateAt(x, y);
    if (gi >= 0 && flag((uint8_t)gi)) return OBJS[gi].arg;
  }
  return t;
}

KC_RAM static bool roofed(uint8_t t, int x, int y) {
  if (PROP[t] & P_GATE) {
    int gi = gateAt(x, y);
    return gi >= 0 && (PROP[OBJS[gi].arg] & P_DARK);
  }
  return PROP[t] & P_DARK;
}

static bool walkable(uint8_t t) {
  if (PROP[t] & P_SOLID) return false;
  if (t == T_WATER) return P.S.items & IT_RAFT;
  if (t == T_GLOOM) return P.S.items & IT_LANTERN;
  return true;
}

static bool enemyGround(uint8_t t) {
  return !(PROP[t] & P_SOLID) && t != T_WATER && t != T_GLOOM && t != T_LAVA;
}

/* ---- enemies ---- */
static bool isBoss(uint8_t k) { return k >= E_BOSS0 && k <= E_BOSS3; }
static bool covers(const En& e, int x, int y) {
  if (e.kind == E_NONE) return false;
  int s = isBoss(e.kind) ? 1 : 0;
  return x >= e.x && x <= e.x + s && y >= e.y && y <= e.y + s;
}
static int enemyAt(int x, int y, int except = -1) {
  for (uint8_t i = 0; i < MAX_EN; i++)
    if (i != except && covers(P.en[i], x, y)) return i;
  return -1;
}

/* Can enemy i stand with its corner at (x, y)? (You don't count.) */
static bool enFree(int i, int x, int y) {
  const En& e = P.en[i];
  int s = isBoss(e.kind) ? 1 : 0;
  for (int b = 0; b <= s; b++)
    for (int a = 0; a <= s; a++) {
      if (e.kind == E_WISP) {
        if (x < 1 || y < 1 || x >= LW - 1 || y >= LH - 1) return false;
      } else if (!enemyGround(tileAt(x + a, y + b))) {
        return false;
      }
      if (enemyAt(x + a, y + b, i) >= 0) return false;
    }
  return true;
}

static void addDrop(int x, int y) {
  for (uint8_t i = 0; i < MAX_DROPS; i++)
    if (!P.drops[i].ms) {
      P.drops[i].x = (uint8_t)x;
      P.drops[i].y = (uint8_t)y;
      P.drops[i].ms = 8000;
      return;
    }
}

static int spawnEnemy(uint8_t kind, int x, int y, uint8_t spawn) {
  static const uint8_t HP[] = {1, 1, 2, 2, 1, 5, 6, 6, 9};
  for (uint8_t i = 0; i < MAX_EN; i++)
    if (P.en[i].kind == E_NONE) {
      memset(&P.en[i], 0, sizeof(En));
      P.en[i].kind = kind;
      P.en[i].x = (uint8_t)x;
      P.en[i].y = (uint8_t)y;
      P.en[i].hp = HP[kind];
      P.en[i].spawn = spawn;
      return i;
    }
  return -1;
}

static void fire(int x, int y, int dx, int dy) {
  for (uint8_t i = 0; i < MAX_SHOTS; i++)
    if (!P.shots[i].on) {
      P.shots[i].on = 1;
      P.shots[i].x = (uint8_t)x;
      P.shots[i].y = (uint8_t)y;
      P.shots[i].dx = (int8_t)dx;
      P.shots[i].dy = (int8_t)dy;
      P.shots[i].acc = 0;
      return;
    }
}

static void showPic(uint8_t p, const uint8_t* tune) {
  P.pic = p;
  P.hint = false;
  P.picMs = 0;
  P.mode = M_PIC;
  if (tune) sound::music(tune);
}

/* Push (x, y) up to n steps along (dx, dy) over ground you can walk. */
static void pushYou(int dx, int dy, int n) {
  while (n--) {
    int nx = P.S.x + dx, ny = P.S.y + dy;
    uint8_t t = tileAt(nx, ny);
    if (!walkable(t) || t == T_LAVA || enemyAt(nx, ny) >= 0) return;
    P.S.x = (uint8_t)nx;
    P.S.y = (uint8_t)ny;
  }
}

static void hurt(int fromX, int fromY) {
  if (P.invulMs || P.mode != M_PLAY) return;
  sound::sfx(FX_HURT);
  P.invulMs = INVUL_MS;
  P.hudMs = HUD_MS;
  P.hudFull = false;
  int dx = sgn(P.S.x - fromX), dy = sgn(P.S.y - fromY);
  if (absi(P.S.x - fromX) >= absi(P.S.y - fromY)) dy = 0;
  else dx = 0;
  pushYou(dx, dy, 2);
  if (P.S.hp) P.S.hp--;
  if (!P.S.hp) {
    P.mode = M_DEAD;
    P.deadMs = 0;
    sound::music(TUNE_FALL);
  }
}

static void killEnemy(int i) {
  En& e = P.en[i];
  sound::sfx(FX_KILL);
  if (isBoss(e.kind)) {
    uint8_t b = (uint8_t)(e.kind - E_BOSS0);
    setFlag((uint8_t)(BOSS_FLAG + b));
    for (uint8_t k = 0; k < MAX_SHOTS; k++) P.shots[k].on = 0;
    for (uint8_t k = 0; k < MAX_EN; k++)
      if (P.en[k].spawn == 255) P.en[k].kind = E_NONE;  // what it shed goes with it
    e.kind = E_NONE;
    if (b == 3) {
      P.won = true;
      showPic(PIC_SUN, TUNE_WIN);
    } else {
      P.S.shards |= (uint8_t)(1 << b);
      P.S.hp = P.S.maxHp;
      store();
      showPic(PIC_SHARD, TUNE_SHARD);
    }
    return;
  }
  if (e.spawn < N_SPAWNS) P.dead[e.spawn >> 3] |= (uint8_t)(1 << (e.spawn & 7));
  if (P.S.hp < P.S.maxHp && random(3) == 0) addDrop(e.x, e.y);
  e.kind = E_NONE;
}

static void hitEnemy(int i, int dir) {
  En& e = P.en[i];
  if (e.flash) return;
  e.flash = 12;
  if (e.hp) e.hp--;
  if (!e.hp) {
    killEnemy(i);
    return;
  }
  sound::sfx(FX_HIT);
  if (e.kind == E_BOSS0) {  // sheds a slime
    for (uint8_t d = 0; d < 4; d++) {
      int x = e.x + (DX[d] > 0 ? 2 : DX[d] < 0 ? -1 : 0), y = e.y + (DY[d] > 0 ? 2 : DY[d] < 0 ? -1 : 0);
      if (enemyGround(tileAt(x, y)) && enemyAt(x, y) < 0 && !(x == P.S.x && y == P.S.y)) {
        spawnEnemy(E_SLIME, x, y, 255);
        break;
      }
    }
  } else if (e.kind == E_BOSS3) {  // moves when struck
    for (uint8_t k = 0; k < 30; k++) {
      int x = P.S.x + (int)random(11) - 5, y = P.S.y + (int)random(11) - 5;
      if (absi(x - P.S.x) + absi(y - P.S.y) < 4 || !enFree(i, x, y)) continue;
      e.x = (uint8_t)x;
      e.y = (uint8_t)y;
      break;
    }
    e.st = 0;
    e.n = 0;
  } else if (!isBoss(e.kind) && e.kind != E_SPITTER) {
    for (uint8_t k = 0; k < 2; k++) {
      int x = e.x + DX[dir], y = e.y + DY[dir];
      if (!enFree(i, x, y)) break;
      e.x = (uint8_t)x;
      e.y = (uint8_t)y;
    }
  }
}

/* Enemy i steps by (dx, dy) if it can; onto you is a blow, not a step. */
static bool enStep(int i, int dx, int dy) {
  En& e = P.en[i];
  int x = e.x + dx, y = e.y + dy;
  if (!dx && !dy) return false;
  int s = isBoss(e.kind) ? 1 : 0;
  if (P.S.x >= x && P.S.x <= x + s && P.S.y >= y && P.S.y <= y + s) {
    hurt(e.x, e.y);
    return false;
  }
  if (!enFree(i, x, y)) return false;
  e.x = (uint8_t)x;
  e.y = (uint8_t)y;
  return true;
}

/* A step toward you: along the longer way first, else the other. */
static void chase(int i) {
  En& e = P.en[i];
  int dx = sgn(P.S.x - e.x), dy = sgn(P.S.y - e.y);
  bool xFirst = absi(P.S.x - e.x) >= absi(P.S.y - e.y);
  if (xFirst) {
    if (!enStep(i, dx, 0)) enStep(i, 0, dy);
  } else {
    if (!enStep(i, 0, dy)) enStep(i, dx, 0);
  }
}

static void wander(int i) {
  uint8_t d = (uint8_t)random(4);
  enStep(i, DX[d], DY[d]);
}

static void bossHop(int i, int period) {
  En& e = P.en[i];
  if (e.acc < period) return;
  e.acc = 0;
  for (uint8_t k = 0; k < (e.n % 5 == 4 ? 2 : 1); k++) {
    int dx = sgn(P.S.x - e.x), dy = sgn(P.S.y - e.y);
    if (!enStep(i, dx, dy) && !enStep(i, dx, 0)) enStep(i, 0, dy);
  }
  e.n++;
}

static void bossCharge(int i) {
  En& e = P.en[i];
  switch (e.st) {
    case 0:  // closing in
      if (e.acc < 450) break;
      e.acc = 0;
      chase(i);
      if (++e.n >= 4) {
        e.n = 0;
        e.st = 1;
        if (absi(P.S.x - e.x) >= absi(P.S.y - e.y)) {
          e.dx = (int8_t)sgn(P.S.x - e.x);
          e.dy = 0;
        } else {
          e.dx = 0;
          e.dy = (int8_t)sgn(P.S.y - e.y);
        }
        sound::sfx(FX_BOSS);
      }
      break;
    case 1:  // winding up (it blinks)
      if (e.acc >= 500) {
        e.acc = 0;
        e.st = 2;
      }
      break;
    case 2:  // the charge
      if (e.acc < 45) break;
      e.acc = 0;
      if (!enStep(i, e.dx, e.dy) || ++e.n >= 14) {
        e.n = 0;
        e.st = 3;
      }
      break;
    default:  // spent
      if (e.acc >= 700) {
        e.acc = 0;
        e.st = 0;
      }
  }
}

static void bossShoot(int i) {
  En& e = P.en[i];
  if (e.acc < 500) return;
  e.acc = 0;
  wander(i);
  if (++e.n % 3) return;
  bool diag = (e.n / 3) & 1;
  sound::sfx(FX_SHOT);
  for (uint8_t d = 0; d < 4; d++) {
    int dx = diag ? (d & 1 ? 1 : -1) : DX[d], dy = diag ? (d & 2 ? 1 : -1) : DY[d];
    fire(e.x + (dx > 0), e.y + (dy > 0), dx, dy);
  }
}

static void updateEnemies() {
  for (uint8_t i = 0; i < MAX_EN; i++) {
    En& e = P.en[i];
    if (e.kind == E_NONE) continue;
    if (e.flash) e.flash--;
    int dist = absi(P.S.x - e.x) > absi(P.S.y - e.y) ? absi(P.S.x - e.x) : absi(P.S.y - e.y);
    if (dist > 13) {  // left behind: it goes back to where it lives
      e.kind = E_NONE;
      continue;
    }
    e.acc += FRAME_MS;
    switch (e.kind) {
      case E_SLIME:
        if (e.acc < 420) break;
        e.acc = 0;
        if (dist <= 7) chase(i);
        else if (random(3) == 0) wander(i);
        break;
      case E_BAT:
        if (e.acc < 170) break;
        e.acc = 0;
        if (dist <= 8 && random(5) < 3) chase(i);
        else wander(i);
        break;
      case E_KNIGHT:
        if (e.acc < 300) break;
        e.acc = 0;
        if (dist <= 8) chase(i);
        break;
      case E_SPITTER:
        if (e.acc < 1600) break;
        e.acc = 0;
        if (dist <= 7) {
          int dx = 0, dy = 0;
          if (absi(P.S.x - e.x) >= absi(P.S.y - e.y)) dx = sgn(P.S.x - e.x);
          else dy = sgn(P.S.y - e.y);
          fire(e.x, e.y, dx, dy);
          sound::sfx(FX_SHOT);
        }
        break;
      case E_WISP:
        if (e.acc < 380) break;
        e.acc = 0;
        if (dist <= 9) chase(i);
        break;
      case E_BOSS0: bossHop(i, 360); break;
      case E_BOSS1: bossCharge(i); break;
      case E_BOSS2: bossShoot(i); break;
      default:  // the Heart: each third of its life another way
        if (e.hp > 6) bossHop(i, 280);
        else if (e.hp > 3) bossShoot(i);
        else bossCharge(i);
    }
  }

  for (uint8_t i = 0; i < MAX_SHOTS; i++) {
    Shot& s = P.shots[i];
    if (!s.on) continue;
    s.acc += FRAME_MS;
    if (s.acc < (s.dx && s.dy ? 170 : 120)) continue;
    s.acc = 0;
    int x = s.x + s.dx, y = s.y + s.dy;
    if (x == P.S.x && y == P.S.y) {
      hurt(s.x, s.y);
      s.on = 0;
    } else if ((PROP[tileAt(x, y)] & P_SOLID) || absi(x - P.S.x) > 9 || absi(y - P.S.y) > 9) {
      s.on = 0;
    } else {
      s.x = (uint8_t)x;
      s.y = (uint8_t)y;
    }
  }

  P.spawnAcc += FRAME_MS;
  if (P.spawnAcc < 200) return;
  P.spawnAcc = 0;
  for (uint8_t i = 0; i < N_SPAWNS; i++) {
    const LSpawn& sp = SPAWNS[i];
    int dx = absi(P.S.x - sp.x), dy = absi(P.S.y - sp.y);
    if (dx > 9 || dy > 9) continue;
    if (isBoss(sp.kind) ? flag((uint8_t)(BOSS_FLAG + sp.kind - E_BOSS0)) : isDead(i)) continue;
    bool here = false;
    for (uint8_t k = 0; k < MAX_EN; k++) here = here || (P.en[k].kind != E_NONE && P.en[k].spawn == i);
    if (here || (sp.x == P.S.x && sp.y == P.S.y)) continue;
    if (spawnEnemy(sp.kind, sp.x, sp.y, i) >= 0 && isBoss(sp.kind)) sound::sfx(FX_BOSS);
  }
}

/* ---- you ---- */
static void markSeen() {
  uint8_t i = (uint8_t)((P.S.y / LSECT) * 12 + P.S.x / LSECT);
  P.S.seen[i >> 3] |= (uint8_t)(1 << (i & 7));
}

static void rest() {
  P.S.hp = P.S.maxHp;
  P.S.rx = P.S.x;
  P.S.ry = P.S.y;
  memset(P.dead, 0, sizeof(P.dead));
  sound::sfx(FX_SHRINE);
  P.hudMs = HUD_MS;
  P.hudFull = true;
  store();
}

/* What lies on the pixel you stepped onto. */
static void arrive() {
  markSeen();
  for (uint8_t i = N_GATES; i < N_OBJS; i++) {
    const LObj& o = OBJS[i];
    if (o.x != P.S.x || o.y != P.S.y) continue;
    if (i < N_FLAGGED && flag(i)) continue;
    switch (o.kind) {
      case O_CHEST:
        setFlag(i);
        P.S.items |= (uint8_t)(1 << o.arg);
        store();
        showPic((uint8_t)(PIC_SWORD + o.arg), TUNE_ITEM);
        break;
      case O_KEY:
        setFlag(i);
        P.S.keys++;
        sound::sfx(FX_KEY);
        P.hudMs = HUD_MS;
        P.hudFull = true;
        store();
        break;
      case O_GEM:
        setFlag(i);
        P.S.gems++;
        sound::sfx(FX_GEM);
        store();
        break;
      case O_HEART:
        setFlag(i);
        if (P.S.maxHp < 8) P.S.maxHp++;
        P.S.hp = P.S.maxHp;
        store();
        showPic(PIC_HEART, TUNE_ITEM);
        break;
      case O_SHRINE: rest(); break;
      case O_MURAL:
        /* a sign: the thing drawn dim, and an arrow toward where it lies */
        showPic(o.arg, nullptr);
        P.hint = true;
        P.hintDx = P.hintDy = 0;
        if (o.arg >= PIC_SWORD && o.arg <= PIC_RAFT)
          for (uint8_t k = N_GATES; k < N_FLAGGED; k++) {
            const LObj& c = OBJS[k];
            if (c.kind != O_CHEST || c.arg != o.arg - PIC_SWORD || flag(k)) continue;
            int ax = absi(c.x - P.S.x), ay = absi(c.y - P.S.y);
            if (ax <= 2 * ay) P.hintDy = (int8_t)sgn(c.y - P.S.y);
            if (ay <= 2 * ax) P.hintDx = (int8_t)sgn(c.x - P.S.x);
          }
        sound::sfx(FX_MAP);
        break;
    }
  }
  for (uint8_t i = 0; i < MAX_DROPS; i++)
    if (P.drops[i].ms && P.drops[i].x == P.S.x && P.drops[i].y == P.S.y) {
      P.drops[i].ms = 0;
      if (P.S.hp < P.S.maxHp) P.S.hp++;
      sound::sfx(FX_HEART);
      P.hudMs = HUD_MS;
      P.hudFull = false;
    }
  if (tileAt(P.S.x, P.S.y) == T_LAVA) {
    int lx = P.S.x, ly = P.S.y;
    P.S.x = (uint8_t)P.px0;
    P.S.y = (uint8_t)P.py0;
    hurt(lx, ly);
  }
}

static void openGate(int gi, const Sfx* fx) {
  setFlag((uint8_t)gi);
  if (fx) sound::sfx(fx);
  store();
}

/* Walking into something that doesn't give. */
static void bump(int x, int y) {
  uint8_t t = tileAt(x, y);
  int gi = (PROP[t] & P_GATE) ? gateAt(x, y) : -1;
  if (gi >= 0 && t == T_DOOR && P.S.keys) {
    P.S.keys--;
    openGate(gi, FX_DOOR);
  } else if (gi >= 0 && t == T_SGATE && P.S.shards == ALL_SHARDS) {
    openGate(gi, nullptr);
    sound::music(TUNE_GATE);
  } else if ((t == T_DOOR || t == T_SGATE) && !P.bumpCool) {
    sound::sfx(FX_LOCKED);
    P.bumpCool = 600;
    P.hudMs = HUD_MS;
    P.hudFull = true;
  }
}

static bool tryStep(int dx, int dy) {
  int nx = P.S.x + dx, ny = P.S.y + dy;
  if (!walkable(tileAt(nx, ny))) {
    bump(nx, ny);
    return false;
  }
  if (enemyAt(nx, ny) >= 0) return false;
  P.px0 = P.S.x;
  P.py0 = P.S.y;
  P.S.x = (uint8_t)nx;
  P.S.y = (uint8_t)ny;
  arrive();
  return true;
}

static void slashCell(int x, int y) {
  uint8_t t = tileAt(x, y);
  if (t == T_BRAMBLE || (t == T_CRACK && (P.S.items & IT_PICK))) {
    int gi = gateAt(x, y);
    if (gi >= 0) openGate(gi, t == T_BRAMBLE ? FX_CUT : FX_BREAK);
  }
  int i = enemyAt(x, y);
  if (i >= 0) hitEnemy(i, P.S.face);
  for (uint8_t k = 0; k < MAX_SHOTS; k++)
    if (P.shots[k].on && P.shots[k].x == x && P.shots[k].y == y) P.shots[k].on = 0;
}

/* The slash's four pixels: two ahead, and one each side of the first. */
static void slashCells(int8_t* xs, int8_t* ys) {
  int dx = DX[P.S.face], dy = DY[P.S.face];
  xs[0] = (int8_t)dx;
  ys[0] = (int8_t)dy;
  xs[1] = (int8_t)(2 * dx);
  ys[1] = (int8_t)(2 * dy);
  xs[2] = (int8_t)(dx + dy);
  ys[2] = (int8_t)(dy + dx);
  xs[3] = (int8_t)(dx - dy);
  ys[3] = (int8_t)(dy - dx);
}

static void slash() {
  if (!(P.S.items & IT_SWORD) || P.slashCool) return;
  P.slashMs = SLASH_MS;
  P.slashCool = SLASH_COOL_MS;
  sound::sfx(FX_SLASH);
  int8_t xs[4], ys[4];
  slashCells(xs, ys);
  bool wall = PROP[tileAt(P.S.x + xs[0], P.S.y + ys[0])] & P_OPAQUE;
  for (uint8_t k = 0; k < 4 && P.mode == M_PLAY; k++) {
    if (k == 1 && wall) continue;  // not through a wall
    slashCell(P.S.x + xs[k], P.S.y + ys[k]);
  }
}

static void newGame() {
  memset(&P.S, 0, sizeof(P.S));
  P.S.ver = STATE_VER;
  P.S.x = P.S.rx = START_X;
  P.S.y = P.S.ry = START_Y;
  P.S.face = 0;
  P.S.hp = P.S.maxHp = 3;
}

static void enterWorld() {
  memset(P.en, 0, sizeof(P.en));
  for (uint8_t i = 0; i < MAX_EN; i++) P.en[i].kind = E_NONE;
  memset(P.shots, 0, sizeof(P.shots));
  memset(P.drops, 0, sizeof(P.drops));
  memset(P.dead, 0, sizeof(P.dead));
  P.invulMs = P.slashMs = P.slashCool = P.hudMs = P.bMs = P.bumpCool = 0;
  P.stepAcc = STEP_MS;
  P.spawnAcc = 200;
  P.mapOpen = false;
  P.amb8 = (PROP[tileAt(P.S.x, P.S.y)] & P_DARK) ? 0 : 48;
  markSeen();
  P.mode = M_PLAY;
}

static void leave() {
  if (P.won) return;
  if (P.mode == M_DEAD) {  // caught mid-fall: wake at the shrine
    P.S.x = P.S.rx;
    P.S.y = P.S.ry;
    P.S.hp = P.S.maxHp;
  }
  store();
}

void reset() {
  engine::score = 0;
  engine::onLeave = leave;
  P.animMs = 0;
  P.secAcc = P.newMs = 0;
  P.won = false;
  P.hadSave = engine::loadState(STATE_TAG, &P.S, sizeof(P.S)) && P.S.ver == STATE_VER && P.S.x < LW && P.S.y < LH &&
            P.S.maxHp >= 3 && P.S.maxHp <= 8;
  if (P.hadSave) {
    if (!P.S.hp || P.S.hp > P.S.maxHp || !walkable(tileAt(P.S.x, P.S.y))) {
      P.S.x = P.S.rx;
      P.S.y = P.S.ry;
      P.S.hp = P.S.maxHp;
    }
    enterWorld();
    P.mode = M_TITLE;
  } else {
    newGame();
    enterWorld();
    showPic(PIC_GOAL, nullptr);
  }
}

/* ---- drawing ---- */
static void drawPic(uint8_t p, int dim) {
  for (int y = 0; y < 12; y++)
    for (int x = 0; x < 12; x++) {
      char c = (char)pgm_read_byte(&PICS[p][y][x]);
      if (c < '1' || c > '7') continue;
      int v = c - '0' - dim;
      gfx::px((int8_t)x, (int8_t)y, (uint8_t)(v < BR_LOW ? BR_LOW : v));
    }
}

/* Hearts on the top row; with all, keys (left) and shards (right) on the
   bottom one. A dark row under and over them keeps them apart from play. */
static void drawHud(bool all) {
  gfx::hline(0, 11, 0, BR_OFF);
  gfx::hline(0, 11, 1, BR_OFF);
  for (uint8_t i = 0; i < P.S.maxHp; i++) gfx::px((int8_t)i, 0, i < P.S.hp ? BR_BRIGHT : BR_LOW);
  if (!all) return;
  gfx::hline(0, 11, 10, BR_OFF);
  gfx::hline(0, 11, 11, BR_OFF);
  for (uint8_t i = 0; i < P.S.keys && i < 6; i++) gfx::px((int8_t)i, 11, BR_HIGH);
  for (uint8_t i = 0; i < 3; i++) gfx::px((int8_t)(11 - 2 * i), 11, (P.S.shards >> i) & 1 ? BR_MAX : BR_LOW);
}

static void drawMap() {
  for (uint8_t i = 0; i < 132; i++)
    if (P.S.seen[i >> 3] & (1 << (i & 7))) gfx::px((int8_t)(i % 12), (int8_t)(i / 12), BR_LOW);
  if ((P.animMs / 250) & 1) gfx::px((int8_t)(P.S.x / LSECT), (int8_t)(P.S.y / LSECT), BR_MAX);
  for (uint8_t i = 0; i < P.S.keys && i < 6; i++) gfx::px((int8_t)i, 11, BR_HIGH);
  for (uint8_t i = 0; i < 3; i++) gfx::px((int8_t)(11 - 2 * i), 11, (P.S.shards >> i) & 1 ? BR_MAX : BR_LOW);
}

KC_RAM static bool sight(int x0, int y0, int x1, int y1) {
  int dx = absi(x1 - x0), dy = absi(y1 - y0);
  int sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1;
  int err = dx - dy;
  for (;;) {
    int e2 = 2 * err;
    if (e2 > -dy) {
      err -= dy;
      x0 += sx;
    }
    if (e2 < dx) {
      err += dx;
      y0 += sy;
    }
    if (x0 == x1 && y0 == y1) return true;
    if (PROP[P.vt[y0 - P.camY + VM][x0 - P.camX + VM]] & P_OPAQUE) return false;
  }
}

KC_RAM static void glow(int wx, int wy, uint8_t near2, uint8_t mid2, uint8_t far2) {
  for (int y = wy - 3; y <= wy + 3; y++)
    for (int x = wx - 3; x <= wx + 3; x++) {
      int sx = x - P.camX, sy = y - P.camY;
      if ((unsigned)sx >= MATRIX_W || (unsigned)sy >= MATRIX_H) continue;
      int d2 = (x - wx) * (x - wx) + (y - wy) * (y - wy);
      uint8_t l = d2 <= near2 ? 3 : d2 <= mid2 ? 2 : d2 <= far2 ? 1 : 0;
      if (l > (P.lv[sy][sx] & 3)) P.lv[sy][sx] = (uint8_t)((P.lv[sy][sx] & 0x80) | l);
    }
}

/* The light on every pixel of the view. shrink (0..256) pulls your own
   light in (a fall). */
KC_RAM static void light(int shrink) {
  P.camX = P.S.x - 6;
  P.camY = P.S.y - 6;
  if (P.camX < 0) P.camX = 0;
  if (P.camY < 0) P.camY = 0;
  if (P.camX > LW - MATRIX_W) P.camX = LW - MATRIX_W;
  if (P.camY > LH - MATRIX_H) P.camY = LH - MATRIX_H;
  for (int y = 0; y < VW; y++)
    for (int x = 0; x < VW; x++) P.vt[y][x] = tileAt(P.camX - VM + x, P.camY - VM + y);

  bool lamp = P.S.items & IT_LANTERN;
  int far2 = lamp ? 34 : 13, mid2 = lamp ? 20 : 8, near2 = lamp ? 10 : 4;
  if (P.flick) far2 = far2 * 3 / 4;
  far2 = far2 * (256 - shrink) >> 8;
  mid2 = mid2 * (256 - shrink) >> 8;
  near2 = near2 * (256 - shrink) >> 8;
  uint8_t amb = (uint8_t)(P.amb8 >> 4);
  for (int sy = 0; sy < MATRIX_H; sy++)
    for (int sx = 0; sx < MATRIX_W; sx++) {
      int wx = P.camX + sx, wy = P.camY + sy;
      uint8_t t = P.vt[sy + VM][sx + VM];
      bool in = roofed(t, wx, wy);
      if (!in && amb == 3) {
        P.lv[sy][sx] = 0x83;
        continue;
      }
      bool see = (wx == P.S.x && wy == P.S.y) || sight(P.S.x, P.S.y, wx, wy);
      uint8_t l = 0;
      if (see) {
        int d2 = (wx - P.S.x) * (wx - P.S.x) + (wy - P.S.y) * (wy - P.S.y);
        l = d2 <= near2 ? 3 : d2 <= mid2 ? 2 : d2 <= far2 ? 1 : 0;
        if (shrink >= 256) l = 0;
      }
      if (!in && amb > l) l = amb;
      P.lv[sy][sx] = (uint8_t)(l | (see || (!in && amb) ? 0x80 : 0));
    }
  /* what glows lights its surroundings (where you can see them) */
  for (int y = 0; y < VW; y++)
    for (int x = 0; x < VW; x++) {
      uint8_t t = P.vt[y][x];
      int wx = P.camX - VM + x, wy = P.camY - VM + y;
      if (t == T_TORCH) {
        bool low = ((hsh(wx, wy) + P.animMs / 128) & 7) == 0;
        glow(wx, wy, low ? 1 : 2, low ? 4 : 5, low ? 8 : 10);
      } else if (t == T_LAVA) {
        glow(wx, wy, 0, 0, 2);
      }
    }
  for (uint8_t i = N_FLAGGED; i < N_OBJS; i++)
    if (OBJS[i].kind == O_SHRINE) glow(OBJS[i].x, OBJS[i].y, 0, 1, 4);
  for (int sy = 0; sy < MATRIX_H; sy++)
    for (int sx = 0; sx < MATRIX_W; sx++)
      if (!(P.lv[sy][sx] & 0x80)) P.lv[sy][sx] = 0;
}

/* A thing of level v under the light at screen (sx, sy): 0 = unseen. */
KC_RAM static uint8_t lit(int sx, int sy, uint8_t v) {
  if ((unsigned)sx >= MATRIX_W || (unsigned)sy >= MATRIX_H) return 0;
  uint8_t l = P.lv[sy][sx] & 3;
  if (!l) return 0;
  int o = v - (3 - l);
  return (uint8_t)(o < BR_LOW ? BR_LOW : o);
}

static void drawWorld() {
  for (int sy = 0; sy < MATRIX_H; sy++)
    for (int sx = 0; sx < MATRIX_W; sx++) {
      uint8_t L = P.lv[sy][sx];
      if (!(L & 0x80)) continue;
      int x = P.camX + sx, y = P.camY + sy;
      uint8_t t = P.vt[sy + VM][sx + VM], h = hsh(x, y), v = 0;
      bool own = false;  // shows by itself
      switch (t) {
        case T_GRASS:  // the ground you walk on is dark (grass, paths, flowers, cave floor, tiles)
        case T_FLOWER:
        case T_PATH: break;
        case T_TREE:
        case T_BRIDGE: v = BR_LOW; break;
        case T_WATER: v = ((uint8_t)(x * 2 + y * 3 + (P.animMs >> 8)) % 6 < 2) ? BR_LOW : 0; break;  // moving ripples
        case T_ROCK:
        case T_ROCKD: v = BR_MID; break;
        case T_CAVE:
        case T_TILE: break;
        case T_LAVA:
          v = (((h >> 2) + P.animMs / 160) & 3) == 0 ? BR_BRIGHT : BR_HIGH;
          own = true;
          break;
        case T_TORCH:
          v = ((h + P.animMs / 128) & 7) == 0 ? BR_MID : BR_BRIGHT;  // the flicker tells it from a key
          own = true;
          break;
        case T_GLOOM: {
          int d2 = (x - P.S.x) * (x - P.S.x) + (y - P.S.y) * (y - P.S.y);
          v = ((P.S.items & IT_LANTERN) && d2 <= 8) ? 0 : (((h + P.animMs / 200) & 3) ? BR_LOW : 0);  // moving holes
          own = true;
          break;
        }
        case T_BRAMBLE: v = ((h + P.animMs / 512) & 1) ? BR_LOW : BR_MID; break;  // never gone: it blocks
        case T_CRACK: v = ((P.animMs / 128 + h) % 12 == 0) ? BR_LOW : BR_MID; break;
        case T_DOOR:
          v = (P.animMs / 400) & 1 ? BR_BRIGHT : BR_MID;
          own = true;
          break;
        case T_SGATE:
          v = (uint8_t)(BR_LOW + ((x + P.animMs / 128) & 3));
          own = true;
          break;
        default: break;
      }
      if (!v) continue;
      gfx::px((int8_t)sx, (int8_t)sy, own ? v : lit(sx, sy, v));
    }

  for (uint8_t i = N_GATES; i < N_OBJS; i++) {
    const LObj& o = OBJS[i];
    int sx = o.x - P.camX, sy = o.y - P.camY;
    if ((unsigned)sx >= MATRIX_W || (unsigned)sy >= MATRIX_H || !(P.lv[sy][sx] & 0x80)) continue;
    if (i < N_FLAGGED && flag(i)) continue;
    uint8_t v;
    switch (o.kind) {
      case O_CHEST: v = lit(sx, sy, (P.animMs / 300) & 1 ? BR_BRIGHT : BR_MID); break;
      case O_KEY: v = lit(sx, sy, BR_BRIGHT); break;
      case O_GEM: v = lit(sx, sy, ((P.animMs / 128 + hsh(o.x, o.y)) & 7) == 0 ? BR_MAX : BR_HIGH); break;
      case O_HEART: v = lit(sx, sy, (P.animMs / 200) & 1 ? BR_MAX : BR_HIGH); break;
      case O_SHRINE: {
        uint8_t p = (uint8_t)((P.animMs / 180) & 7);
        v = (uint8_t)(BR_LOW + (p < 4 ? p : 7 - p));
        break;
      }
      default: v = (P.animMs / 800) & 1 ? lit(sx, sy, BR_LOW) : 0;  // a sign: soft and slow
    }
    if (v) gfx::px((int8_t)sx, (int8_t)sy, v);
  }
  for (uint8_t i = 0; i < MAX_DROPS; i++)
    if (P.drops[i].ms && (P.drops[i].ms > 2000 || (P.animMs / 100) & 1)) {
      int sx = P.drops[i].x - P.camX, sy = P.drops[i].y - P.camY;
      uint8_t v = lit(sx, sy, (P.animMs / 200) & 1 ? BR_BRIGHT : BR_MID);  // blinks: a slime has its light
      if (v) gfx::px((int8_t)sx, (int8_t)sy, v);
    }

  for (uint8_t i = 0; i < MAX_EN; i++) {
    const En& e = P.en[i];
    if (e.kind == E_NONE) continue;
    uint8_t v = BR_HIGH;
    switch (e.kind) {
      case E_BAT: v = (P.animMs / 80) & 1 ? BR_HIGH : BR_LOW; break;
      case E_KNIGHT: v = (P.animMs / 300) & 1 ? BR_HIGH : BR_MID; break;
      case E_WISP: v = (P.animMs / 250) & 1 ? BR_MID : BR_LOW; break;
      case E_BOSS1:
      case E_BOSS3:
        if (e.st == 1 && (P.animMs / 60) & 1) v = BR_MAX;  // winding up
        break;
      default: break;
    }
    if (e.flash && (e.flash & 2)) v = BR_MAX;
    int s = isBoss(e.kind) ? 1 : 0;
    for (int b = 0; b <= s; b++)
      for (int a = 0; a <= s; a++) {
        int sx = e.x + a - P.camX, sy = e.y + b - P.camY;
        uint8_t o = lit(sx, sy, v);
        if (e.kind == E_BOSS3 && (P.lv[sy < 0 || sy > 11 ? 0 : sy][sx < 0 || sx > 11 ? 0 : sx] & 3) < 2 &&
            !e.flash)
          o = 0;  // the Heart shows only close to a light
        if (o) gfx::px((int8_t)sx, (int8_t)sy, o);
      }
  }
  for (uint8_t i = 0; i < MAX_SHOTS; i++)
    if (P.shots[i].on) {
      int sx = P.shots[i].x - P.camX, sy = P.shots[i].y - P.camY;
      if ((unsigned)sx < MATRIX_W && (unsigned)sy < MATRIX_H && (P.lv[sy][sx] & 0x80))
        gfx::px((int8_t)sx, (int8_t)sy, (P.animMs / 60) & 1 ? BR_HIGH : BR_LOW);
    }

  if (P.slashMs) {
    int8_t xs[4], ys[4];
    slashCells(xs, ys);
    bool wall = PROP[tileAt(P.S.x + xs[0], P.S.y + ys[0])] & P_OPAQUE;
    for (uint8_t k = 0; k < 4; k++)
      if (!(k == 1 && wall)) gfx::px((int8_t)(P.S.x + xs[k] - P.camX), (int8_t)(P.S.y + ys[k] - P.camY), BR_BRIGHT);
  }
  if (!P.invulMs || (P.animMs / 80) & 1) gfx::px((int8_t)(P.S.x - P.camX), (int8_t)(P.S.y - P.camY), BR_MAX);
}

/* ---- a frame ---- */
static void play() {
  P.secAcc += FRAME_MS;
  if (P.secAcc >= 1000) {
    P.secAcc -= 1000;
    P.S.secs++;
  }
  if (P.slashMs) P.slashMs = P.slashMs > FRAME_MS ? P.slashMs - FRAME_MS : 0;
  if (P.slashCool) P.slashCool = P.slashCool > FRAME_MS ? P.slashCool - FRAME_MS : 0;
  if (P.invulMs) P.invulMs = P.invulMs > FRAME_MS ? P.invulMs - FRAME_MS : 0;
  if (P.hudMs) P.hudMs = P.hudMs > FRAME_MS ? P.hudMs - FRAME_MS : 0;
  if (P.bumpCool) P.bumpCool = P.bumpCool > FRAME_MS ? P.bumpCool - FRAME_MS : 0;
  for (uint8_t i = 0; i < MAX_DROPS; i++)
    if (P.drops[i].ms) P.drops[i].ms = P.drops[i].ms > FRAME_MS ? P.drops[i].ms - FRAME_MS : 0;

  /* B: a tap shows the pips, a hold the map (the world waits) */
  if (input::held(BTN_B)) {
    if (P.bMs < 60000) P.bMs += FRAME_MS;
    if (P.bMs >= MAP_HOLD_MS && !P.mapOpen) {
      P.mapOpen = true;
      sound::sfx(FX_MAP);
    }
  } else {
    if (P.bMs && !P.mapOpen) {
      P.hudMs = HUD_MS;
      P.hudFull = true;
    }
    P.bMs = 0;
    P.mapOpen = false;
  }
  if (P.mapOpen) {
    input::pressed(BTN_ALL);
    return;
  }

  int dx = input::dx(), dy = input::dy();
  if (input::pressed(BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT)) P.stepAcc = STEP_MS;
  if (dx || dy) {
    if (dy && !(dx && (P.S.face & 1))) P.S.face = dy < 0 ? 0 : 2;
    else if (dx) P.S.face = dx > 0 ? 1 : 3;
    if (P.stepAcc < STEP_MS) P.stepAcc += FRAME_MS;
    if (P.stepAcc >= STEP_MS) {
      P.stepAcc = 0;
      if (dx) tryStep(dx, 0);
      if (dy && P.mode == M_PLAY) tryStep(0, dy);
    }
  } else {
    P.stepAcc = STEP_MS;
  }
  if (P.mode != M_PLAY) return;
  if (input::pressed(BTN_A)) slash();
  if (P.mode != M_PLAY) return;
  updateEnemies();

  /* the daylight on you follows the ground you stand on */
  uint8_t want = (PROP[tileAt(P.S.x, P.S.y)] & P_DARK) ? 0 : 48;
  if (P.amb8 < want) P.amb8 += 2;
  if (P.amb8 > want) P.amb8 -= 2;
}

uint8_t frame() {
  P.animMs += FRAME_MS;
  P.flickAcc += FRAME_MS;
  if (P.flickAcc >= 150) {
    P.flickAcc = 0;
    P.flick = random(4) == 0;
  }
  gfx::clear();

  switch (P.mode) {
    case M_TITLE:
      /* a game is kept: A or the D-pad carries on, B held starts anew */
      drawPic(PIC_LANTERN, P.flick ? 1 : 0);
      if (input::held(BTN_B) && !input::held(BTN_A)) {
        P.newMs += FRAME_MS;
        gfx::hline(0, (int8_t)(P.newMs * 12 / NEW_HOLD_MS), 11, BR_HIGH);
        if (P.newMs >= NEW_HOLD_MS) {
          newGame();
          enterWorld();
          showPic(PIC_GOAL, nullptr);
        }
      } else {
        P.newMs = 0;
        if (input::pressed(BTN_A | BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT)) P.mode = M_PLAY;
      }
      input::pressed(BTN_B);
      return GAME_ON;

    case M_PIC:
      drawPic(P.pic, P.hint ? 3 : 0);
      if (P.hint && (P.hintDx || P.hintDy) && (P.animMs / 250) & 1) {
        int tx = P.hintDx > 0 ? 11 : P.hintDx < 0 ? 0 : 6, ty = P.hintDy > 0 ? 11 : P.hintDy < 0 ? 0 : 6;
        gfx::fillRect((int8_t)(tx - P.hintDx - 1), (int8_t)(ty - P.hintDy - 1), 3, 3, BR_OFF);
        gfx::px((int8_t)tx, (int8_t)ty, BR_MAX);
        if (P.hintDx && P.hintDy) {
          gfx::px((int8_t)(tx - P.hintDx), (int8_t)ty, BR_MAX);
          gfx::px((int8_t)tx, (int8_t)(ty - P.hintDy), BR_MAX);
          gfx::px((int8_t)(tx - P.hintDx), (int8_t)(ty - P.hintDy), BR_MAX);
        } else {
          gfx::px((int8_t)(tx - P.hintDx + P.hintDy), (int8_t)(ty - P.hintDy + P.hintDx), BR_MAX);
          gfx::px((int8_t)(tx - P.hintDx - P.hintDy), (int8_t)(ty - P.hintDy - P.hintDx), BR_MAX);
          gfx::px((int8_t)(tx - P.hintDx), (int8_t)(ty - P.hintDy), BR_MAX);
        }
      }
      if (P.picMs < 60000) P.picMs += FRAME_MS;
      if (P.picMs < 500) {
        input::pressed(BTN_ALL);  // a press from before doesn't close it
      } else if (input::pressed(BTN_ALL)) {
        if (P.won) {
          uint32_t t = P.S.secs / 2;
          int32_t sc = 500 + 100 * (P.S.gems + P.S.maxHp - 3) + (t < 900 ? 900 - (int32_t)t : 0) -
                       25 * (int32_t)P.S.deaths;
          engine::score = (uint16_t)(sc < 100 ? 100 : sc);
          engine::clearState(STATE_TAG);
          return GAME_WIN;
        }
        P.mode = M_PLAY;
        P.stepAcc = 0;
      }
      return GAME_ON;

    case M_DEAD:
      /* your light closes in, then you wake at the shrine */
      P.deadMs += FRAME_MS;
      light(P.deadMs >= 1000 ? 256 : P.deadMs * 256 / 1000);
      drawWorld();
      if (P.deadMs >= 1500) {
        P.S.x = P.S.rx;
        P.S.y = P.S.ry;
        P.S.hp = P.S.maxHp;
        P.S.deaths++;
        enterWorld();
        P.hudMs = HUD_MS;
        P.hudFull = false;
      }
      return GAME_ON;

    default:
      play();
      if (P.mode == M_PIC) {  // something was found this frame
        drawPic(P.pic, P.hint ? 3 : 0);
        return GAME_ON;
      }
      if (P.mapOpen) {
        drawMap();
        return GAME_ON;
      }
      light(0);
      drawWorld();
      if (P.hudMs) drawHud(P.hudFull);
      return GAME_ON;
  }
}

/* ---- for the tests ---- */
State& testState() { return P.S; }
uint8_t testMode() { return P.mode; }
uint8_t testTile(int x, int y) { return tileAt(x, y); }
void testWarp(int x, int y) {
  P.S.x = (uint8_t)x;
  P.S.y = (uint8_t)y;
  enterWorld();
}
int testEnemies() {
  int n = 0;
  for (uint8_t i = 0; i < MAX_EN; i++) n += P.en[i].kind != E_NONE;
  return n;
}
int testEnemyHp(uint8_t kind) {
  for (uint8_t i = 0; i < MAX_EN; i++)
    if (P.en[i].kind == kind) return P.en[i].hp;
  return -1;
}
void testSetEnemyHp(uint8_t kind, uint8_t hp) {
  for (uint8_t i = 0; i < MAX_EN; i++)
    if (P.en[i].kind == kind) P.en[i].hp = hp;
}
int testObjects() { return N_OBJS; }
void testObject(int i, int* x, int* y, int* kind) {
  *x = OBJS[i].x;
  *y = OBJS[i].y;
  *kind = OBJS[i].kind;
}
bool testWalkable(int x, int y) {
  uint8_t t = tileAt(x, y);
  return walkable(t) && t != T_LAVA;
}
bool testEnemyPos(uint8_t kind, int* x, int* y) {
  for (uint8_t i = 0; i < MAX_EN; i++)
    if (P.en[i].kind == kind) {
      *x = P.en[i].x;
      *y = P.en[i].y;
      return true;
    }
  return false;
}
int testCamX() { return P.camX; }
int testCamY() { return P.camY; }

static const char NAME[] PROGMEM = "LANTERN";
static const char LABEL[] PROGMEM = "SCORE ";
static const uint16_t ICON[12] PROGMEM = {0x0F0, 0x108, 0x0F0, 0x1F8, 0x264, 0x264, 0x264, 0x264,
                                          0x1F8, 0x1F8, 0x3FC, 0x000};

}  // namespace lantern

extern const GameDef GAME_LANTERN = {lantern::reset,      lantern::frame,   lantern::NAME,
                                     lantern::LABEL,      lantern::ICON,    lantern::TUNE_INTRO,
                                     nullptr,             lantern::TUNE_WIN, 0};
