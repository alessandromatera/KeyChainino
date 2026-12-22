/*
 * LEAP — a side-scrolling platformer in three levels. Run right, jump the
 * pits and spikes, stomp the walkers, bump the bonus stones from below, and
 * touch the flag at the end of each level. Three lives; dying restarts you
 * at the last checkpoint.
 *
 * The level reached is kept (engine::storeMark) as its flag is touched, and
 * the next round opens on the title with a dot a level: A or the D-pad goes
 * on from there (three lives, no points yet), B held 2 s starts again from
 * level 1. Clearing the last level forgets it, and so does clearing the
 * scores.
 *
 * Left/Right: run. The walk is slow; hold a direction for half a second
 * and it becomes a run (it is not a button: B + A is the exit).
 * A: jump; the longer it is held, up to a cap (about 4.4 px), the higher.
 * Let go early and the rise is cut. A press just before landing is
 * remembered for 100 ms, and a jump is still allowed for 80 ms after
 * leaving a ledge.
 * B: throw a spark, only while you carry the power-up (a seed from a
 * bonus stone). The spark bounces along the ground, defeats the first
 * enemy it meets and never travels far; two on screen at most.
 *
 * Levels (BR_*): you BR_MAX (a third pixel above you while powered),
 * ground and walls BR_LOW, bricks BR_MID (they break when you hit them
 * from below while powered), bonus stones BR_BRIGHT (pulsing to BR_MID; used ones turn
 * BR_LOW), coins BR_BRIGHT (twinkling to BR_MID: a spike has the same light), spikes BR_HIGH, moving platforms
 * BR_MID, the checkpoint BR_MID (BR_BRIGHT once reached), the flag BR_MAX.
 * Enemies: all BR_HIGH, what you avoid (GAMES.md), told apart by how they
 * move and blink: walkers (stomp them), hoppers (they jump every so often;
 * stomp them; BR_MID until 2026-11-21, with the bricks and platforms),
 * spiky ones blinking down to BR_LOW (never stomp: dodge them or throw a
 * spark). A side or underneath touch costs the power-up,
 * or a life if you have none; a short blink protects you after it.
 *
 * Score: coin 10, brick 5, stomp 50, spark 50, flag 500, and per level a
 * time bonus of 5 per second left of the level's par.
 *
 * The maps are ASCII, in LV below (12 rows each, row 0 first):
 *   #  ground, wall      B  brick           ?  bonus stone: a coin
 *   !  bonus stone: the power-up seed (a coin if you are powered)
 *   c  coin             ^  spike           k  checkpoint (two cells)
 *   F  the flag's top   f  its pole        S  where you start
 *   w  walker  o  hopper  x  spiky one (each stands on the cell below)
 *   H  a horizontal platform: a run of H is its whole track, it is 3 wide
 *      (run length 7 = it travels 4 cells)
 *   V  a vertical platform: a 3-wide block of V is its whole track
 * Platforms are solid only from above. Anything past a map's width is
 * wall; above row 0 and below row 11 is open (a pit kills).
 */
#include "display.h"
#include "engine.h"
#include "gfx.h"
#include "input.h"
#include "save.h"
#include "sound.h"
#include "sys.h"

/* Leap: a runner over a gap, a coin up in the corner */
static const uint16_t ICON[12] PROGMEM = {
  0x000, 0x000, 0xC00, 0xC00, 0x030, 0x030,
  0x078, 0x048, 0x000, 0xF0F, 0xF0F, 0x000
};

