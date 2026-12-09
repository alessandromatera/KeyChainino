/*
 * PALACE — careful steps, ledges, traps and sword fights, in the style of the old flip-screen climbing
 * games (original: its own rooms, look and tunes). Get out through the levels' doors; no clock. The
 * level reached is kept (an item: save.h ITEM_PALACE); a death sends you back to the level's start with
 * full health, as often as it takes.
 *
 * A room is twelve tiles of one column across and three floors of four rows down (rows 4k..4k+2 the
 * headroom, row 4k+3 the floor). Across, the room is the screen: walk off an edge and the next room shows.
 * Up and down the screen follows the hero: his floor is the middle one of the three shown, so the floor
 * above (the ledge and the hole you climb through) and the floor below (where a drop lands) are always in
 * sight, whichever room they are in; it slides a row a frame as he climbs, drops or falls, and stops at
 * the level's top and bottom. (Until 2026-11-22 the screen was the room up and down too: a top floor's way
 * up was in the room above's floor, out of sight, shown by a blinking dot only, and a drop from a bottom
 * floor landed on a floor out of sight: every floor up or down must be visible to climb or descend.) The hero is one
 * column wide and three rows tall; a pose borrows a pixel (the legs, a knee, the sword). The mockups are firmware/docs/palace-mockups/ (the look,
 * health A, the lights; the poses there are the ones here).
 *
 * Left / Right held: run (a tile each RUN_MS), off an edge you fall, into spikes you die; the other way
 * the hero turns first (TURN_MS: a tap only turns). B held + Left /
 * Right pressed: a careful step, never off an edge, safe over spikes (facing the other way it turns). A:
 * jump, standing two tiles on (over a one-tile gap), running four (over three). Up under a gap with a
 * floor beside it above: jump and hang from that ledge; Up held pulls you up. Down at an edge: hang from
 * it; Down again drops, Up climbs back. Falling, Up held grabs a ledge you pass. A fall of one floor is
 * safe, two cost a pip, three kill. Up at the open exit door: the next level. B tapped: your pips.
 *
 * A guard on your floor in your room: you both draw, three tiles apart. A strikes (it lands three tiles
 * on), B parries, Left / Right step in or back. The guard's blade goes back before he strikes (the
 * tell): parry then and he staggers, open to a strike. Better guards tell less, think faster, block
 * more and take more hits.
 *
 * Traps: spikes spring up when you are two tiles away; loose floor shakes under you and falls (it hurts
 * whoever is below); the chopper's blade shuts across its tile every 1.5 s; a plate opens its gate (for
 * good); the exit's plate opens the door. Potions: one pip back, a big one a pip more for good.
 *
 * Lights (GAMES.md, four): the hero and his sword BR_MAX; guards, spikes, the blade BR_HIGH; floors and
 * walls BR_MID; gates, plates, the exit door, the chopper's slot, health pips BR_LOW. Potions blink
 * BR_MAX / BR_LOW.
 *
 * The levels are made by tools/palace_levels.py (palace_levels.h), which also proves each can be
 * finished; the host tests play the solver's route through this code. The score, shown at the end of the
 * last level: 2000, plus 100 a pip gained, less 20 a death (never under 100).
 */
#include "display.h"
#include "engine.h"
#include "gfx.h"
#include "input.h"
#include "save.h"
#include "sound.h"

namespace palace {

struct LevelDef {
  const uint8_t* tiles;   // rw * 12 x rh * 3 tiles, floor by floor
  const uint8_t* guards;  // nGuards x (gx, gk, skill)
  uint8_t rw, rh;         // rooms across, down
  uint8_t sx, sk, sleft;  // the start tile, facing left
  uint8_t nGuards;
};

#include "palace_levels.h"

/* tiles (palace_levels.py TILE) */
enum : uint8_t { T_GAP, T_FLOOR, T_WALL, T_SPIKES, T_LOOSE, T_CHOP, T_POTION, T_BIG, T_EXIT, T_EXITPLATE,
                 T_PLATE = 10, T_GATE = 16 };
#define N_LINKS 6

#define RUN_MS 130
#define TURN_MS 200  // Left / Right the other way: the hero turns first, this long (a press this short only turns)
#define STEP_MS 300
#define CROUCH_MS 120
#define AIR_MS 120
#define LAND_MS 120
#define HOP_MS 240
#define REACH_MS 150
#define HANG_MIN_MS 200
#define CLIMB_MS 320
#define CLIMB1_MS 200  // the climb pose, then crouched on the ledge
#define FALL_ROW_MS 40
#define DEAD_MS 1400
#define EXIT_MS 900
#define LEVEL_CARD_MS 1500
#define NEW_HOLD_MS 2000
#define LOOSE_MS 450
#define DEBRIS_ROW_MS 40
#define GATE_STEP_MS 150
#define DOOR_STEP_MS 200
#define CHOP_CYCLE_MS 1500
#define CHOP_SHUT_MS 200
#define SPIKE_NEAR 2
#define HP_SHOW_MS 1500
#define HP_START 3
#define HP_MAX 6
/* the fight */
#define FIGHT_DIST 3   // en garde; a strike lands this far
#define FSTEP_MS 220
#define STRIKE_MS 220
#define STRIKE_HIT_MS 80
#define RECOVER_MS 160
#define PARRY_MS 320
#define PARRY_COOL_MS 180
#define HURT_MS 400
#define STAGGER_MS 450
#define GUARD_STEP_MS 380
#define GUARD_DEAD_MS 800
#define MAX_GUARDS 6
#define MAX_LOOSE 16
#define MAX_POTIONS 8
#define MAX_SHAKE 4
#define MAX_DEBRIS 4

#define SAVE_VER 1

/* What is kept (save.h ITEM_PALACE). */
struct Save {
  uint8_t ver;
  uint8_t level;   // the level reached, from 0
  uint8_t maxHp;   // pips, HP_START.. HP_MAX
  uint8_t pad;
  uint16_t deaths;
  uint16_t big;    // levels whose big potion is drunk (bit per level)
};
static_assert(sizeof(Save) == 8, "the kept bytes");

enum : uint8_t { M_TITLE, M_LEVEL, M_PLAY };
enum : uint8_t { A_IDLE, A_RUN, A_STEP, A_CROUCH, A_AIR, A_LAND, A_HOP, A_REACH, A_HANGDOWN, A_HANG,
                 A_CLIMB, A_FALL, A_DEAD, A_EXIT, A_FSTEP, A_STRIKE, A_RECOVER, A_PARRY, A_HURT, A_TURN };
enum : uint8_t { G_IDLE, G_STEP, G_WINDUP, G_STRIKE, G_RECOVER, G_PARRY, G_HURT, G_STAGGER, G_DEAD, G_GONE };
enum : uint8_t { HOW_RUN, HOW_STEP, HOW_JUMP, HOW_FALL, HOW_CLIMB };

/* ---- poses: (dx, dy) facing right, dy from the top headroom row (palace mockups' POSE) ---- */
enum : uint8_t { P_STAND, P_STRIDE, P_STEPF, P_CROUCH, P_LEAP, P_HANG, P_CLIMB, P_DEAD, P_GARDE, P_WINDUP,
                 P_STRIKE, P_PARRY };
static const int8_t POSES[][11] PROGMEM = {
    {3, 0, 0, 0, 1, 0, 2},                  // stand
    {4, 0, 0, 0, 1, -1, 2, 1, 2},           // stride: legs apart
    {4, 0, 0, 0, 1, 0, 2, 1, 2},            // careful step: a foot forward
    {3, 0, 1, 0, 2, 1, 2},                  // crouch
    {4, 0, 0, 0, 1, 1, 1, -1, 2},           // leap: front knee up, back leg out
    {4, 0, -2, 0, -1, 0, 0, 0, 1},          // hang (from the floor below the ledge): hands up, head in the gap
    {3, 1, -3, 1, -2, 0, -1},               // pulling up onto the ledge
    {3, -1, 2, 0, 2, 1, 2},                 // dead
    {4, 0, 0, 0, 1, 0, 2, 1, 1},            // en garde
    {4, 0, 0, 0, 1, 0, 2, -1, 0},           // the tell: the blade back
    {5, 0, 0, 0, 1, 0, 2, 1, 1, 2, 1},      // the lunge
    {5, 0, 0, 0, 1, 0, 2, 1, 0, 1, 1},      // the parry: the blade upright
};

static const char NAME[] PROGMEM = "PALACE";
static const char LABEL[] PROGMEM = "SCORE ";
/* a dome on two towers over an arched door */
static const uint16_t ICON[12] PROGMEM = {0x060, 0x0F0, 0x1F8, 0x1F8, 0x909, 0x909, 0xFFF, 0xF9F,
                                          0xF0F, 0xF0F, 0xF0F, 0x000};


/* ---- sound: tones only (melodic, no noise) ---- */
static const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(70), NT(D6, 2), NT(DS6, 2), NT(FS6, 2), NT(G6, 2), NT(A6, 3), NT(G6, 1), NT(FS6, 2), NT(DS6, 2),
    NT(D6, 6), TUNE_END};
static const uint8_t TUNE_DOOR[] PROGMEM = {
    TEMPO(60), NT(D6, 1), NT(FS6, 1), NT(A6, 1), NT(D7, 2), RS(1), NT(A6, 1), NT(D7, 4), TUNE_END};
static const uint8_t TUNE_WIN[] PROGMEM = {
    TEMPO(80), NT(D6, 2), NT(FS6, 2), NT(A6, 2), NT(D7, 4), NT(CS7, 2), NT(AS6, 2), NT(A6, 4), NT(G6, 2),
    NT(A6, 2), NT(AS6, 2), NT(CS7, 2), NT(D7, 8), TUNE_END};
static const Sfx FX_JUMP[] PROGMEM = {{900, 1800, 70, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_LAND[] PROGMEM = {{700, 450, 25, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_GRAB[] PROGMEM = {{1400, 1400, 25, SFX_TONE}, {1900, 1900, 35, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_CLIMB[] PROGMEM = {{1200, 1600, 50, SFX_TONE}, {1600, 2100, 50, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_CLANG[] PROGMEM = {{3300, 3300, 25, SFX_TONE}, {2500, 2500, 50, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_HIT[] PROGMEM = {{2200, 1100, 70, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_HURT[] PROGMEM = {{1500, 500, 160, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_SPIKES[] PROGMEM = {{2600, 3500, 30, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_SHAKE[] PROGMEM = {{1600, 1600, 15, SFX_TONE}, {0, 0, 15, SFX_TONE}, {1500, 1500, 15, SFX_TONE},
                                       {0, 0, 15, SFX_TONE}, {1600, 1600, 15, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_CRASH[] PROGMEM = {{1300, 500, 90, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_GATE[] PROGMEM = {{1047, 1047, 40, SFX_TONE}, {1319, 1319, 40, SFX_TONE},
                                      {1568, 1568, 60, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_POTION[] PROGMEM = {{1568, 1568, 60, SFX_TONE}, {1976, 1976, 60, SFX_TONE},
                                        {2637, 2637, 120, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_BIG[] PROGMEM = {{1568, 1568, 60, SFX_TONE}, {1976, 1976, 60, SFX_TONE},
                                     {2349, 2349, 60, SFX_TONE}, {3136, 3136, 160, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_CHOP[] PROGMEM = {{3000, 1600, 30, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_DEATH[] PROGMEM = {{2000, 1000, 150, SFX_TONE}, {1000, 350, 250, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_GUARD_DOWN[] PROGMEM = {{2600, 1300, 90, SFX_TONE}, {1300, 650, 140, SFX_TONE}, {0, 0, 0, 0}};

/* ---- state ---- */
struct Guard {
  uint8_t gx, gk;
  int8_t face;
  uint8_t hp, skill, act;
  uint16_t t;
  int16_t think;
};
struct Shake {
  uint8_t idx;  // into the loose table, 0xFF none
  uint16_t t;
};
struct Debris {
  uint8_t on, x;
  int16_t y;  // global pixel row
  uint8_t t;
};
struct Pool {
  Save S;
  uint8_t mode, level;
  uint8_t W, K;  // the level in tiles
  const uint8_t* tiles;
  uint32_t levelMs, animMs;
  uint16_t cardMs, newMs, hpShowMs;
  /* the hero */
  int16_t gx, gk, gy;  // tile, floor, top pixel row (4 * gk when standing)
  int16_t camY;        // the screen's top row, in the level's pixel rows (draw(): the hero's floor in the middle)
  int8_t face;
  uint8_t act, n, hp;
  uint16_t t;
  int16_t hcol, hL, fallY0;
  int8_t hside;
  uint8_t runMoved;
  bool jumpBuf, bClean, bWas, struck;
  /* the level's things */
  uint8_t gateH[N_LINKS], opened, doorH;
  bool doorOpen;
  uint8_t nLoose, looseX[MAX_LOOSE], looseK[MAX_LOOSE];
  uint16_t looseFallen;
  uint8_t nPot, potX[MAX_POTIONS], potK[MAX_POTIONS], potTaken;
  Shake shake[MAX_SHAKE];
  Debris deb[MAX_DEBRIS];
  uint8_t nGuards;
  Guard g[MAX_GUARDS];
  uint8_t chopWas;  // the room's choppers were shut last frame (for the snap)
  int16_t spikeX0, spikeK;  // the spikes up last frame: the window's first tile and floor,
  uint8_t spikeUp;          // ... and a bit a tile (for the click when one springs up)
};
GAME_POOL(Pool);

/* ---- the level ----
   rawTile, looseIdx and tileAt run from RAM (KC_RAM, sys.h): the picture and the hero's moves ask for
   hundreds of tiles a frame, a tenth of the chip's time in a round from flash. */
static KC_RAM uint8_t rawTile(int16_t gx, int16_t gk) {
  if (gx < 0 || gk < 0 || gx >= P.W || gk >= P.K) return T_WALL;
  return pgm_read_byte(P.tiles + gk * P.W + gx);
}
static KC_RAM int8_t looseIdx(int16_t gx, int16_t gk) {
  for (uint8_t i = 0; i < P.nLoose; i++)
    if (P.looseX[i] == gx && P.looseK[i] == gk) return (int8_t)i;
  return -1;
}
static KC_RAM uint8_t tileAt(int16_t gx, int16_t gk) {
  uint8_t t = rawTile(gx, gk);
  if (t == T_LOOSE) {
    int8_t i = looseIdx(gx, gk);
    if (i >= 0 && (P.looseFallen >> i) & 1) return T_GAP;
  }
  return t;
}
static bool isGate(uint8_t t) { return t >= T_GATE && t < T_GATE + N_LINKS; }
static bool isPlate(uint8_t t) { return t >= T_PLATE && t < T_PLATE + N_LINKS; }
static bool floorAt(int16_t gx, int16_t gk) { return tileAt(gx, gk) != T_GAP; }
static bool freeAt(int16_t gx, int16_t gk) {
  uint8_t t = tileAt(gx, gk);
  if (t == T_WALL) return false;
  if (isGate(t)) return P.gateH[t - T_GATE] == 0;
  return true;
}
static bool standOk(int16_t gx, int16_t gk) { return freeAt(gx, gk) && floorAt(gx, gk); }
/* Up at (gx, gk) reaches a ledge: a free gap above, a floor beside it (heroUpdate picks the side). */
static bool holeAbove(int16_t gx, int16_t gk) {
  return freeAt(gx, gk - 1) && !floorAt(gx, gk - 1) && (standOk(gx - 1, gk - 1) || standOk(gx + 1, gk - 1));
}
static int8_t potIdx(int16_t gx, int16_t gk) {
  for (uint8_t i = 0; i < P.nPot; i++)
    if (P.potX[i] == gx && P.potK[i] == gk) return (int8_t)i;
  return -1;
}
static bool chopShut(int16_t gx) { return (P.levelMs + (uint32_t)gx * 137u) % CHOP_CYCLE_MS < CHOP_SHUT_MS; }

static const LevelDef& def() { return LEVELS[P.level]; }

/* The top row of the floor the hero is on, hangs in or falls through, in the level's pixel rows. */
static int16_t heroTop();
/* Where the screen's top row goes: the hero's floor the middle of the three shown (one floor above it, one
   below), held inside the level. */
static int16_t camWant() {
  int16_t y = (int16_t)(heroTop() - 4), most = (int16_t)(4 * (P.K - 3));
  return y < 0 ? 0 : y > most ? most : y;
}

static void loadLevel() {
  const LevelDef& d = def();
  P.tiles = (const uint8_t*)pgm_read_ptr(&d.tiles);
  P.W = (uint8_t)(pgm_read_byte(&d.rw) * 12);
  P.K = (uint8_t)(pgm_read_byte(&d.rh) * 3);
  P.levelMs = 0;
  P.opened = 0;
  P.doorOpen = false;
  P.doorH = 3;
  for (uint8_t i = 0; i < N_LINKS; i++) P.gateH[i] = 3;
  P.nLoose = P.nPot = 0;
  P.looseFallen = 0;
  P.potTaken = 0;
  for (int16_t k = 0; k < P.K; k++)
    for (int16_t x = 0; x < P.W; x++) {
      uint8_t t = rawTile(x, k);
      if (t == T_LOOSE && P.nLoose < MAX_LOOSE) {
        P.looseX[P.nLoose] = (uint8_t)x;
        P.looseK[P.nLoose++] = (uint8_t)k;
      } else if ((t == T_POTION || t == T_BIG) && P.nPot < MAX_POTIONS) {
        if (t == T_BIG && ((P.S.big >> P.level) & 1)) P.potTaken |= (uint8_t)(1 << P.nPot);
        P.potX[P.nPot] = (uint8_t)x;
        P.potK[P.nPot++] = (uint8_t)k;
      }
    }
  for (uint8_t i = 0; i < MAX_SHAKE; i++) P.shake[i].idx = 0xFF;
  for (uint8_t i = 0; i < MAX_DEBRIS; i++) P.deb[i].on = 0;
  const uint8_t* gp = (const uint8_t*)pgm_read_ptr(&d.guards);
  P.nGuards = pgm_read_byte(&d.nGuards);
  if (P.nGuards > MAX_GUARDS) P.nGuards = MAX_GUARDS;
  for (uint8_t i = 0; i < P.nGuards; i++) {
    Guard& g = P.g[i];
    g.gx = pgm_read_byte(gp + 3 * i);
    g.gk = pgm_read_byte(gp + 3 * i + 1);
    g.skill = pgm_read_byte(gp + 3 * i + 2);
    g.hp = (uint8_t)(2 + g.skill / 3);
    g.face = (g.gx % 12) >= 6 ? -1 : 1;
    g.act = G_IDLE;
    g.t = 0;
    g.think = 800;
  }
  P.gx = pgm_read_byte(&d.sx);
  P.gk = pgm_read_byte(&d.sk);
  P.gy = (int16_t)(4 * P.gk);
  P.face = pgm_read_byte(&d.sleft) ? -1 : 1;
  P.act = A_IDLE;
  P.t = 0;
  P.camY = camWant();
  P.hp = P.S.maxHp;
  P.runMoved = 0;
  P.jumpBuf = P.bClean = false;
  P.chopWas = 0;
  P.spikeUp = 0;
  input::pressed(BTN_ALL);
}

/* ---- the hero ---- */
static void die() {
  if (P.act == A_DEAD) return;
  P.act = A_DEAD;
  P.t = 0;
  P.hp = 0;
  if (P.S.deaths < 0xFFFF) P.S.deaths++;
  sound::sfx(FX_DEATH);
}
static bool hurt(uint8_t n) {  // true if still alive
  P.hpShowMs = HP_SHOW_MS;
  if (P.hp <= n) {
    die();
    return false;
  }
  P.hp = (uint8_t)(P.hp - n);
  sound::sfx(FX_HURT);
  return true;
}
static void startFall() {
  P.fallY0 = P.gy;
  P.act = A_FALL;
  P.t = 0;
}
static void startShake(int16_t gx, int16_t gk) {
  int8_t i = looseIdx(gx, gk);
  if (i < 0 || ((P.looseFallen >> i) & 1)) return;
  for (uint8_t s = 0; s < MAX_SHAKE; s++)
    if (P.shake[s].idx == (uint8_t)i) return;  // already going
  for (uint8_t s = 0; s < MAX_SHAKE; s++)
    if (P.shake[s].idx == 0xFF) {
      P.shake[s].idx = (uint8_t)i;
      P.shake[s].t = 0;
      sound::sfx(FX_SHAKE);
      return;
    }
}
/* Standing on the tile now: what it does. */
static void arrive(uint8_t how) {
  uint8_t t = tileAt(P.gx, P.gk);
  if (t == T_SPIKES && (how == HOW_RUN || how == HOW_JUMP || how == HOW_FALL)) {
    die();
    return;
  }
  if (isPlate(t)) {
    uint8_t b = (uint8_t)(1 << (t - T_PLATE));
    if (!(P.opened & b)) {
      P.opened |= b;
      sound::sfx(FX_GATE);
    }
  } else if (t == T_EXITPLATE && !P.doorOpen) {
    P.doorOpen = true;
    sound::sfx(FX_GATE);
  } else if (t == T_POTION || t == T_BIG) {
    int8_t i = potIdx(P.gx, P.gk);
    if (i >= 0 && !((P.potTaken >> i) & 1)) {
      P.potTaken |= (uint8_t)(1 << i);
      if (t == T_BIG) {
        if (P.S.maxHp < HP_MAX) P.S.maxHp++;
        P.S.big |= (uint16_t)(1 << P.level);
        P.hp = P.S.maxHp;
        sound::sfx(FX_BIG);
      } else {
        if (P.hp < P.S.maxHp) P.hp++;
        sound::sfx(FX_POTION);
      }
      P.hpShowMs = HP_SHOW_MS;
    }
  } else if (t == T_LOOSE) {
    startShake(P.gx, P.gk);
  }
}
static void startHang(int16_t col, int16_t L, int8_t side) {
  P.hcol = col;
  P.hL = L;
  P.hside = side;
  P.face = side;
  P.act = A_HANG;
  P.t = 0;
}
static void land(uint8_t how) {
  if (floorAt(P.gx, P.gk)) {
    arrive(how);
    if (P.act == A_DEAD) return;
    P.act = A_LAND;
    P.t = 0;
    sound::sfx(FX_LAND);
    return;
  }
  if (input::held(BTN_UP) && standOk(P.gx + P.face, P.gk)) {  // grab the far edge
    startHang(P.gx, P.gk, P.face);
    sound::sfx(FX_GRAB);
    return;
  }
  startFall();
}
/* One tile of a jump (n tiles to go; the last is the landing). */
static void airStep() {
  if (P.n == 0 || !freeAt(P.gx + P.face, P.gk)) {
    land(HOW_JUMP);
    return;
  }
  P.gx += P.face;
  if (--P.n == 0) {
    land(HOW_JUMP);
    return;
  }
  P.act = A_AIR;
  P.t = 0;
}
static void startJump(uint8_t tiles) {
  P.n = tiles;
  P.jumpBuf = false;
  sound::sfx(FX_JUMP);
  if (tiles == 2) {
    P.act = A_CROUCH;
    P.t = 0;
  } else {
    airStep();
  }
}
static bool startRun(int8_t d) {
  bool going = P.act == A_RUN && P.face == d;
  P.face = d;
  if (!freeAt(P.gx + d, P.gk)) {
    P.act = A_IDLE;
    P.runMoved = 0;
    return false;
  }
  P.gx += d;
  P.act = A_RUN;
  P.t = 0;
  P.runMoved = going ? (uint8_t)(P.runMoved < 250 ? P.runMoved + 1 : 250) : 1;
  if (!floorAt(P.gx, P.gk)) {
    startFall();
    return true;
  }
  arrive(HOW_RUN);
  return true;
}
static void fallRow() {
  P.gy++;
  if ((P.gy & 3) == 3 && input::held(BTN_UP)) {  // the head at a floor row: grab a ledge beside the gap
    int16_t L = (int16_t)((P.gy - 3) / 4);
    if (!floorAt(P.gx, L))
      for (int8_t s = 0; s < 2; s++) {
        int8_t side = s ? (int8_t)-P.face : P.face;
        if (standOk(P.gx + side, L)) {
          startHang(P.gx, L, side);
          sound::sfx(FX_GRAB);
          return;
        }
      }
  }
  if ((P.gy & 3) == 0) {
    int16_t k = (int16_t)(P.gy / 4);
    if (k >= P.K) {
      die();
      return;
    }
    if (floorAt(P.gx, k)) {
      P.gk = k;
      int16_t floors = (int16_t)((P.gy - P.fallY0) / 4);
      if (floors >= 3) {
        die();
        return;
      }
      if (floors == 2 && !hurt(1)) return;
      land(HOW_FALL);
      input::pressed(BTN_ALL);  // nothing pressed in the air carries on
    }
  }
}

/* ---- guards ---- */
static bool sameRoom(int16_t ax, int16_t ak, int16_t bx, int16_t bk) {
  return ax / 12 == bx / 12 && ak / 3 == bk / 3;
}
static bool heroOnFloor() {
  return P.act != A_FALL && P.act != A_HANG && P.act != A_CLIMB && P.act != A_AIR && P.act != A_DEAD &&
         P.act != A_EXIT && P.act != A_REACH;
}
static bool guardActive(const Guard& g) {
  return g.act < G_DEAD && heroOnFloor() && g.gk == P.gk && sameRoom(g.gx, g.gk, P.gx, P.gk);
}
static int8_t fightGuard() {  // the nearest active guard, -1 none
  int8_t best = -1;
  int16_t bd = 99;
  for (uint8_t i = 0; i < P.nGuards; i++)
    if (guardActive(P.g[i])) {
      int16_t d = (int16_t)abs(P.g[i].gx - P.gx);
      if (d < bd) {
        bd = d;
        best = (int8_t)i;
      }
    }
  return best;
}
static bool guardCanStand(const Guard& g, int16_t x) {
  if (!sameRoom(x, g.gk, g.gx, g.gk) || !standOk(x, g.gk) || x == P.gx) return false;
  uint8_t t = tileAt(x, g.gk);
  return t != T_SPIKES && t != T_LOOSE && t != T_CHOP;
}
static uint16_t tellMs(const Guard& g) { return (uint16_t)(620 - 45 * g.skill); }
static int16_t thinkMs(const Guard& g) { return (int16_t)(1300 - 100 * g.skill + random(400)); }
static uint8_t blockPct(const Guard& g) { return (uint8_t)(10 + 9 * g.skill); }

static void hitGuard(Guard& g, int8_t from) {
  sound::sfx(FX_HIT);
  if (g.hp <= 1) {
    g.hp = 0;
    g.act = G_DEAD;
    g.t = 0;
    sound::sfx(FX_GUARD_DOWN);
    return;
  }
  g.hp--;
  g.act = G_HURT;
  g.t = 0;
  if (guardCanStand(g, g.gx + from)) g.gx = (uint8_t)(g.gx + from);  // knocked back
}

static void guardsUpdate() {
  for (uint8_t i = 0; i < P.nGuards; i++) {
    Guard& g = P.g[i];
    if (g.act == G_GONE) continue;
    g.t = (uint16_t)(g.t + FRAME_MS);
    if (g.act == G_DEAD) {
      if (g.t >= GUARD_DEAD_MS) g.act = G_GONE;
      continue;
    }
    if (!guardActive(g)) {
      if (g.act != G_IDLE && g.t > 500) g.act = G_IDLE;
      continue;
    }
    int16_t dist = (int16_t)abs(P.gx - g.gx);
    if (dist) g.face = P.gx > g.gx ? 1 : -1;
    switch (g.act) {
      case G_IDLE:
        if (dist > FIGHT_DIST && guardCanStand(g, g.gx + g.face)) {
          g.gx = (uint8_t)(g.gx + g.face);
          g.act = G_STEP;
          g.t = 0;
        } else if (dist < FIGHT_DIST && guardCanStand(g, g.gx - g.face)) {
          g.gx = (uint8_t)(g.gx - g.face);
          g.act = G_STEP;
          g.t = 0;
        } else if (dist <= FIGHT_DIST) {
          g.think = (int16_t)(g.think - FRAME_MS);
          if (g.think <= 0) {
            g.act = G_WINDUP;
            g.t = 0;
          }
        }
        break;
      case G_STEP:
        if (g.t >= GUARD_STEP_MS) g.act = G_IDLE;
        break;
      case G_WINDUP:
        if (g.t >= tellMs(g)) {
          g.act = G_STRIKE;
          g.t = 0;
          if (dist <= FIGHT_DIST) {
            if (P.act == A_PARRY) {
              sound::sfx(FX_CLANG);
              g.act = G_STAGGER;
              g.t = 0;
            } else if (P.act != A_HURT && hurt(1)) {
              P.act = A_HURT;
              P.t = 0;
              int16_t back = (int16_t)(P.gx - P.face);
              if (standOk(back, P.gk)) {
                P.gx = back;
                arrive(HOW_STEP);
              }
            }
          }
        }
        break;
      case G_STRIKE:
        if (g.t >= STRIKE_MS) {
          g.act = G_RECOVER;
          g.t = 0;
        }
        break;
      case G_RECOVER:
        if (g.t >= RECOVER_MS) {
          g.act = G_IDLE;
          g.think = thinkMs(g);
        }
        break;
      case G_PARRY:
        if (g.t >= PARRY_MS) g.act = G_IDLE;
        break;
      case G_HURT:
        if (g.t >= HURT_MS) {
          g.act = G_IDLE;
          g.think = (int16_t)(thinkMs(g) / 2);
        }
        break;
      case G_STAGGER:
        if (g.t >= STAGGER_MS) {
          g.act = G_IDLE;
          g.think = thinkMs(g);
        }
        break;
    }
  }
}

/* ---- the hero's moves ---- */
static void fightInput(int8_t gi) {
  Guard& g = P.g[gi];
  P.face = g.gx > P.gx ? 1 : g.gx < P.gx ? -1 : P.face;
  int16_t dist = (int16_t)abs(g.gx - P.gx);
  bool l = input::pressed(BTN_LEFT), r = input::pressed(BTN_RIGHT);
  if (input::pressed(BTN_A)) {
    P.act = A_STRIKE;
    P.t = 0;
    P.struck = false;
    if ((g.act == G_IDLE || g.act == G_STEP) && (uint8_t)random(100) < blockPct(g)) {
      g.act = G_PARRY;
      g.t = 0;
    }
    return;
  }
  if (input::pressed(BTN_B)) {
    P.act = A_PARRY;
    P.t = 0;
    return;
  }
  if (l != r) {
    int8_t d = r ? 1 : -1;
    if (d == P.face && dist <= FIGHT_DIST) return;  // no closer
    if (standOk(P.gx + d, P.gk)) {
      P.gx += d;
      P.act = A_FSTEP;
      P.t = 0;
      arrive(HOW_STEP);
    }
  }
}
static void idleInput() {
  int8_t gi = fightGuard();
  if (gi >= 0) {
    fightInput(gi);
    return;
  }
  bool bHeld = input::held(BTN_B);
  if (bHeld) {  // careful steps: a press each; facing the other way, a turn
    bool l = input::pressed(BTN_LEFT), r = input::pressed(BTN_RIGHT);
    if (l && r) l = !(r = input::dx() > 0);  // both queued: the one held
    if (l != r) {
      P.bClean = false;
      int8_t d = r ? 1 : -1;
      if (P.face != d) {
        P.face = d;
      } else if (standOk(P.gx + d, P.gk)) {
        P.act = A_STEP;
        P.t = 0;
      }
      return;
    }
  }
  if (input::pressed(BTN_A) && !bHeld) {  // (B + A is the engine's pause, never a jump)
    P.bClean = false;
    startJump(2);
    return;
  }
  if (input::pressed(BTN_UP)) {
    if (tileAt(P.gx, P.gk) == T_EXIT && P.doorOpen && P.doorH == 0) {
      P.act = A_EXIT;
      P.t = 0;
      sound::music(TUNE_DOOR);
      return;
    }
    if (holeAbove(P.gx, P.gk))
      for (int8_t s = 0; s < 2; s++) {
        int8_t side = s ? (int8_t)-P.face : P.face;
        if (standOk(P.gx + side, P.gk - 1)) {
          P.hcol = P.gx;
          P.hL = (int16_t)(P.gk - 1);
          P.hside = side;
          P.act = A_REACH;
          P.t = 0;
          return;
        }
      }
    P.act = A_HOP;
    P.t = 0;
    return;
  }
  if (input::pressed(BTN_DOWN)) {
    for (int8_t s = 0; s < 2; s++) {
      int8_t d = s ? (int8_t)-P.face : P.face;
      if (freeAt(P.gx + d, P.gk) && !floorAt(P.gx + d, P.gk) && freeAt(P.gx + d, P.gk + 1)) {
        P.face = d;
        P.hcol = (int16_t)(P.gx + d);
        P.hL = P.gk;
        P.hside = (int8_t)-d;
        P.act = A_HANGDOWN;
        P.t = 0;
        return;
      }
    }
    return;
  }
  if (!bHeld) {
    int8_t d = input::dx();
    if (d) {
      input::pressed(BTN_LEFT | BTN_RIGHT);  // a run reads the level: its press isn't a step later
      /* The other way: turn first, and run only if it is still held after. Until 2026-11-22 the
         hero ran at once: after climbing through a hole he faces the way he climbed, the hole in
         front, and a newcomer pressing the other way to go on ran straight back down it (found
         playing it on the simulator). A tap now only turns. */
      if (d != P.face) {
        P.face = d;
        P.act = A_TURN;
        P.t = 0;
        return;
      }
      startRun(d);
    }
  }
}

static void heroUpdate() {
  P.t = (uint16_t)(P.t + FRAME_MS);
  if (P.act == A_RUN && input::pressed(BTN_A)) P.jumpBuf = true;
  switch (P.act) {
    case A_IDLE:
      idleInput();
      break;
    case A_RUN:
      if (P.t >= RUN_MS) {
        int8_t d = P.face;
        if (P.jumpBuf && fightGuard() < 0) {
          startJump(4);
        } else if (input::held(d > 0 ? BTN_RIGHT : BTN_LEFT) && !input::held(BTN_B) && fightGuard() < 0) {
          startRun(d);
        } else {
          P.act = A_IDLE;
          P.runMoved = 0;
          P.jumpBuf = false;
        }
      }
      break;
    case A_STEP:
      if (P.t >= STEP_MS) {
        P.act = A_IDLE;
        if (standOk(P.gx + P.face, P.gk)) {
          P.gx += P.face;
          arrive(HOW_STEP);
        }
      }
      break;
    case A_CROUCH:
    case A_AIR:
      if (P.t >= (P.act == A_CROUCH ? CROUCH_MS : AIR_MS)) airStep();
      break;
    case A_LAND:
      if (P.t >= LAND_MS) P.act = A_IDLE;
      break;
    case A_HOP:
      if (P.t >= HOP_MS) P.act = A_IDLE;
      break;
    case A_TURN:
      if (P.t >= TURN_MS) P.act = A_IDLE;
      break;
    case A_REACH:
    case A_HANGDOWN:
      if (P.t >= REACH_MS) {
        startHang(P.hcol, P.hL, P.hside);
        sound::sfx(FX_GRAB);
      }
      break;
    case A_HANG:
      if (!standOk(P.hcol + P.hside, P.hL)) {  // the ledge gave way
        P.gx = P.hcol;
        P.gy = (int16_t)(4 * P.hL + 3);
        startFall();
      } else if (input::pressed(BTN_DOWN)) {
        P.gx = P.hcol;
        P.gy = (int16_t)(4 * P.hL + 3);
        startFall();
      } else if (input::held(BTN_UP) && P.t >= HANG_MIN_MS) {
        P.act = A_CLIMB;
        P.t = 0;
        sound::sfx(FX_CLIMB);
      }
      break;
    case A_CLIMB:
      if (P.t >= CLIMB_MS) {
        P.gx = (int16_t)(P.hcol + P.hside);
        P.gk = P.hL;
        P.gy = (int16_t)(4 * P.gk);
        P.face = P.hside;
        P.act = A_IDLE;
        input::pressed(BTN_UP | BTN_DOWN);
        arrive(HOW_CLIMB);
      }
      break;
    case A_FALL:
      while (P.act == A_FALL && P.t >= FALL_ROW_MS) {
        P.t = (uint16_t)(P.t - FALL_ROW_MS);
        fallRow();
      }
      break;
    case A_FSTEP:
      if (P.t >= FSTEP_MS) P.act = A_IDLE;
      break;
    case A_STRIKE:
      if (!P.struck && P.t >= STRIKE_HIT_MS) {
        P.struck = true;
        int8_t gi = fightGuard();
        if (gi >= 0) {
          Guard& g = P.g[gi];
          int16_t dist = (int16_t)abs(g.gx - P.gx);
          bool ahead = (g.gx - P.gx) * P.face > 0;
          if (ahead && dist <= FIGHT_DIST) {
            if (g.act == G_PARRY) {
              sound::sfx(FX_CLANG);
              g.think = 150;  // a riposte
            } else {
              hitGuard(g, P.face);
            }
          }
        }
      }
      if (P.t >= STRIKE_MS) {
        P.act = A_RECOVER;
        P.t = 0;
        P.n = RECOVER_MS / 10;
      }
      break;
    case A_PARRY:
      if (P.t >= PARRY_MS) {
        P.act = A_RECOVER;
        P.t = 0;
        P.n = PARRY_COOL_MS / 10;
      }
      break;
    case A_RECOVER:
      if (P.t >= P.n * 10) P.act = A_IDLE;
      break;
    case A_HURT:
      if (P.t >= HURT_MS) P.act = A_IDLE;
      break;
  }
}

/* ---- the level's things ---- */
static void thingsUpdate() {
  for (uint8_t i = 0; i < N_LINKS; i++)
    if ((P.opened >> i) & 1 && P.gateH[i] && (P.levelMs % GATE_STEP_MS) < FRAME_MS) P.gateH[i]--;
  if (P.doorOpen && P.doorH && (P.levelMs % DOOR_STEP_MS) < FRAME_MS) P.doorH--;
  for (uint8_t s = 0; s < MAX_SHAKE; s++) {
    Shake& sh = P.shake[s];
    if (sh.idx == 0xFF) continue;
    sh.t = (uint16_t)(sh.t + FRAME_MS);
    if (sh.t < LOOSE_MS) continue;
    uint8_t x = P.looseX[sh.idx], k = P.looseK[sh.idx];
    P.looseFallen |= (uint16_t)(1 << sh.idx);
    sh.idx = 0xFF;
    for (uint8_t d = 0; d < MAX_DEBRIS; d++)
      if (!P.deb[d].on) {
        P.deb[d].on = 1;
        P.deb[d].x = x;
        P.deb[d].y = (int16_t)(4 * k + 3);
        P.deb[d].t = 0;
        break;
      }
    /* whoever stood on it goes down with it (one hanging from it: heroUpdate) */
    if (P.gx == x && P.gk == k && heroOnFloor()) {
      P.gy = (int16_t)(4 * P.gk);
      startFall();
    }
  }
  for (uint8_t d = 0; d < MAX_DEBRIS; d++) {
    Debris& b = P.deb[d];
    if (!b.on) continue;
    b.t = (uint8_t)(b.t + FRAME_MS);
    if (b.t < DEBRIS_ROW_MS) continue;
    b.t = 0;
    b.y++;
    /* the hero's pixels: the column, rows gy..gy+2 when he stands or falls there */
    if (P.act != A_DEAD && P.gx == b.x && b.y >= P.gy && b.y <= P.gy + 2 && P.act != A_HANG && P.act != A_CLIMB) {
      b.on = 0;
      hurt(1);
      continue;
    }
    for (uint8_t i = 0; i < P.nGuards; i++) {
      Guard& g = P.g[i];
      if (g.act < G_DEAD && g.gx == b.x && b.y >= 4 * g.gk && b.y <= 4 * g.gk + 2) {
        b.on = 0;
        hitGuard(g, 0);
      }
    }
    if (!b.on) continue;
    if ((b.y & 3) == 3 && floorAt(b.x, (int16_t)(b.y / 4))) {
      b.on = 0;
      sound::sfx(FX_CRASH);
    } else if (b.y >= 4 * P.K) {
      b.on = 0;
    }
  }
  /* the chopper: standing in its tile as it shuts */
  if (P.act != A_DEAD && heroOnFloor() && tileAt(P.gx, P.gk) == T_CHOP && chopShut(P.gx)) die();
}

/* ---- drawing ---- */
static int16_t viewX, viewY;  // the screen's top left, in tiles and pixel rows (set by draw())

static void drawPose(uint8_t pose, int16_t x, int16_t y0, int8_t face, uint8_t v) {
  uint8_t n = (uint8_t)pgm_read_byte(&POSES[pose][0]);
  for (uint8_t i = 0; i < n; i++) {
    int8_t dx = (int8_t)pgm_read_byte(&POSES[pose][1 + 2 * i]);
    int8_t dy = (int8_t)pgm_read_byte(&POSES[pose][2 + 2 * i]);
    gfx::px((int8_t)(x + face * dx - viewX), (int8_t)(y0 + dy - viewY), v);
  }
}

static void drawRoom() {
  bool near = P.act != A_FALL && P.act != A_HANG;
  for (int16_t gk = (int16_t)(viewY / 4); gk <= (viewY + 11) / 4 && gk < P.K; gk++)  // 3 floors, 4 while sliding
    for (int8_t x = 0; x < 12; x++) {
      int16_t gx = viewX + x;
      uint8_t t = tileAt(gx, gk);
      int8_t y0 = (int8_t)(4 * gk - viewY), fr = (int8_t)(y0 + 3);
      if (t == T_GAP) continue;
      if (t == T_WALL) {
        gfx::vline(x, y0, fr, BR_MID);
        continue;
      }
      uint8_t fl = BR_MID;
      if (isPlate(t)) fl = (P.opened >> (t - T_PLATE)) & 1 ? BR_MID : BR_LOW;
      if (t == T_EXITPLATE) fl = P.doorOpen ? BR_MID : BR_LOW;
      if (t == T_LOOSE) {
        int8_t i = looseIdx(gx, gk);
        bool shaking = false;
        for (uint8_t s = 0; s < MAX_SHAKE; s++) shaking |= P.shake[s].idx == (uint8_t)i;
        if (shaking) fl = (P.animMs / 60) & 1 ? BR_LOW : BR_MID;
        else if (((P.animMs >> 6) + (uint32_t)gx * 7 + (uint32_t)gk * 13) % 64 == 0) fl = BR_LOW;  // a jiggle
      }
      gfx::px(x, fr, fl);
      if (t == T_SPIKES && near && gk == P.gk && abs(gx - P.gx) <= SPIKE_NEAR) gfx::px(x, (int8_t)(y0 + 2), BR_HIGH);
      if (isGate(t))
        for (uint8_t y = 0; y < P.gateH[t - T_GATE]; y++) gfx::px(x, (int8_t)(y0 + y), BR_LOW);
      if (t == T_CHOP) {
        if (chopShut(gx)) gfx::vline(x, y0, (int8_t)(y0 + 2), BR_HIGH);
        else gfx::px(x, y0, BR_LOW);
      }
      if (t == T_EXIT && rawTile(gx - 1, gk) != T_EXIT) {  // the door's left half draws both
        for (uint8_t y = 0; y < P.doorH; y++) {
          gfx::px(x, (int8_t)(y0 + y), BR_LOW);
          gfx::px((int8_t)(x + 1), (int8_t)(y0 + y), BR_LOW);
        }
        gfx::px(x, y0, BR_LOW);
        gfx::px((int8_t)(x + 1), y0, BR_LOW);
      }
      if (t == T_POTION || t == T_BIG) {
        int8_t i = potIdx(gx, gk);
        if (i >= 0 && !((P.potTaken >> i) & 1)) {
          uint8_t v = (P.animMs / 300) & 1 ? BR_LOW : BR_MAX;
          gfx::px(x, (int8_t)(y0 + 2), v);
          if (t == T_BIG) gfx::px(x, (int8_t)(y0 + 1), v);
        }
      }
    }
}

static int16_t heroTop() {
  if (P.act == A_HANG || (P.act == A_CLIMB && P.t < CLIMB1_MS)) return (int16_t)(4 * (P.hL + 1));
  if (P.act == A_FALL) return P.gy;
  return (int16_t)(4 * P.gk);
}

static void drawHero() {
  uint8_t v = BR_MAX;
  bool fight = fightGuard() >= 0;
  switch (P.act) {
    case A_IDLE:
    case A_TURN:
      drawPose(fight ? P_GARDE : P_STAND, P.gx, P.gy, P.face, v);
      break;
    case A_RUN:
      drawPose((P.gx & 1) ? P_STRIDE : P_STAND, P.gx, P.gy, P.face, v);
      break;
    case A_STEP:
      drawPose(P.t < STEP_MS / 2 ? P_STAND : P_STEPF, P.gx, P.gy, P.face, v);
      break;
    case A_CROUCH:
    case A_LAND:
    case A_REACH:
    case A_HANGDOWN:
      drawPose(P_CROUCH, P.gx, P.gy, P.face, v);
      break;
    case A_HOP:
      drawPose(P.t < HOP_MS / 2 ? P_CROUCH : P_STAND, P.gx, P.gy, P.face, v);
      break;
    case A_AIR:
      drawPose(P_LEAP, P.gx, P.gy, P.face, v);
      break;
    case A_HANG:
      drawPose(P_HANG, P.hcol, (int16_t)(4 * (P.hL + 1)), P.hside, v);
      break;
    case A_CLIMB:
      if (P.t < CLIMB1_MS) drawPose(P_CLIMB, P.hcol, (int16_t)(4 * (P.hL + 1)), P.hside, v);
      else drawPose(P_CROUCH, P.hcol + P.hside, (int16_t)(4 * P.hL), P.hside, v);
      break;
    case A_FALL:
      drawPose(P_STAND, P.gx, P.gy, P.face, v);
      break;
    case A_DEAD:
      if ((P.t / 150) & 1) drawPose(P_DEAD, P.gx, (int16_t)(4 * P.gk), P.face, v);
      break;
    case A_EXIT:
      if (P.t < EXIT_MS / 2 || ((P.t / 90) & 1)) drawPose(P_STAND, P.gx, P.gy, P.face, P.t < EXIT_MS / 2 ? BR_MAX : BR_HIGH);
      break;
    case A_FSTEP:
    case A_RECOVER:
      drawPose(P_GARDE, P.gx, P.gy, P.face, v);
      break;
    case A_STRIKE:
      drawPose(P_STRIKE, P.gx, P.gy, P.face, v);
      break;
    case A_PARRY:
      drawPose(P_PARRY, P.gx, P.gy, P.face, v);
      break;
    case A_HURT:
      if ((P.t / 80) & 1) drawPose(P_GARDE, P.gx, P.gy, P.face, v);
      break;
  }
}

static void drawGuards() {
  for (uint8_t i = 0; i < P.nGuards; i++) {
    const Guard& g = P.g[i];
    if (g.act == G_GONE || g.gx / 12 != viewX / 12 || 4 * g.gk + 3 < viewY || 4 * g.gk > viewY + 11) continue;
    int16_t y0 = (int16_t)(4 * g.gk);
    uint8_t pose = P_GARDE;
    switch (g.act) {
      case G_WINDUP: pose = P_WINDUP; break;
      case G_STRIKE: pose = P_STRIKE; break;
      case G_PARRY: pose = P_PARRY; break;
      case G_DEAD:
        if (!((g.t / 150) & 1)) continue;
        pose = P_DEAD;
        break;
      case G_HURT:
      case G_STAGGER:
        if ((g.t / 80) & 1) continue;
        break;
    }
    drawPose(pose, g.gx, y0, g.face, BR_HIGH);
  }
}

static void drawPips(int8_t gi) {
  int8_t row = heroTop() - viewY < 4 ? 11 : 0;  // on the row the hero's head isn't on
  uint8_t gh = gi >= 0 ? P.g[gi].hp : 0;
  for (int8_t x = 0; x < 2 * P.hp && x < 12; x++) gfx::px(x, row, BR_OFF);
  for (int8_t x = (int8_t)(12 - 2 * gh); x < 12; x++) gfx::px(x, row, BR_OFF);
  for (uint8_t i = 0; i < P.hp && i < 6; i++) gfx::px((int8_t)(2 * i), row, BR_LOW);
  for (uint8_t i = 0; i < gh && i < 6; i++) gfx::px((int8_t)(11 - 2 * i), row, BR_LOW);
}

static void draw() {
  gfx::clear();
  int16_t vx = P.act == A_HANG || (P.act == A_CLIMB && P.t < CLIMB1_MS) ? P.hcol : P.gx;
  viewX = (int16_t)(vx / 12 * 12);
  int16_t want = camWant();  // the screen slides a row a frame toward it
  if (P.camY < want) P.camY++;
  else if (P.camY > want) P.camY--;
  viewY = P.camY;
  drawRoom();
  for (uint8_t d = 0; d < MAX_DEBRIS; d++)
    if (P.deb[d].on) gfx::px((int8_t)(P.deb[d].x - viewX), (int8_t)(P.deb[d].y - viewY), BR_MID);
  drawGuards();
  drawHero();
  int8_t gi = fightGuard();
  if (P.act != A_DEAD && (gi >= 0 || P.hpShowMs)) drawPips(gi);
}

static void drawCard() {  // the level's number under a door
  gfx::clear();
  gfx::rect(4, 0, 4, 5, BR_LOW);
  gfx::vline(5, 1, 4, BR_OFF);
  gfx::vline(6, 1, 4, BR_OFF);
  uint8_t n = (uint8_t)(P.level + 1);
  gfx::number(n >= 10 ? 9 : 7, 6, n, BR_MAX);
}

/* ---- the game ---- */
static void store() { engine::storeItem(ITEM_PALACE, &P.S, sizeof(P.S)); }
static void leave() { store(); }

static void newGame() {
  P.S.ver = SAVE_VER;
  P.S.level = 0;
  P.S.maxHp = HP_START;
  P.S.pad = 0;
  P.S.deaths = 0;
  P.S.big = 0;
}
static void startLevel() {
  P.level = P.S.level;
  loadLevel();
  P.mode = M_LEVEL;
  P.cardMs = 0;
  P.hpShowMs = 0;
}

void reset() {
  engine::score = 0;
  engine::onLeave = leave;
  P.animMs = 0;
  P.newMs = 0;
  bool kept = engine::loadItem(ITEM_PALACE, &P.S, sizeof(P.S)) == sizeof(P.S) && P.S.ver == SAVE_VER &&
              P.S.level < N_LEVELS && P.S.maxHp >= HP_START && P.S.maxHp <= HP_MAX;
  if (!kept) newGame();
  startLevel();
  if (kept && (P.S.level || P.S.deaths)) P.mode = M_TITLE;
}

uint8_t frame() {
  P.animMs += FRAME_MS;
  if (P.hpShowMs) P.hpShowMs = (uint16_t)(P.hpShowMs > FRAME_MS ? P.hpShowMs - FRAME_MS : 0);
  /* B by its level (its press belongs to the parry): down from up starts a tap, up again ends it */
  bool bNow = input::held(BTN_B), bUp = P.bWas && !bNow;
  if (bNow && !P.bWas) P.bClean = true;
  P.bWas = bNow;

  if (P.mode == M_TITLE) {  // a game is kept: A or the D-pad carries on, B held starts anew
    gfx::clear();
    gfx::drawIconP(ICON, BR_MAX);
    for (uint8_t i = 0; i <= P.S.level && i < 12; i++) gfx::px((int8_t)i, 11, BR_LOW);
    if (input::held(BTN_B) && !input::held(BTN_A)) {
      P.newMs = (uint16_t)(P.newMs + FRAME_MS);
      gfx::hline(0, (int8_t)(P.newMs * 12 / NEW_HOLD_MS), 11, BR_HIGH);
      if (P.newMs >= NEW_HOLD_MS) {
        newGame();
        store();
        startLevel();
      }
    } else {
      P.newMs = 0;
      if (input::pressed(BTN_A | BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT)) startLevel();
    }
    return GAME_ON;
  }
  if (P.mode == M_LEVEL) {
    P.cardMs = (uint16_t)(P.cardMs + FRAME_MS);
    drawCard();
    if (P.cardMs >= LEVEL_CARD_MS || (P.cardMs > 300 && input::pressed(BTN_ALL))) {
      P.mode = M_PLAY;
      P.hpShowMs = HP_SHOW_MS;
      input::pressed(BTN_ALL);
      P.bClean = false;
    }
    return GAME_ON;
  }

  P.levelMs += FRAME_MS;
  if (bUp && P.bClean && P.act == A_IDLE && fightGuard() < 0) P.hpShowMs = HP_SHOW_MS;
  if (bUp) P.bClean = false;
  heroUpdate();
  if (P.act != A_DEAD && P.act != A_EXIT) {
    guardsUpdate();
    thingsUpdate();
  }
  if (P.act == A_DEAD && P.t >= DEAD_MS) {
    loadLevel();  // from the start, full health
    P.hpShowMs = HP_SHOW_MS;
  }
  if (P.act == A_EXIT && P.t >= EXIT_MS) {
    if (P.level + 1 >= N_LEVELS) {
      int32_t sc = 2000 + 100 * (int32_t)(P.S.maxHp - HP_START) - 20 * (int32_t)P.S.deaths;
      engine::score = (uint16_t)(sc < 100 ? 100 : sc);
      engine::storeItem(ITEM_PALACE, nullptr, 0);  // done: the next game starts anew
      engine::onLeave = nullptr;
      return GAME_WIN;
    }
    P.S.level = (uint8_t)(P.level + 1);
    store();
    startLevel();
    drawCard();
    return GAME_ON;
  }
  /* the chopper's snap, heard in its room */
  uint8_t shut = 0;
  for (int8_t k = 0; k < 3 && !shut; k++)
    for (int8_t x = 0; x < 12; x++) {
      int16_t gx = (int16_t)(P.gx / 12 * 12 + x), gk = (int16_t)(P.gk / 3 * 3 + k);
      if (tileAt(gx, gk) == T_CHOP && chopShut(gx)) {
        shut = 1;
        break;
      }
    }
  if (shut && !P.chopWas && P.act != A_DEAD) sound::sfx(FX_CHOP);
  P.chopWas = shut;
  /* the spikes' click as one springs up (drawRoom shows them up within SPIKE_NEAR tiles on the hero's
     floor, in his room, while he isn't falling or hanging): a tile up now that wasn't last frame */
  uint8_t up = 0;
  const int16_t x0 = (int16_t)(P.gx - SPIKE_NEAR);
  if (P.act != A_FALL && P.act != A_HANG && P.act != A_DEAD)
    for (int8_t d = 0; d <= 2 * SPIKE_NEAR; d++) {
      int16_t gx = (int16_t)(x0 + d);
      if (gx / 12 == P.gx / 12 && tileAt(gx, P.gk) == T_SPIKES) up |= (uint8_t)(1u << d);
    }
  uint8_t had = 0;
  if (P.spikeK == P.gk && P.spikeUp)
    for (int8_t d = 0; d <= 2 * SPIKE_NEAR; d++) {
      int16_t was = (int16_t)(x0 + d - P.spikeX0);
      if (was >= 0 && was <= 2 * SPIKE_NEAR && ((P.spikeUp >> was) & 1)) had |= (uint8_t)(1u << d);
    }
  if (up & ~had) sound::sfx(FX_SPIKES);
  P.spikeX0 = x0;
  P.spikeK = P.gk;
  P.spikeUp = up;
  draw();
  return GAME_ON;
}

/* ---- for the tests ---- */
uint8_t testMode() { return P.mode; }
uint8_t testAct() { return P.act; }
void testHero(int* gx, int* gk, int* face) {
  *gx = P.gx;
  *gk = P.gk;
  *face = P.face;
}
uint8_t testHp() { return P.hp; }
uint8_t testLevel() { return P.level; }
uint16_t testDeaths() { return P.S.deaths; }
bool testFight() { return fightGuard() >= 0; }
bool testGuard(int* act, int* t, int* hp, int* dist) {
  int8_t gi = fightGuard();
  if (gi < 0) return false;
  *act = P.g[gi].act;
  *t = P.g[gi].t;
  *hp = P.g[gi].hp;
  *dist = abs(P.g[gi].gx - P.gx);
  return true;
}
uint16_t testTell() {
  int8_t gi = fightGuard();
  return gi >= 0 ? tellMs(P.g[gi]) : 0;
}
uint16_t testChopPhase(int gx) { return (uint16_t)((P.levelMs + (uint32_t)gx * 137u) % CHOP_CYCLE_MS); }
uint8_t testTile(int gx, int gk) { return tileAt((int16_t)gx, (int16_t)gk); }
int testCamY() { return P.camY; }
int testLevels() { return N_LEVELS; }
#ifdef KC_HOST
const uint8_t* testRoute(int level) { return ROUTES[level]; }
#endif
void testPlace(int gx, int gk, int face) {
  P.gx = (int16_t)gx;
  P.gk = (int16_t)gk;
  P.gy = (int16_t)(4 * gk);
  P.face = face > 0 ? 1 : -1;
  P.act = A_IDLE;
  P.t = 0;
  P.camY = camWant();
}
void testSetHp(uint8_t hp) { P.hp = hp; }
uint8_t testMaxHp() { return P.S.maxHp; }
void testGoLevel(int level) {
  P.S.level = (uint8_t)level;
  startLevel();
}

}  // namespace palace

extern const GameDef GAME_PALACE = {palace::reset, palace::frame,    palace::NAME, palace::LABEL,
                                    palace::ICON,  palace::TUNE_INTRO, nullptr,    palace::TUNE_WIN, 0};