namespace leap {

#define NLV 3
#define LH 12
#define MAXW 184
#define MAXE 18
#define MAXP 6
#define NSPARK 2

/* Physics: 1/256 px, one 20 ms frame. */
#define WALK_V 36        // 7 px/s
#define RUN_V 62         // 12 px/s
#define RUN_AFTER_MS 500
#define ACC_G 6
#define TURN_G 12
#define FRIC_G 5
#define ACC_A 3
#define FRIC_A 1
#define GRAV 7
#define FALL_MAX 200
#define JUMP_V 126       // a full jump rises about 4.4 px
#define CUT_V 50         // letting go early caps the rise speed here
#define COYOTE_MS 80
#define BUF_MS 100
#define BOX_L 32         // the 1 x 2 body: x + 32 .. x + 223, y .. y + 511
#define BOX_R 223
#define BOX_H 512
#define STOMP_HI 150
#define STOMP_LO 100
#define INVUL_FR 75
#define DIE_FR 60
#define CLEAR_FR 90
#define STATUS_FR 70
#define NEW_FR 100       // B held on the title: 2 s
#define SPARK_V 100
#define SPARK_UP 40
#define SPARK_CD 8
#define SPARK_LIFE 110

enum : uint8_t { M_PLAY, M_DYING, M_CLEAR, M_TITLE };
enum : uint8_t { E_NONE, E_WALK, E_HOP, E_SPIKY };

/* ---- the maps ---- */
static const uint8_t LW[NLV] PROGMEM = {150, 165, 180};
static const uint8_t PAR[NLV] PROGMEM = {70, 90, 110};   // seconds, for the time bonus
static const uint8_t PLAT_V[NLV] PROGMEM = {20, 26, 32}; // platform speed, 1/256 px per frame

static const char LV[NLV][LH][MAXW + 1] PROGMEM = {
    {// level 1, 150 columns (ruler: a digit every 10)
     // 0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         
     "......................................................................................................................................................",
     "......................................................................................................................................................",
     "......................................................................................................................................................",
     "................................................................................................................................................F.....",
     "................................................................................................................................................f.....",
     "......................cc..................cc.........ccc...........................................cc...........................................f.....",
     "..............?.B!B..c..c................c..c.....?.c...c..........cc...............cccc..?B!B....c..c...............................?..........f.....",
     "................................ccc................................##......................................................................ccc..f.....",
     "..S.....ccc.....................###..............................####......k..................................##.......ccccc....................f.....",
     "............................w...###..w.................w...w...######......k....o....^^.........w...........w.##..o...............w.....o.......f.....",
     "####################...##################....#####################################################....################HHHHHHH#########################",
     "####################...##################....#####################################################....################.......#########################",
    },
    {// level 2, 165 columns (ruler: a digit every 10)
     // 0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6    
     "....................#############################....................................................................................................................",
     "....................#############################....................................................................................................................",
     "....................#############################....................................................................................................................",
     "....................#############################.............................................................................................................F......",
     "..............................................................................................................................................................f......",
     ".................................................BB?..cc..............................................cccccc..................................................f......",
     "...........?B............?!..cccc....................c..c......cc.................cccc.......?B.........w..o..........?...............................?.......f......",
     "...............................................................##................................VVV#########.................................................f......",
     "..S....ccc.....................................................##...ccccc......k.................VVV#########.............................ccccc...............f......",
     "......................w....o..^^..........x.........w...o......##..............k...^^...x..w.....VVV#########...^^..o...w..............x.............w...o....f......",
     "###################################...#############################HHHHHHH#######################VVV##########################HHHHHHH####HHHHHHH#####################",
     "###################################...#############################.......#######################...##########################.......####.......#####################",
    },
    {// level 3, 180 columns (ruler: a digit every 10)
     // 0         1         2         3         4         5         6         7         8         9         0         1         2         3         4         5         6         7         
     "....................................................................................................................................................................................",
     "....................................................................................................................................................................................",
     "....................................................................................................................................................................................",
     "...............................................................................................................................................................................F....",
     ".....................................?.............................................................................ccc.........cc..............................................f....",
     "..............................................................................ccc................................................w^.o..........................................f....",
     "............................................?!..cccc.........cc.......cc.VVV.......ccccc.......?.!............VVV..###.HHHHHHH#########........?.........................cc....f....",
     ".........................x..........###......................##.......##.VVV..###.............................VVV..###........#########..................................##....f....",
     "..S.....ccc.......ccc...###...ccc...###......................##...##..##.VVV..###.HHHHHHH....k................VVV..###........#########...............ccccc...........##.##....f....",
     "...........w......###...###...###...###.......x..^^.w..o.....##.w.##o.##.VVV..###............k..x..w.^^.......VVV..###........#########...^^..x..o..............w..##.##.##....f....",
     "###############...###...###...###...###...###############################VVV..###........####################.VVV..###........#######################HHHHHHH########################",
     "###############...###...###...###...###...###############################.....###........####################......###........#######################.......########################",
    },
};

/* ---- sound ---- */
static const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(60), GAP(14), NT(G6, 2), NT(D7, 2), NT(B6, 2), NT(G6, 2), NT(A6, 2), NT(E7, 2),
    NT(C7, 1), NT(B6, 1), NT(D7, 3), NT(G7, 5), TUNE_END};
static const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(80), NT(B6, 3), NT(F6, 3), NT(D6, 3), NT(B5, 4), NT(D6, 2), NT(B5, 14), TUNE_END};
static const uint8_t TUNE_WIN[] PROGMEM = {
    TEMPO(70), GAP(10), NT(G6, 2), NT(C7, 2), NT(E7, 2), NT(G7, 4), NT(E7, 2), NT(G7, 2),
    NT(C8, 6), RS(2), NT(A7, 2), NT(C8, 2), NT(E8, 3), NT(D8, 2), NT(E8, 3), NT(G8, 12), TUNE_END};
static const uint8_t TUNE_CLEAR[] PROGMEM = {
    TEMPO(55), GAP(10), NT(D7, 2), NT(FS7, 2), NT(A7, 2), NT(D8, 3), NT(A7, 1), NT(D8, 2),
    NT(E8, 2), NT(FS8, 10), TUNE_END};
static const uint8_t TUNE_POWER[] PROGMEM = {
    TEMPO(40), GAP(6), NT(C7, 1), NT(E7, 1), NT(G7, 1), NT(C8, 1), NT(D7, 1), NT(FS7, 1),
    NT(A7, 1), NT(D8, 1), NT(E7, 1), NT(GS7, 1), NT(B7, 1), NT(E8, 5), TUNE_END};
static const uint8_t TUNE_CHECK[] PROGMEM = {
    TEMPO(50), GAP(8), NT(G7, 2), NT(B7, 2), NT(D8, 6), TUNE_END};

static const Sfx FX_JUMP[] PROGMEM = {{600, 1500, 80, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_LAND[] PROGMEM = {{750, 500, 22, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_COIN[] PROGMEM = {{2800, 2800, 35, SFX_TONE}, {3700, 3700, 90, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_STOMP[] PROGMEM = {{2400, 900, 60, SFX_TONE}, {500, 250, 35, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_BUMP[] PROGMEM = {{380, 260, 45, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_BREAK[] PROGMEM = {{3000, 700, 110, SFX_NOISE}, {900, 300, 60, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_SEED[] PROGMEM = {{1200, 2600, 90, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_SPARK[] PROGMEM = {{3300, 1400, 60, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_ZAP[] PROGMEM = {{2800, 900, 70, SFX_TONE}, {1400, 500, 50, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_HURT[] PROGMEM = {{1900, 350, 160, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_DEATH[] PROGMEM = {{2400, 900, 150, SFX_TONE}, {800, 200, 200, SFX_TONE},
                                       {0, 0, 0, 0}};

/* ---- state ---- */
struct En {
  int32_t x;     // 1/256 px; its cell is (x + 128) >> 8
  int16_t y, vy;
  int8_t dir;    // -1 / +1 (0 = stands still)
  uint8_t type;  // E_*
  uint8_t t;     // a hopper's timer
};
struct Pl {
  int32_t x, y;    // top left, 1/256 px
  int32_t lo, hi;  // the track on its moving axis
  int8_t v;
  uint8_t vert;
};
struct Sp {
  int32_t x;
  int16_t y, vx, vy;
  uint8_t on, t;
};

static void addScore(uint16_t n) {
  uint32_t s = (uint32_t)engine::score + n;
  engine::score = s > 65535 ? 65535 : (uint16_t)s;
}

/* ---- tiles ---- */
/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  uint8_t lv, mode, lives, levelW;
  int32_t px;                 // player's top left, 1/256 px
  int32_t cam;                // the camera's left column
  int32_t py;
  int16_t pvx, pvy;
  int8_t face, onPlat;
  bool grounded, jumpActive, powered;
  uint8_t coyote, jumpBuf, invul, sparkCd, statusT;
  uint8_t camLead;            // frames toward the camera's next lead step
  uint8_t camEdge;            // the rightmost screen column the player may stand on (updateCam)
  uint16_t dieT, clearT, tick, timeLeft;  // clearT: also how long B is held on the title
  uint16_t mod[MAXW];         // bit y of column x: coin taken / brick broken / stone used
  En en[MAXE];
  Pl pl[MAXP];
  Sp sp[NSPARK];
  uint8_t nEn, nPl;
  int16_t startTx, startTy, cpTx, cpTy;
  bool cpOn;
  bool seedOn;
  int16_t seedTx, seedTy;
  uint8_t bumpT, popT;
  int16_t bumpX, bumpY, popX, popY;
  int32_t oldPy;
};
GAME_POOL(Pool);

static inline char rawTile(int x, int y) { return (char)pgm_read_byte(&LV[P.lv][y][x]); }

/* Some 160 calls a frame (the picture, collisions): in RAM (KC_RAM, sys.h), it was a sixth of the chip's
   time in a round from flash. */
static KC_RAM char tileAt(int x, int y) {
  if (x < 0 || x >= P.levelW) return '#';
  if (y < 0 || y >= LH) return '.';
  char c = rawTile(x, y);
  if ((P.mod[x] >> y) & 1) {
    if (c == 'c' || c == 'B') return '.';
    if (c == '?' || c == '!') return 'u';
  }
  switch (c) {
    case 'S': case 'w': case 'o': case 'x': case 'H': case 'V': case 0: return '.';
  }
  return c;
}
static inline bool solidCh(char c) { return c == '#' || c == 'B' || c == '?' || c == '!' || c == 'u'; }
static inline bool solidAt(int x, int y) { return solidCh(tileAt(x, y)); }
static inline void setMod(int x, int y) { P.mod[x] |= (uint16_t)(1u << y); }

/* ---- loading ---- */
static void spawnEnemies() {
  P.nEn = 0;
  for (int x = 0; x < P.levelW; x++) {
    for (int y = 0; y < LH; y++) {
      char c = rawTile(x, y);
      uint8_t ty = c == 'w' ? E_WALK : c == 'o' ? E_HOP : c == 'x' ? E_SPIKY : E_NONE;
      if (ty && P.nEn < MAXE) {
        En& e = P.en[P.nEn++];
        e.x = (int32_t)x << 8;
        e.y = (int16_t)(y << 8);
        e.vy = 0;
        e.dir = -1;
        e.type = ty;
        e.t = (uint8_t)(20 + (x & 15));
      }
    }
  }
}

/* The player stays on screen columns 3 to P.camEdge (5 standing), and going
   right the camera leads: the edge closes in on the player at once, then eases
   on to column 3 (a column every 4 frames), so 8 columns are seen ahead; from
   there the camera moves in the frame the player does and the player stays on
   one column. (4-6 ahead until 2026-11-21; then 6-8, but a run pushed the
   player to column 5 and only 6 showed: a walker came in at the edge 0.4 s
   before it met a runner, about what a person needs to see it and jump: found
   playing it on the simulator, 2026-11-22. That day's first lead stepped the
   camera 4 frames after each of the player's steps: at a run the player went
   3, 4, 3, 4 every 40-60 ms, and two players showed.) */
static void updateCam(bool snap) {
  int32_t pc = (P.px + 128) >> 8;
  if (snap) {
    P.cam = pc - 3;
    P.camEdge = 5;
  }
  if (P.pvx > 0) {
    int32_t col = pc - P.cam;
    if (P.camEdge > col) P.camEdge = (uint8_t)(col < 3 ? 3 : col);
    if (P.camEdge > 3 && ++P.camLead >= 4) {
      P.camLead = 0;
      P.camEdge--;
    }
  } else {
    P.camEdge = 5;
    P.camLead = 0;
  }
  if (pc - P.cam > P.camEdge) P.cam = pc - P.camEdge;
  if (pc - P.cam < 3) P.cam = pc - 3;
  if (P.cam > P.levelW - 12) P.cam = P.levelW - 12;
  if (P.cam < 0) P.cam = 0;
}

static void placePlayer(int tx, int ty) {
  P.px = (int32_t)tx << 8;
  P.py = (int32_t)ty << 8;
  P.pvx = P.pvy = 0;
  P.grounded = true;
  P.jumpActive = false;
  P.onPlat = -1;
  P.coyote = P.jumpBuf = 0;
  P.face = 1;
}

static void loadLevel(uint8_t n) {
  P.lv = n;
  P.levelW = pgm_read_byte(&LW[n]);
  memset(P.mod, 0, sizeof(P.mod));
  P.nPl = 0;
  P.cpTx = -1;
  P.cpTy = 0;
  P.cpOn = false;
  P.seedOn = false;
  P.bumpT = P.popT = 0;
  memset(P.sp, 0, sizeof(P.sp));
  P.startTx = 1;
  P.startTy = 8;
  int8_t spd = (int8_t)pgm_read_byte(&PLAT_V[n]);
  for (int x = 0; x < P.levelW; x++) {
    for (int y = 0; y < LH; y++) {
      char c = rawTile(x, y);
      if (c == 'S') {
        P.startTx = (int16_t)x;
        P.startTy = (int16_t)y;
      } else if (c == 'k' && P.cpTx < 0) {
        P.cpTx = (int16_t)x;
        P.cpTy = (int16_t)y;
      } else if (c == 'H' && (x == 0 || rawTile(x - 1, y) != 'H') && P.nPl < MAXP) {
        int len = 1;
        while (x + len < P.levelW && rawTile(x + len, y) == 'H') len++;
        Pl& p = P.pl[P.nPl++];
        p.x = (int32_t)x << 8;
        p.y = (int32_t)y << 8;
        p.lo = p.x;
        p.hi = (int32_t)(x + len - 3) << 8;
        p.v = spd;
        p.vert = 0;
      } else if (c == 'V' && (x == 0 || rawTile(x - 1, y) != 'V') &&
                 (y == 0 || rawTile(x, y - 1) != 'V') && P.nPl < MAXP) {
        int len = 1;
        while (y + len < LH && rawTile(x, y + len) == 'V') len++;
        Pl& p = P.pl[P.nPl++];
        p.x = (int32_t)x << 8;
        p.y = (int32_t)y << 8;
        p.lo = p.y;
        p.hi = (int32_t)(y + len - 1) << 8;
        p.v = spd;
        p.vert = 1;
      }
    }
  }
  spawnEnemies();
  P.timeLeft = (uint16_t)(pgm_read_byte(&PAR[n]) * 50);
  placePlayer(P.startTx, P.startTy);
  P.invul = 0;
  P.statusT = STATUS_FR;
  P.mode = M_PLAY;
  updateCam(true);
}

/* ---- collision ---- */
static bool bodyHits(int32_t x, int32_t y) {
  int cl = (int)((x + BOX_L) >> 8), cr = (int)((x + BOX_R) >> 8);
  int rt = (int)(y >> 8), rb = (int)((y + BOX_H - 1) >> 8);
  for (int cx = cl; cx <= cr; cx++)
    for (int ry = rt; ry <= rb; ry++)
      if (solidAt(cx, ry)) return true;
  return false;
}

static void moveX(int32_t d) {
  while (d != 0) {
    int32_t s = d > 96 ? 96 : d < -96 ? -96 : d;
    if (bodyHits(P.px + s, P.py)) {
      if (s > 0) {
        int tx = (int)((P.px + s + BOX_R) >> 8);
        P.px = ((int32_t)tx << 8) - BOX_R - 1;
      } else {
        int tx = (int)((P.px + s + BOX_L) >> 8);
        P.px = ((int32_t)(tx + 1) << 8) - BOX_L;
      }
      P.pvx = 0;
      return;
    }
    P.px += s;
    d -= s;
  }
}

static void hitTile(int x, int y) {
  char c = tileAt(x, y);
  if (c == '?' || c == '!') {
    setMod(x, y);
    P.bumpT = 6;
    P.bumpX = (int16_t)x;
    P.bumpY = (int16_t)y;
    if (c == '!' && !P.powered && !P.seedOn && !solidAt(x, y - 1) && y > 0) {
      P.seedOn = true;
      P.seedTx = (int16_t)x;
      P.seedTy = (int16_t)(y - 1);
      sound::sfx(FX_SEED);
    } else {
      addScore(10);
      P.popT = 14;
      P.popX = (int16_t)x;
      P.popY = (int16_t)(y - 1);
      sound::sfx(FX_COIN);
    }
  } else if (c == 'B' && P.powered) {
    setMod(x, y);
    addScore(5);
    sound::sfx(FX_BREAK);
  } else {
    P.bumpT = c == 'B' ? 6 : 0;
    P.bumpX = (int16_t)x;
    P.bumpY = (int16_t)y;
    sound::sfx(FX_BUMP);
  }
}

/* A platform to land on while moving down by s? */
static int platBelow(int32_t x, int32_t y, int32_t s) {
  for (uint8_t i = 0; i < P.nPl; i++) {
    const Pl& p = P.pl[i];
    if (x + BOX_L < p.x + 768 && x + BOX_R >= p.x && y + BOX_H <= p.y + 48 && y + s + BOX_H >= p.y) {
      return i;
    }
  }
  return -1;
}

static void moveY(int32_t d) {
  while (d != 0) {
    int32_t s = d > 96 ? 96 : d < -96 ? -96 : d;
    if (s > 0) {
      int pi = platBelow(P.px, P.py, s);
      if (bodyHits(P.px, P.py + s)) {
        int ty = (int)((P.py + s + BOX_H - 1) >> 8);
        P.py = ((int32_t)ty << 8) - BOX_H;
        P.pvy = 0;
        P.grounded = true;
        P.onPlat = -1;
        return;
      }
      if (pi >= 0) {
        P.py = P.pl[pi].y - BOX_H;
        P.pvy = 0;
        P.grounded = true;
        P.onPlat = (int8_t)pi;
        return;
      }
    } else if (bodyHits(P.px, P.py + s)) {
      /* Rising into a ceiling with the column you are drawn in open above: slip into line with it (half a
         pixel at most, never seen) and go on up. The body is 0.75 px wide, so off its column's middle it
         overlaps the next one, and a one-pixel hole let you through only from the middle 1/4 px of the
         column: the hole between the bonus stone and the brick at level 1's start, which
         couldn't be jumped through). */
      int32_t lined = (int32_t)((P.px + 128) >> 8) << 8;
      if (lined != P.px && !bodyHits(lined, P.py) && !bodyHits(lined, P.py + s)) {
        P.px = lined;
        continue;
      }
      int ty = (int)((P.py + s) >> 8);
      P.py = (int32_t)(ty + 1) << 8;
      bool fast = P.pvy < -40;
      P.pvy = 0;
      int cl = (int)((P.px + BOX_L) >> 8), cr = (int)((P.px + BOX_R) >> 8), cc = (int)((P.px + 128) >> 8);
      int col = solidAt(cc, ty) ? cc : solidAt(cl, ty) ? cl : cr;
      if (solidAt(col, ty) && (fast || tileAt(col, ty) != '#')) hitTile(col, ty);
      return;
    }
    P.py += s;
    d -= s;
  }
}

/* ---- the player ---- */
static void startDying(bool hop) {
  if (P.mode != M_PLAY) return;
  P.mode = M_DYING;
  P.dieT = 0;
  if (P.lives) P.lives--;
  P.powered = false;
  P.pvx = 0;
  P.pvy = hop ? -110 : 0;
  sound::sfx(FX_DEATH);
}

static void respawn() {
  if (P.cpOn) placePlayer(P.cpTx, P.cpTy);
  else placePlayer(P.startTx, P.startTy);
  spawnEnemies();
  memset(P.sp, 0, sizeof(P.sp));
  P.invul = 50;
  P.statusT = STATUS_FR;
  P.mode = M_PLAY;
  updateCam(true);
}

static void hurt() {
  if (P.powered) {
    P.powered = false;
    P.invul = INVUL_FR;
    sound::sfx(FX_HURT);
  } else {
    startDying(true);
  }
}

static int16_t approach(int16_t v, int16_t target, int16_t step) {
  if (v < target) return (int16_t)(v + step > target ? target : v + step);
  if (v > target) return (int16_t)(v - step < target ? target : v - step);
  return v;
}

static void movePlatforms() {
  for (uint8_t i = 0; i < P.nPl; i++) {
    Pl& p = P.pl[i];
    int32_t* a = p.vert ? &p.y : &p.x;
    int32_t before = *a;
    *a += p.v;
    if (*a >= p.hi) {
      *a = p.hi;
      p.v = (int8_t)-abs(p.v);
    } else if (*a <= p.lo) {
      *a = p.lo;
      p.v = (int8_t)abs(p.v);
    }
    if (P.onPlat == (int8_t)i) {
      if (!p.vert) moveX(*a - before);
      P.py = p.y - BOX_H;
    }
  }
}

static bool touchesTile(char want, bool narrow) {
  int cl = (int)((P.px + (narrow ? 80 : BOX_L)) >> 8), cr = (int)((P.px + (narrow ? 176 : BOX_R)) >> 8);
  int rt = (int)((P.py + (narrow ? 128 : 0)) >> 8), rb = (int)((P.py + BOX_H - 1) >> 8);
  for (int cx = cl; cx <= cr; cx++)
    for (int ry = rt; ry <= rb; ry++)
      if (tileAt(cx, ry) == want) return true;
  return false;
}

static void collect() {
  int cl = (int)((P.px + BOX_L) >> 8), cr = (int)((P.px + BOX_R) >> 8);
  int rt = (int)(P.py >> 8), rb = (int)((P.py + BOX_H - 1) >> 8);
  bool got = false;
  for (int cx = cl; cx <= cr; cx++)
    for (int ry = rt; ry <= rb; ry++)
      if (tileAt(cx, ry) == 'c') {
        setMod(cx, ry);
        addScore(10);
        got = true;
      }
  if (got) sound::sfx(FX_COIN);
  if (P.seedOn) {
    int sx = P.seedTx, sy = P.seedTy;
    if (sx >= cl && sx <= cr && sy >= rt && sy <= rb) {
      P.seedOn = false;
      P.powered = true;
      addScore(20);
      sound::music(TUNE_POWER);
    }
  }
  if (!P.cpOn && P.cpTx >= 0 && ((P.px + 128) >> 8) >= P.cpTx) {
    P.cpOn = true;
    sound::music(TUNE_CHECK);
  }
}

static void throwSpark() {
  for (uint8_t i = 0; i < NSPARK; i++) {
    if (!P.sp[i].on) {
      P.sp[i].on = 1;
      P.sp[i].t = 0;
      P.sp[i].x = P.px + 128 + P.face * 256;
      P.sp[i].y = (int16_t)(P.py + 256 + 96);
      P.sp[i].vx = (int16_t)(P.face * SPARK_V);
      P.sp[i].vy = 0;
      P.sparkCd = SPARK_CD;
      sound::sfx(FX_SPARK);
      return;
    }
  }
}

static bool nearView(int32_t x) {
  int cx = (int)((x + 128) >> 8) - (int)P.cam;
  return cx >= -2 && cx <= 14;
}

static void enemyStep(En& e) {
  int ex = (int)((e.x + 128) >> 8), ey = (int)(e.y >> 8);
  bool ground = (e.y & 255) == 0 && e.vy == 0 && solidAt(ex, ey + 1);
  if (!ground) {
    e.vy = (int16_t)(e.vy + GRAV > FALL_MAX ? FALL_MAX : e.vy + GRAV);
    int32_t ny = e.y + e.vy;
    if (e.vy > 0 && solidAt(ex, (int)((ny + 255) >> 8))) {
      e.y = (int16_t)((((ny + 255) >> 8) - 1) << 8);
      e.vy = 0;
      if (e.type == E_HOP) e.t = 40;
    } else if (e.vy < 0 && solidAt(ex, (int)(ny >> 8))) {
      e.vy = 0;
    } else {
      e.y = (int16_t)ny;
    }
    if (e.y > 13 * 256) e.type = E_NONE;
    if (e.type == E_HOP && e.dir) {
      int32_t nx = e.x + e.dir * 18;
      int lead = (int)((e.dir > 0 ? nx + 239 : nx + 16) >> 8);
      if (solidAt(lead, ey)) e.dir = (int8_t)-e.dir;
      else e.x = nx;
    }
    return;
  }
  if (e.type == E_HOP) {
    if (e.t) {
      e.t--;
      return;
    }
    if (e.dir && (!solidAt(ex + 2 * e.dir, ey + 1) || solidAt(ex + e.dir, ey))) e.dir = (int8_t)-e.dir;
    e.vy = -92;
    e.t = 40;
    return;
  }
  int32_t nx = e.x + e.dir * (e.type == E_SPIKY ? 9 : 14);
  if (!e.dir) return;
  int lead = (int)((e.dir > 0 ? nx + 239 : nx + 16) >> 8);
  if (solidAt(lead, ey) || !solidAt(lead, ey + 1)) e.dir = (int8_t)-e.dir;
  else e.x = nx;
}

static bool touchesPlayer(const En& e) {
  return P.px + BOX_L < e.x + 240 && P.px + BOX_R >= e.x + 16 && P.py < e.y + 256 && P.py + BOX_H > e.y;
}

static void enemies() {
  for (uint8_t i = 0; i < P.nEn; i++) {
    En& e = P.en[i];
    if (!e.type || !nearView(e.x)) continue;
    enemyStep(e);
    if (!e.type || P.mode != M_PLAY) continue;
    if (!touchesPlayer(e)) continue;
    if (e.type != E_SPIKY && P.pvy > 0 && P.oldPy + BOX_H <= e.y + 128) {
      e.type = E_NONE;
      addScore(50);
      P.pvy = (int16_t)(input::held(BTN_A) ? -STOMP_HI : -STOMP_LO);
      P.jumpActive = false;
      P.grounded = false;
      sound::sfx(FX_STOMP);
    } else if (!P.invul) {
      hurt();
    }
  }
}

static void sparks() {
  for (uint8_t i = 0; i < NSPARK; i++) {
    Sp& s = P.sp[i];
    if (!s.on) continue;
    s.t++;
    int32_t nx = s.x + s.vx;
    if (s.t > SPARK_LIFE || solidAt((int)(nx >> 8), s.y >> 8)) {
      s.on = 0;
      continue;
    }
    s.x = nx;
    s.vy = (int16_t)(s.vy + 6);
    int32_t ny = s.y + s.vy;
    int col = (int)(s.x >> 8), row = (int)(ny >> 8);
    if (s.vy > 0 && solidAt(col, row)) {
      s.y = (int16_t)((row << 8) - 1);
      s.vy = -SPARK_UP;
    } else if (s.vy < 0 && solidAt(col, row)) {
      s.vy = 0;
    } else {
      s.y = (int16_t)ny;
    }
    if (row >= LH || col < (int)P.cam - 1 || col > (int)P.cam + 12) {
      s.on = 0;
      continue;
    }
    for (uint8_t k = 0; k < P.nEn; k++) {
      En& e = P.en[k];
      if (e.type && s.x >= e.x + 16 && s.x < e.x + 240 && s.y >= e.y && s.y < e.y + 256) {
        e.type = E_NONE;
        s.on = 0;
        addScore(50);
        sound::sfx(FX_ZAP);
        break;
      }
    }
  }
}

static void levelClear() {
  addScore(500);
  addScore((uint16_t)((P.timeLeft / 50) * 5));
  P.clearT = 0;
  P.mode = M_CLEAR;
  engine::storeMark(MARK_LEAP, P.lv + 1 < NLV ? P.lv + 1 : 0);
  P.pvx = 0;
}

static void playStep(bool aP, bool bP) {
  if (P.timeLeft) P.timeLeft--;
  if (P.statusT) P.statusT--;
  if (P.invul) P.invul--;
  if (P.sparkCd) P.sparkCd--;
  if (P.bumpT) P.bumpT--;
  if (P.popT) P.popT--;
  movePlatforms();

  int8_t d = input::dx();
  int16_t tgt = 0;
  if (d) {
    P.face = d;
    uint16_t h = input::heldMs(d > 0 ? BTN_RIGHT : BTN_LEFT);
    tgt = (int16_t)(d * (h >= RUN_AFTER_MS ? RUN_V : WALK_V));
  }
  int16_t step;
  if (P.grounded) step = !d ? FRIC_G : ((P.pvx == 0 || (P.pvx > 0) == (d > 0)) ? ACC_G : TURN_G);
  else step = d ? ACC_A : FRIC_A;
  P.pvx = approach(P.pvx, tgt, step);

  if (aP) P.jumpBuf = BUF_MS;
  bool jumped = false;
  if (P.jumpBuf && (P.grounded || P.coyote)) {
    P.pvy = -JUMP_V;
    P.grounded = false;
    P.onPlat = -1;
    P.coyote = 0;
    P.jumpBuf = 0;
    P.jumpActive = true;
    jumped = true;
    sound::sfx(FX_JUMP);
  }
  if (P.jumpBuf) P.jumpBuf = (uint8_t)(P.jumpBuf > FRAME_MS ? P.jumpBuf - FRAME_MS : 0);
  if (P.coyote) P.coyote = (uint8_t)(P.coyote > FRAME_MS ? P.coyote - FRAME_MS : 0);
  if (P.jumpActive && P.pvy < -CUT_V && !input::held(BTN_A)) P.pvy = -CUT_V;
  if (P.jumpActive && P.pvy >= 0) P.jumpActive = false;
  P.pvy = (int16_t)(P.pvy + GRAV > FALL_MAX ? FALL_MAX : P.pvy + GRAV);

  bool was = P.grounded;
  int16_t vyBefore = P.pvy;
  P.oldPy = P.py;
  moveX(P.pvx);
  P.grounded = false;
  P.onPlat = (int8_t)(was ? P.onPlat : -1);
  moveY(P.pvy);
  if (P.grounded) {
    P.jumpActive = false;
    if (!was && vyBefore >= 90) sound::sfx(FX_LAND);
  } else {
    P.onPlat = -1;
    if (was && !jumped) P.coyote = COYOTE_MS;
  }

  if ((P.py >> 8) >= LH) {
    startDying(false);
    return;
  }
  if (touchesTile('^', true)) {
    startDying(true);
    return;
  }
  collect();
  if (bP && P.powered && !P.sparkCd) throwSpark();
  enemies();
  sparks();
  if (P.mode == M_PLAY && (touchesTile('f', false) || touchesTile('F', false))) levelClear();
  updateCam(false);
}

/* ---- drawing ---- */
static void drawWorld() {
  int c0 = (int)P.cam;
  for (int sx = 0; sx < 12; sx++) {
    int wx = c0 + sx;
    for (int y = 0; y < LH; y++) {
      char c = tileAt(wx, y);
      uint8_t v = 0;
      switch (c) {
        case '#': case 'u': v = BR_LOW; break;
        case 'B': v = BR_MID; break;
        case '?': case '!': v = ((P.tick >> 4) & 3) == 0 ? BR_MID : BR_BRIGHT; break;
        case 'c': v = ((P.tick + wx * 11) & 31) < 3 ? BR_MID : BR_BRIGHT; break;  // the twinkle tells it from a spike
        case '^': v = BR_HIGH; break;
        case 'k': v = P.cpOn ? BR_BRIGHT : BR_MID; break;
        case 'f': v = BR_MID; break;
        case 'F': v = BR_MAX; break;
      }
      if (v) gfx::px((int8_t)sx, (int8_t)y, v);
      if (c == 'F') {  // the cloth waves
        gfx::px((int8_t)(sx + 1), (int8_t)y, BR_MAX);
        gfx::px((int8_t)(sx + 2), (int8_t)(y + ((P.tick >> 3) & 1)), BR_MAX);
      }
    }
  }
  if (P.bumpT) gfx::px((int8_t)(P.bumpX - c0), (int8_t)P.bumpY, BR_BRIGHT);
  for (uint8_t i = 0; i < P.nPl; i++) {
    int cx = (int)((P.pl[i].x + 128) >> 8) - c0, ry = (int)((P.pl[i].y + 128) >> 8);
    for (int k = 0; k < 3; k++) gfx::px((int8_t)(cx + k), (int8_t)ry, BR_MID);
  }
  if (P.popT) gfx::px((int8_t)(P.popX - c0), (int8_t)(P.popY - (P.popT < 8 ? 0 : 1)), (P.tick & 2) ? BR_MAX : BR_BRIGHT);
  if (P.seedOn) gfx::px((int8_t)(P.seedTx - c0), (int8_t)P.seedTy, (P.tick & 4) ? BR_MAX : BR_BRIGHT);
  for (uint8_t i = 0; i < P.nEn; i++) {
    const En& e = P.en[i];
    if (!e.type) continue;
    uint8_t v = e.type == E_SPIKY && ((P.tick >> 3) & 1) ? BR_LOW : BR_HIGH;
    gfx::px((int8_t)(((e.x + 128) >> 8) - c0), (int8_t)((e.y + 128) >> 8), v);
  }
  for (uint8_t i = 0; i < NSPARK; i++) {
    if (P.sp[i].on) gfx::px((int8_t)((P.sp[i].x >> 8) - c0), (int8_t)(P.sp[i].y >> 8), BR_BRIGHT);
  }
}

static void drawPlayer() {
  int c0 = (int)P.cam;
  int col = (int)((P.px + 128) >> 8) - c0, row = (int)((P.py + 128) >> 8);
  if (P.invul && ((P.invul >> 2) & 1) && P.mode == M_PLAY) return;
  if (P.mode == M_DYING && ((P.dieT >> 2) & 1)) return;
  gfx::px((int8_t)col, (int8_t)row, BR_MAX);
  gfx::px((int8_t)col, (int8_t)(row + 1), BR_MAX);
  if (P.powered) gfx::px((int8_t)col, (int8_t)(row - 1), (P.tick & 4) ? BR_HIGH : BR_MID);
}

static void draw() {
  gfx::clear();
  drawWorld();
  drawPlayer();
  if (P.statusT) {  // lives along the top, the level below: BR_LOW pips on a dark patch (the ground is BR_LOW too)
    uint8_t n = P.lives > P.lv + 1 ? P.lives : (uint8_t)(P.lv + 1);
    gfx::fillRect(0, 0, (int8_t)(2 * n + 1), 4, BR_OFF);
    for (uint8_t i = 0; i < P.lives; i++) gfx::px((int8_t)(1 + 2 * i), 0, BR_LOW);
    for (uint8_t i = 0; i <= P.lv; i++) gfx::px((int8_t)(1 + 2 * i), 2, BR_LOW);
  }
}

/* ---- the game ---- */
void reset() {
  engine::score = 0;
  P.lives = 3;
  P.tick = 0;
  P.powered = false;
  uint16_t kept = engine::loadMark(MARK_LEAP);
  loadLevel(kept < NLV ? (uint8_t)kept : 0);
  if (P.lv) {
    P.mode = M_TITLE;
    P.clearT = 0;
  }
  input::pressed(BTN_ALL);
}

/* A level is kept: A or the D-pad goes on from it, B held starts again. */
static void title() {
  gfx::clear();
  gfx::drawIconP(ICON, BR_MAX);
  for (uint8_t i = 0; i <= P.lv; i++) gfx::px((int8_t)(2 * i), 11, BR_LOW);
  if (input::held(BTN_B) && !input::held(BTN_A)) {
    P.clearT++;
    gfx::hline(0, (int8_t)(P.clearT * 11 / NEW_FR), 11, BR_HIGH);
    if (P.clearT >= NEW_FR) {
      engine::storeMark(MARK_LEAP, 0);
      loadLevel(0);
    }
    return;
  }
  P.clearT = 0;
  if (input::pressed(BTN_A | BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT)) P.mode = M_PLAY;
}

uint8_t frame() {
  if (P.mode == M_TITLE) {
    title();
    return GAME_ON;
  }
  P.tick++;
  bool aP = input::pressed(BTN_A), bP = input::pressed(BTN_B);
  uint8_t res = GAME_ON;
  if (P.mode == M_PLAY) {
    playStep(aP, bP);
  } else if (P.mode == M_DYING) {
    P.dieT++;
    P.pvy = (int16_t)(P.pvy + GRAV > FALL_MAX ? FALL_MAX : P.pvy + GRAV);
    P.py += P.pvy;
    if (P.dieT >= DIE_FR) {
      if (!P.lives) res = GAME_LOSE;
      else respawn();
    }
  } else {
    P.clearT++;
    if (P.lv == NLV - 1) {
      res = GAME_WIN;
    } else if (P.clearT == 1) {
      sound::music(TUNE_CLEAR);
    } else if (P.clearT >= CLEAR_FR) {
      loadLevel((uint8_t)(P.lv + 1));
    }
  }
  draw();
  return res;
}

/* ---- test accessors ---- */
int testLevel() { return P.lv; }
int testWidth(int l) { return pgm_read_byte(&LW[l]); }
int testMode() { return P.mode; }
int testLives() { return P.lives; }
int32_t testX() { return P.px; }
int32_t testY() { return P.py; }
int testVx() { return P.pvx; }
int testVy() { return P.pvy; }
bool testGrounded() { return P.grounded; }
bool testPowered() { return P.powered; }
bool testSeed() { return P.seedOn; }
bool testCheckpoint() { return P.cpOn; }
int testSparks() {
  int n = 0;
  for (uint8_t i = 0; i < NSPARK; i++) n += P.sp[i].on;
  return n;
}
int testTimeLeft() { return P.timeLeft; }
int testEnemies() {
  int n = 0;
  for (uint8_t i = 0; i < P.nEn; i++) n += P.en[i].type != E_NONE;
  return n;
}
int testEnemyCount(int l) {  // enemies drawn on map l
  int n = 0;
  for (int x = 0; x < pgm_read_byte(&LW[l]); x++)
    for (int y = 0; y < LH; y++) {
      char c = (char)pgm_read_byte(&LV[l][y][x]);
      n += c == 'w' || c == 'o' || c == 'x';
    }
  return n;
}
int testEnemyType(int i) { return P.en[i].type; }
int testEnemyX(int i) { return (int)((P.en[i].x + 128) >> 8); }
int testEnemyY(int i) { return (int)(P.en[i].y >> 8); }
char testRaw(int l, int x, int y) {
  if (x < 0 || x >= pgm_read_byte(&LW[l]) || y < 0 || y >= LH) return '#';
  return (char)pgm_read_byte(&LV[l][y][x]);
}
bool testRowsFit(int l) {  // each row is exactly the map's width, then nothing
  int w = pgm_read_byte(&LW[l]);
  for (int y = 0; y < LH; y++) {
    if (pgm_read_byte(&LV[l][y][w - 1]) == 0 || pgm_read_byte(&LV[l][y][w]) != 0) return false;
  }
  return true;
}
char testTile(int x, int y) { return tileAt(x, y); }
void testLoad(int l) {
  loadLevel((uint8_t)l);
  P.lives = 3;
  P.tick = 0;
  input::pressed(BTN_A | BTN_B);
}
void testSetX(int32_t px) { P.px = px; }
void testSetCam(int c) { P.cam = c; }
void testTeleport(int tx, int ty) {  // body's top left cell
  bool pw = P.powered;
  placePlayer(tx, ty);
  P.powered = pw;
  P.grounded = false;
  P.invul = 0;
  P.statusT = 0;
  memset(P.sp, 0, sizeof(P.sp));
  updateCam(true);
}
void testSetPowered(bool p) { P.powered = p; }
void testSetLives(int n) { P.lives = (uint8_t)n; }
void testSetInvul(int n) { P.invul = (uint8_t)n; }
void testClearEnemies() {
  for (uint8_t i = 0; i < MAXE; i++) P.en[i].type = E_NONE;
  P.nEn = MAXE;
}
void testPlaceEnemy(int type, int tx, int ty, int dir) {
  for (uint8_t i = 0; i < MAXE; i++) {
    if (P.en[i].type == E_NONE) {
      P.en[i].x = (int32_t)tx << 8;
      P.en[i].y = (int16_t)(ty << 8);
      P.en[i].vy = 0;
      P.en[i].dir = (int8_t)dir;
      P.en[i].type = (uint8_t)type;
      P.en[i].t = 30;
      return;
    }
  }
}
void testSparkPos(int i, int32_t* x, int32_t* y) {
  *x = P.sp[i].x;
  *y = P.sp[i].y;
}
int testPlatCount() { return P.nPl; }
int testPlatKind(int i) { return P.pl[i].vert; }
int testPlatX(int i) { return (int)(P.pl[i].x >> 8); }
int testPlatY(int i) { return (int)(P.pl[i].y >> 8); }
int testPlatRange(int i) { return (int)((P.pl[i].hi - P.pl[i].lo) >> 8); }
int32_t testPlatPos(int i) { return P.pl[i].vert ? P.pl[i].y : P.pl[i].x; }
void testGiveCheckpoint() { P.cpOn = true; }
int testCpX() { return P.cpTx; }
int testCpY() { return P.cpTy; }
int testStartX() { return P.startTx; }
int testStartY() { return P.startTy; }

}  // namespace leap

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "LEAP";
static const char LABEL[] PROGMEM = "SCORE ";
extern const GameDef GAME_LEAP = {leap::reset, leap::frame, NAME, LABEL, ICON,
                                  leap::TUNE_INTRO, leap::TUNE_LOSE, leap::TUNE_WIN, 0};
