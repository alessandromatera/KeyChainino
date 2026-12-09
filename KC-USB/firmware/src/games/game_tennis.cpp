/*
 * TENNIS — you are the bright paddle at the bottom, the CPU the mid one at
 * the top. Left/Right move the paddle. The ball is returned when it meets
 * the paddle (the edge pixels send it that way, the middle straight on);
 * time a press for more: A just as it reaches you is a smash (that return
 * is fast), B is a slice (the ball curves on its way, and the CPU reads
 * the curve late). A swing takes a breath to recover from, so don't spam.
 * First to 5 points wins the set. The CPU gets quicker, surer and starts
 * smashing and slicing as the points go by.
 *
 * Levels: you and the ball are bright, the CPU paddle BR_MID (BR_HIGH would
 * be the ball's light), the net a dotted line at BR_LOW.
 */
#include "display.h"
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace tennis {

#define PLAYER_Y (MATRIX_H - 1)
#define PW 3  // paddle width, both sides
#define NET_Y 5
#define SET_POINTS 5
#define PAD_MS 50        // held, the paddle runs a pixel this often...
#define PAD_FIRST_MS 120 // ...after the press's own pixel and this long (engine::slide)
#define RALLY_MIN_MS 90
#define SWING_MS 220  // a press this close before contact counts
#define COOL_MS 480   // before the next swing
#define SERVE_MS 700
#define POINT_MS 1100

enum : uint8_t { P_SERVE, P_RALLY, P_POINT };
enum : uint8_t { SW_NONE, SW_SMASH, SW_SLICE };

/* ---- sound ---- */
static const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(60), NT(G6, 2), NT(G6, 2), NT(C7, 3), RS(1), NT(E7, 2), NT(D7, 2), NT(C7, 2),
    NT(G6, 6), TUNE_END};
static const uint8_t TUNE_WIN[] PROGMEM = {
    TEMPO(60), NT(C6, 2), NT(G6, 2), NT(C7, 2), NT(E7, 3), NT(C7, 1), NT(E7, 2), NT(G7, 6),
    RS(1), NT(E7, 2), NT(G7, 2), NT(C8, 10), TUNE_END};
static const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(95), NT(E6, 2), NT(DS6, 2), NT(D6, 2), NT(CS6, 2), NT(C6, 8), TUNE_END};
static const uint8_t TUNE_POINT_WIN[] PROGMEM = {
    TEMPO(55), NT(C7, 2), NT(E7, 2), NT(G7, 5), TUNE_END};
static const uint8_t TUNE_POINT_LOSE[] PROGMEM = {
    TEMPO(70), NT(G6, 2), NT(E6, 2), NT(C6, 5), TUNE_END};

static const Sfx FX_POCK_ME[] PROGMEM = {{2800, 1900, 40, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_POCK_CPU[] PROGMEM = {{1700, 1100, 40, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_SMASH[] PROGMEM = {{3600, 1500, 70, SFX_TONE}, {1800, 900, 50, SFX_NOISE},
                                       {0, 0, 0, 0}};
static const Sfx FX_SLICE[] PROGMEM = {{2200, 3200, 35, SFX_TONE}, {3200, 2000, 45, SFX_TONE},
                                       {0, 0, 0, 0}};
static const Sfx FX_SWING_A[] PROGMEM = {{1200, 2400, 30, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_SWING_B[] PROGMEM = {{2400, 1500, 30, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_WALL[] PROGMEM = {{3300, 3300, 10, SFX_TONE}, {0, 0, 0, 0}};

/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  int8_t ballX, ballY, dirX, dirY;
  uint8_t playerX, aiX;  // left pixel
  uint8_t myPts, cpuPts, played, phase, swing, rallyHits;
  bool curve, aiSeesCurve, toPlayer;
  int8_t aiErr;
  uint16_t rallyMs, shotMs, ballAcc, aiAcc, swingMs, coolMs, phaseMs;
  engine::Slide pad;
};
GAME_POOL(Pool);

static uint8_t skill() { return P.played < 8 ? P.played : 8; }
static uint16_t aiPeriod() { return 210 - 15 * skill(); }

static void serve(bool towardPlayer) {
  P.toPlayer = towardPlayer;
  P.ballX = random(3, 9);
  P.ballY = NET_Y;
  P.dirX = (int8_t)random(-1, 2);
  P.dirY = P.toPlayer ? 1 : -1;
  P.rallyMs = 175 - 5 * skill();
  P.shotMs = P.rallyMs;
  P.rallyHits = 0;
  P.curve = false;
  P.ballAcc = 0;
  P.phase = P_SERVE;
  P.phaseMs = 0;
}

/* Where the ball crosses the CPU's row. The CPU knows about a slice's
   curve only from skill 4 on; before that it reads the ball as straight
   and corrects late. */
static int8_t predictX() {
  int8_t x = P.ballX, dx = P.dirX, y = P.ballY;
  bool c = P.curve && P.aiSeesCurve;
  while (y > 0) {
    x += dx;
    if (x < 0) { x = 0; dx = 1; }
    else if (x >= MATRIX_W) { x = MATRIX_W - 1; dx = -1; }
    y--;
    if (c && y == NET_Y) { dx = -dx; c = false; }
  }
  return x;
}

static void endPoint(bool iWon) {
  if (iWon) {
    P.myPts++;
    engine::score += 10 + P.rallyHits / 2;
  } else {
    P.cpuPts++;
  }
  P.played++;
  P.phase = P_POINT;
  P.phaseMs = 0;
  if (P.myPts < SET_POINTS && P.cpuPts < SET_POINTS) {
    sound::music(iWon ? TUNE_POINT_WIN : TUNE_POINT_LOSE);
  }
}

/* A return off a paddle: which pixel it met picks the way it goes. */
static void returnBall(uint8_t pix, bool fromMe, uint8_t kind) {
  P.dirY = fromMe ? -1 : 1;
  if (pix == 0) P.dirX = -1;
  else if (pix == PW - 1) P.dirX = 1;
  else P.dirX = (kind == SW_SLICE) ? (random(2) ? 1 : -1) : 0;
  if (kind == SW_SLICE && P.dirX == 0) P.dirX = random(2) ? 1 : -1;
  P.rallyHits++;
  if (P.rallyMs > RALLY_MIN_MS) P.rallyMs -= 4;
  P.shotMs = P.rallyMs;
  P.curve = false;
  if (kind == SW_SMASH) {
    P.shotMs = P.rallyMs * 2 / 3;
    sound::sfx(FX_SMASH);
  } else if (kind == SW_SLICE) {
    P.curve = true;
    sound::sfx(FX_SLICE);
  } else {
    sound::sfx(fromMe ? FX_POCK_ME : FX_POCK_CPU);
  }
  if (!fromMe) {  // the CPU is about to read the player's return
    P.aiErr = (random(100) < 40 - 5 * (int8_t)skill()) ? (random(2) ? 1 : -1) : 0;
  }
}

static void moveBall() {
  int8_t nx = P.ballX + P.dirX;
  bool tick = false;
  if (nx < 0) { nx = 0; P.dirX = 1; tick = true; }
  else if (nx >= MATRIX_W) { nx = MATRIX_W - 1; P.dirX = -1; tick = true; }
  int8_t ny = P.ballY + P.dirY;
  if (tick && !sound::busy()) sound::sfx(FX_WALL);

  if (P.dirY > 0 && ny >= PLAYER_Y) {
    int8_t pix = nx - (int8_t)P.playerX;
    if (pix >= 0 && pix < PW) {
      returnBall(pix, true, P.swingMs ? P.swing : SW_NONE);
      P.swingMs = 0;
      ny = PLAYER_Y - 1;
    } else {
      P.ballX = nx;
      P.ballY = PLAYER_Y;
      endPoint(false);
      return;
    }
  } else if (P.dirY < 0 && ny <= 0) {
    int8_t pix = nx - (int8_t)P.aiX;
    if (pix >= 0 && pix < PW) {
      uint8_t kind = SW_NONE, s = skill();
      if (s >= 2 && random(100) < 8 * s) kind = SW_SMASH;
      else if (s >= 5 && random(100) < 20) kind = SW_SLICE;
      returnBall(pix, false, kind);
      ny = 1;
    } else {
      P.ballX = nx;
      P.ballY = 0;
      endPoint(true);
      return;
    }
  }
  P.ballX = nx;
  P.ballY = ny;
  if (P.curve && ny == NET_Y) {  // the slice bends at the net
    P.dirX = -P.dirX;
    P.curve = false;
  }
}

static void moveCpu() {
  uint8_t s = skill();
  int8_t tl = 4;  // drift back to the middle
  if (P.dirY < 0 && P.ballY <= 6 + s / 2) {
    int8_t aim = 1;
    if (s >= 2) aim = (P.playerX + 1 < 5) ? 2 : 0;  // hit it away from you
    tl = predictX() + P.aiErr - aim;
  }
  if (tl < 0) tl = 0;
  if (tl > MATRIX_W - PW) tl = MATRIX_W - PW;
  if ((int8_t)random(100) < 35 - 4 * (int8_t)s) return;  // a lapse
  if (tl < (int8_t)P.aiX) P.aiX--;
  else if (tl > (int8_t)P.aiX) P.aiX++;
}

static void draw() {
  gfx::clear();
  if (P.phase == P_POINT) {  // the score: you, then the CPU
    gfx::digit(2, 3, P.myPts, BR_MAX);
    gfx::digit(7, 3, P.cpuPts, BR_MID);
    gfx::hline(5, 6, 5, BR_LOW);
    return;
  }
  for (uint8_t x = 0; x < MATRIX_W; x += 2) gfx::px(x, NET_Y, BR_LOW);
  for (uint8_t i = 0; i < PW; i++) {
    gfx::px(P.aiX + i, 0, BR_MID);
    gfx::px(P.playerX + i, PLAYER_Y, BR_MAX);
  }
  if (P.swingMs) {  // the racket in the air
    if (P.swing == SW_SMASH) {
      gfx::px(P.playerX - 1, PLAYER_Y, BR_MID);
      gfx::px(P.playerX + PW, PLAYER_Y, BR_MID);
    } else {
      gfx::px(P.playerX + PW / 2, PLAYER_Y - 1, BR_MID);
    }
  }
  if (P.phase != P_SERVE || ((P.phaseMs / 120) & 1)) gfx::px(P.ballX, P.ballY, BR_BRIGHT);
}

void reset() {
  P.playerX = P.aiX = (MATRIX_W - PW) / 2;
  P.myPts = P.cpuPts = P.played = 0;
  P.swingMs = P.coolMs = 0;
  P.swing = SW_NONE;
  P.aiErr = 0;
  P.aiAcc = 0;
  P.aiSeesCurve = false;
  serve(false);
  draw();
}

uint8_t frame() {
  bool pa = input::pressed(BTN_A), pb = input::pressed(BTN_B);

  int8_t d = engine::slide(P.pad, PAD_FIRST_MS, PAD_MS);  // a tap one pixel, held it runs
  if (P.phase != P_POINT) {
    if (d > 0 && P.playerX < MATRIX_W - PW) P.playerX++;
    else if (d < 0 && P.playerX > 0) P.playerX--;
  }

  if (P.swingMs) P.swingMs = P.swingMs > FRAME_MS ? P.swingMs - FRAME_MS : 0;
  if (P.coolMs) P.coolMs = P.coolMs > FRAME_MS ? P.coolMs - FRAME_MS : 0;
  if ((pa || pb) && P.coolMs == 0 && P.phase != P_POINT) {
    P.swing = pa ? SW_SMASH : SW_SLICE;
    P.swingMs = SWING_MS;
    P.coolMs = COOL_MS;
    sound::sfx(pa ? FX_SWING_A : FX_SWING_B);
  }

  if (P.phase == P_SERVE) {
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= SERVE_MS) P.phase = P_RALLY;
  } else if (P.phase == P_POINT) {
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= POINT_MS) {
      if (P.myPts >= SET_POINTS) { engine::score += 50; return GAME_WIN; }
      if (P.cpuPts >= SET_POINTS) return GAME_LOSE;
      serve(!P.toPlayer);
    }
  } else {
    P.aiSeesCurve = skill() >= 4;
    P.aiAcc += FRAME_MS;
    if (P.aiAcc >= aiPeriod()) { P.aiAcc = 0; moveCpu(); }
    P.ballAcc += FRAME_MS;
    if (P.ballAcc >= P.shotMs) { P.ballAcc = 0; moveBall(); }
  }
  draw();
  return GAME_ON;
}

}  // namespace tennis

#if KC_RADIO
/* ------------------------------------------------------------------ *
 *  TENNIS FOR TWO (RADIO=1 builds; GAMES.md, "TENNIS FOR TWO")        *
 * ------------------------------------------------------------------ *
 * The host runs the ball and both paddles (engine.h, "Two players"):
 * its own at the bottom (row 11), the guest's at the top (row 0), in its
 * coordinates. Each board draws from its own side: the guest's picture
 * is the host's turned round (x -> 11 - x, y -> 11 - y), so each player
 * sees their own paddle at the bottom, bright, and the other's at the
 * top; the guest's Left/Right are turned round with it. The court is the
 * same both ways: the net is two dotted rows (5 and 6, offset), a serve
 * starts on the server's side of it, a slice bends just past the middle,
 * and both ends are 10 rows from the ball's first row after a return.
 *
 * Before each match a coin is tossed on both screens: it spins, lands,
 * and rolls to the player who serves first (the host's random pick, in
 * the shared state). The record between the two boards (matches won by
 * each, ever) shows before the first match and after each one, your
 * number on your side; both boards keep it (save.h, "versus") and the
 * larger of the two is taken when they meet. */

#include "tennis_two.h"

namespace tennis {

#define T2_NET_A 5        // the net: row 5 on even x, row 6 on odd x (the same turned round)
#define T2_NET_B 6
#define T2_RALLY_START 170  // ms a row at a serve (1P: 175 - 5 x skill)
#define T2_OVER_PTS SET_POINTS

enum : uint8_t { T_SERVE, T_RALLY, T_POINT, T_OVER, T_COIN, T_RECORD };

/* The screens timed in frames (20 ms), on the shared clock. */
#define T2_RECORD_FRAMES 100      // the record before the session's first match: 2 s
#define T2_OVER_SCORE_FRAMES 100  // after a match: the score for 2 s, then the record
#define T2_COUNT_FRAMES 25        // ... whose winner's number goes up 0.5 s in
#define T2_REMATCH_FRAMES 150     // A on both plays again from here on (pressed sooner, it waits): 3 s
#define T2_COIN_STEPS 16          // the coin's quarter turns, each a little slower
#define T2_COIN_HOLD 20           // landed, face up
#define T2_COIN_ROW 4             // frames a row, rolling to the server
#define T2_COIN_ROWS 4
#define T2_COIN_FLASH 20          // at the server's paddle, which blinks
constexpr uint8_t t2spinLen(uint8_t k) { return (uint8_t)(2 + k / 3); }
constexpr uint8_t t2coinLand() {
  uint8_t t = 0;
  for (uint8_t k = 0; k < T2_COIN_STEPS; k++) t = (uint8_t)(t + t2spinLen(k));
  return t;
}
#define T2_COIN_ROLL (t2coinLand() + T2_COIN_HOLD)
#define T2_COIN_AT (T2_COIN_ROLL + T2_COIN_ROWS * T2_COIN_ROW)
#define T2_COIN_END (T2_COIN_AT + T2_COIN_FLASH)
static_assert(T2_COIN_END < 255, "the coin fits the shared clock");

/* The coin's quarter turn at clock c (0..T2_COIN_STEPS - 1), or
   T2_COIN_STEPS once it has landed. */
static uint8_t t2coinStep(uint8_t c) {
  uint8_t k = 0, t = 0;
  while (k < T2_COIN_STEPS && (uint8_t)(t + t2spinLen(k)) <= c) {
    t = (uint8_t)(t + t2spinLen(k));
    k++;
  }
  return k;
}
enum : uint8_t { EV_NONE, EV_POCK, EV_SMASH, EV_SLICE, EV_SWING_A, EV_SWING_B, EV_WALL, EV_POINT, EV_OVER,
                 EV_REMATCH };
#define EV_WHO 0x80  // the event's player: 0 the host, EV_WHO the guest

static const Sfx FX_COIN_TICK[] PROGMEM = {{3000, 3000, 6, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_COIN_LAND[] PROGMEM = {{2000, 4000, 50, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_RECORD_UP[] PROGMEM = {{2600, 2600, 40, SFX_TONE}, {3500, 3500, 70, SFX_TONE}, {0, 0, 0, 0}};

/* What both boards agree on (the fingerprint's), in the host's
   coordinates. All bytes: hashed as they are. */
struct Shared {
  uint8_t ballX, ballY, ballOn;  // ballOn: drawn now (a serve blinks)
  uint8_t pad[2];                // left pixels: [0] the host's (row 11), [1] the guest's (row 0)
  uint8_t pts[2];
  uint8_t phase;
  uint8_t swing[2];              // the racket in the air: SW_NONE, SW_SMASH, SW_SLICE
  uint8_t ready[2];              // T_OVER: asked for a rematch
  uint8_t ev, evSeq;             // the newest sound event and a count of them
  uint8_t match;                 // matches started in the session, mod 16
  uint8_t clock;                 // frames in this phase, saturating (the coin, the record, after a match)
  uint8_t first;                 // the coin: who serves the match's first point (0 the host, 1 the guest)
  uint8_t wins[2];               // the record: matches won between these two boards, ever
};

struct Player {
  uint16_t swingMs, coolMs;
  engine::Slide pad;
};

struct Match {  // the host's
  Shared s;
  int8_t dirX, dirY;
  bool curve, toHost;
  uint8_t rallyHits;
  uint16_t rallyMs, shotMs, ballAcc, phaseMs;
  uint16_t points, matches;
  Player p[2];
  uint32_t rng;
  bool merged;  // the guest's stored record has been weighed against ours
};

struct Bot {
  bool on;
  int8_t lastX, lastY, dx, dy, err;
  uint8_t pulse, pulseBtn, held, wait;
  uint32_t rng;
};

struct T2 {
  Match m;
  Shared view;  // what this board shows (the host: m.s)
  bool host, any;
  uint8_t heardSeq;
  uint8_t cuePhase, cueClock;  // the coin's and the record's sounds: what was last heard
  uint16_t tag;                // this pair in save.h's records (0: none)
  uint8_t recMine, recTheirs;  // the record as stored here at the start
  Bot bot;
};

/* TENNIS FOR TWO's RAM: the game pool too, in a layout of its own (it is
   another card than TENNIS, so the engine zeroes the pool between them). */
struct Pool2 {
  T2 own;          // this board's game
  uint8_t t2side;  // 1: the guest, whose picture is the host's turned round
};
GAME_POOL_AS(Pool2, P2);

static T2* t2;  // null: this board's own (P2.own); the host tests point it at each board's
static T2& cur() { return t2 ? *t2 : P2.own; }

static uint32_t t2rnd(uint32_t& r, uint32_t n) {
  r ^= r << 13;
  r ^= r >> 17;
  r ^= r << 5;
  return n ? r % n : 0;
}

/* ---- the host's match ---- */

static void t2event(Match& m, uint8_t kind, uint8_t who) {
  m.s.ev = (uint8_t)(kind | (who ? EV_WHO : 0));
  m.s.evSeq++;
}

static void t2serve(Match& m, bool towardHost) {
  m.toHost = towardHost;
  m.s.ballX = (uint8_t)(3 + t2rnd(m.rng, 6));
  m.s.ballY = towardHost ? T2_NET_A : T2_NET_B;  // on the server's side: 6 rows to either paddle
  m.dirX = (int8_t)((int8_t)t2rnd(m.rng, 3) - 1);
  m.dirY = towardHost ? 1 : -1;
  m.rallyMs = m.shotMs = T2_RALLY_START;
  m.rallyHits = 0;
  m.curve = false;
  m.ballAcc = 0;
  m.s.phase = T_SERVE;
  m.s.clock = 0;
  m.phaseMs = 0;
  m.s.ballOn = 0;
}

/* A new match from 0-0: the record first (the session's first match) or
   the coin straight away (a rematch); the coin picks who serves. */
static void t2newMatch(Match& m, uint8_t phase) {
  m.s.pts[0] = m.s.pts[1] = 0;
  m.s.ready[0] = m.s.ready[1] = 0;
  m.s.swing[0] = m.s.swing[1] = SW_NONE;
  m.s.pad[0] = m.s.pad[1] = (MATRIX_W - PW) / 2;
  for (uint8_t i = 0; i < 2; i++) {
    m.p[i].swingMs = m.p[i].coolMs = 0;
    m.p[i].pad = engine::Slide{};
  }
  m.s.ballX = m.s.ballY = 0;
  m.s.ballOn = 0;
  m.s.phase = phase;
  m.s.clock = 0;
  m.s.first = (uint8_t)(t2rnd(m.rng, 256) >> 7);
}

static void t2endPoint(Match& m, uint8_t winner) {
  m.s.pts[winner]++;
  m.points++;
  m.s.phase = T_POINT;
  m.phaseMs = 0;
  m.s.swing[0] = m.s.swing[1] = SW_NONE;
  m.p[0].swingMs = m.p[1].swingMs = 0;
  if (m.s.pts[winner] < T2_OVER_PTS) t2event(m, EV_POINT, winner);  // the last one: the match's tune, later
}

/* A return off player who's paddle; pix 0 is its pixel on the host's
   left (the guest's right): each edge sends the ball its own way. The
   middle sends an angled ball back straight, and a straight one off at an
   angle, either way: two players who only meet the ball (no aiming)
   would otherwise keep it straight from paddle to paddle for ever (the
   owner, 2026-11-26). A slice from the middle goes either way, to bend. */
static void t2return(Match& m, uint8_t pix, uint8_t who, uint8_t kind) {
  m.dirY = who ? 1 : -1;
  if (pix == 0) m.dirX = -1;
  else if (pix == PW - 1) m.dirX = 1;
  else m.dirX = (kind == SW_SLICE || m.dirX == 0) ? (t2rnd(m.rng, 2) ? 1 : -1) : 0;
  m.rallyHits++;
  if (m.rallyMs > RALLY_MIN_MS) m.rallyMs -= 4;
  m.shotMs = m.rallyMs;
  m.curve = false;
  if (kind == SW_SMASH) {
    m.shotMs = m.rallyMs * 2 / 3;
    t2event(m, EV_SMASH, who);
  } else if (kind == SW_SLICE) {
    m.curve = true;
    t2event(m, EV_SLICE, who);
  } else {
    t2event(m, EV_POCK, who);
  }
}

static void t2moveBall(Match& m) {
  Shared& s = m.s;
  int8_t nx = (int8_t)(s.ballX + m.dirX);
  if (nx < 0) {
    nx = 0;
    m.dirX = 1;
    t2event(m, EV_WALL, 0);
  } else if (nx >= MATRIX_W) {
    nx = MATRIX_W - 1;
    m.dirX = -1;
    t2event(m, EV_WALL, 0);
  }
  int8_t ny = (int8_t)(s.ballY + m.dirY);
  if (m.dirY > 0 && ny >= PLAYER_Y) {  // the host's end
    int8_t pix = (int8_t)(nx - s.pad[0]);
    if (pix >= 0 && pix < PW) {
      t2return(m, (uint8_t)pix, 0, m.p[0].swingMs ? s.swing[0] : SW_NONE);
      m.p[0].swingMs = 0;
      s.swing[0] = SW_NONE;
      ny = PLAYER_Y - 1;
    } else {
      s.ballX = (uint8_t)nx;
      s.ballY = PLAYER_Y;
      t2endPoint(m, 1);
      return;
    }
  } else if (m.dirY < 0 && ny <= 0) {  // the guest's
    int8_t pix = (int8_t)(nx - s.pad[1]);
    if (pix >= 0 && pix < PW) {
      t2return(m, (uint8_t)pix, 1, m.p[1].swingMs ? s.swing[1] : SW_NONE);
      m.p[1].swingMs = 0;
      s.swing[1] = SW_NONE;
      ny = 1;
    } else {
      s.ballX = (uint8_t)nx;
      s.ballY = 0;
      t2endPoint(m, 0);
      return;
    }
  }
  s.ballX = (uint8_t)nx;
  s.ballY = (uint8_t)ny;
  if (m.curve && ((m.dirY > 0 && ny == T2_NET_B) || (m.dirY < 0 && ny == T2_NET_A))) {  // just past the middle
    m.dirX = (int8_t)-m.dirX;
    m.curve = false;
  }
}

/* One 20 ms step with both players' buttons (pads[0] the host's, [1] the
   guest's, its Left/Right in its own turned-round view). */
static void t2step(Match& m, const engine::Pad* pads) {
  Shared& s = m.s;
  bool play = s.phase == T_SERVE || s.phase == T_RALLY;
  for (uint8_t who = 0; who < 2; who++) {
    const engine::Pad& pd = pads[who];
    Player& p = m.p[who];
    /* a tap one pixel, held it runs (engine::slide); the guest looks from the other end */
    bool l = pd.held & BTN_LEFT, r = pd.held & BTN_RIGHT, pl = pd.pressed & BTN_LEFT, pr = pd.pressed & BTN_RIGHT;
    int8_t d = who ? engine::slideFrom(p.pad, pr, pl, r, l, PAD_FIRST_MS, PAD_MS)
                   : engine::slideFrom(p.pad, pl, pr, l, r, PAD_FIRST_MS, PAD_MS);
    if (play) {
      if (d > 0 && s.pad[who] < MATRIX_W - PW) s.pad[who]++;
      else if (d < 0 && s.pad[who] > 0) s.pad[who]--;
    }
    if (p.swingMs) p.swingMs = p.swingMs > FRAME_MS ? (uint16_t)(p.swingMs - FRAME_MS) : 0;
    if (!p.swingMs) s.swing[who] = SW_NONE;
    if (p.coolMs) p.coolMs = p.coolMs > FRAME_MS ? (uint16_t)(p.coolMs - FRAME_MS) : 0;
    bool pa = pd.pressed & BTN_A, pb = pd.pressed & BTN_B;
    if ((pa || pb) && p.coolMs == 0 && play) {
      s.swing[who] = pa ? SW_SMASH : SW_SLICE;
      p.swingMs = SWING_MS;
      p.coolMs = COOL_MS;
      t2event(m, pa ? EV_SWING_A : EV_SWING_B, who);
    }
    if (s.phase == T_OVER && pa) s.ready[who] = 1;
  }

  if (s.phase == T_SERVE) {
    m.phaseMs = (uint16_t)(m.phaseMs + FRAME_MS);
    s.ballOn = (uint8_t)((m.phaseMs / 120) & 1);
    if (m.phaseMs >= SERVE_MS) {
      s.phase = T_RALLY;
      s.ballOn = 1;
    }
  } else if (s.phase == T_POINT) {
    m.phaseMs = (uint16_t)(m.phaseMs + FRAME_MS);
    if (m.phaseMs >= POINT_MS) {
      if (s.pts[0] >= T2_OVER_PTS || s.pts[1] >= T2_OVER_PTS) {
        uint8_t w = s.pts[1] > s.pts[0];
        s.phase = T_OVER;
        s.clock = 0;
        if (s.wins[w] < 255) s.wins[w]++;
        m.matches++;
        t2event(m, EV_OVER, w);
      } else {
        t2serve(m, !m.toHost);
      }
    }
  } else if (s.phase == T_OVER) {
    if (s.clock < 255) s.clock++;
    if (s.ready[0] && s.ready[1] && s.clock >= T2_REMATCH_FRAMES) {  // A on both: a rematch, in the session
      s.match = (uint8_t)((s.match + 1) & 15);
      t2newMatch(m, T_COIN);
      t2event(m, EV_REMATCH, 0);
    }
  } else if (s.phase == T_RECORD) {
    if (++s.clock >= T2_RECORD_FRAMES) {
      s.phase = T_COIN;
      s.clock = 0;
    }
  } else if (s.phase == T_COIN) {
    if (++s.clock >= T2_COIN_END) t2serve(m, s.first == 1);  // the server's ball goes toward the other
  } else {
    m.ballAcc = (uint16_t)(m.ballAcc + FRAME_MS);
    if (m.ballAcc >= m.shotMs) {
      m.ballAcc = 0;
      t2moveBall(m);
    }
  }
}

/* ---- the snapshot: 11 bytes ---- */

#define T2_SNAP_LEN 11
static_assert(T2_SNAP_LEN <= TWO_SNAP_MAX, "the snapshot fits a frame");

static uint8_t t2encode(const Shared& s, uint8_t* o) {
  o[0] = (uint8_t)(s.ballX | (s.ballY << 4));
  o[1] = (uint8_t)(s.pad[0] | (s.pad[1] << 4));
  o[2] = (uint8_t)(s.pts[0] | (s.pts[1] << 4));
  o[3] = (uint8_t)((s.phase & 3) | (s.ballOn << 2) | (s.swing[0] << 3) | (s.swing[1] << 5) | (s.ready[0] << 7));
  o[4] = (uint8_t)(s.ready[1] | (s.match << 1) | ((s.phase >> 2) << 5) | (s.first << 6));
  o[5] = s.ev;
  o[6] = s.evSeq;
  o[7] = s.clock;
  o[8] = s.wins[0];
  o[9] = s.wins[1];
  o[10] = 0;  // spare
  return T2_SNAP_LEN;
}

static bool t2decode(const uint8_t* d, uint8_t len, Shared& s) {
  if (len < T2_SNAP_LEN) return false;
  s.ballX = d[0] & 15;
  s.ballY = d[0] >> 4;
  s.pad[0] = d[1] & 15;
  s.pad[1] = d[1] >> 4;
  s.pts[0] = d[2] & 15;
  s.pts[1] = d[2] >> 4;
  s.phase = (uint8_t)((d[3] & 3) | (((d[4] >> 5) & 1) << 2));
  s.ballOn = (d[3] >> 2) & 1;
  s.swing[0] = (d[3] >> 3) & 3;
  s.swing[1] = (d[3] >> 5) & 3;
  s.ready[0] = d[3] >> 7;
  s.ready[1] = d[4] & 1;
  s.match = (d[4] >> 1) & 15;
  s.first = (d[4] >> 6) & 1;
  s.ev = d[5];
  s.evSeq = d[6];
  s.clock = d[7];
  s.wins[0] = d[8];
  s.wins[1] = d[9];
  return true;
}

static uint16_t t2fingerprint(const Shared& s) { return engine::twoHash((const uint8_t*)&s, sizeof(s)); }

/* ---- what each board plays and draws, from its own side ---- */

static void t2sound(const Shared& v, uint8_t side) {
  uint8_t kind = v.ev & 0x7F, who = (v.ev & EV_WHO) ? 1 : 0;
  bool mine = who == side;
  switch (kind) {
    case EV_POCK: sound::sfx(mine ? FX_POCK_ME : FX_POCK_CPU); break;
    case EV_SMASH: sound::sfx(FX_SMASH); break;
    case EV_SLICE: sound::sfx(FX_SLICE); break;
    case EV_SWING_A: if (mine) sound::sfx(FX_SWING_A); break;
    case EV_SWING_B: if (mine) sound::sfx(FX_SWING_B); break;
    case EV_WALL: if (!sound::busy()) sound::sfx(FX_WALL); break;
    case EV_POINT: sound::music(mine ? TUNE_POINT_WIN : TUNE_POINT_LOSE); break;
    case EV_OVER: sound::music(mine ? TUNE_WIN : TUNE_LOSE); break;
    case EV_REMATCH: sound::music(TUNE_INTRO); break;
    default: break;
  }
}

/* The coin's and the record's sounds, from the shared clock: each board
   plays what the clock has passed since it last looked (a lost frame
   skips a tick, never repeats one). */
static void t2cues(T2& t, uint8_t me) {
  const Shared& v = t.view;
  bool fresh = t.cuePhase != v.phase;
  uint8_t was = fresh ? 0 : t.cueClock;
  t.cuePhase = v.phase;
  t.cueClock = v.clock;
  if (!fresh && v.clock == was) return;
  if (v.phase == T_COIN) {
    if (was < T2_COIN_AT && v.clock >= T2_COIN_AT) sound::sfx(v.first == me ? FX_POCK_ME : FX_POCK_CPU);
    else if (was < t2coinLand() && v.clock >= t2coinLand()) sound::sfx(FX_COIN_LAND);
    else if (v.clock < t2coinLand() && t2coinStep(v.clock) != t2coinStep(was)) sound::sfx(FX_COIN_TICK);
  } else if (v.phase == T_OVER) {
    uint8_t up = T2_OVER_SCORE_FRAMES + T2_COUNT_FRAMES;
    if (was < up && v.clock >= up) sound::sfx(FX_RECORD_UP);
  }
}

static inline void cpx(int8_t x, int8_t y, uint8_t v) {  // a court pixel, the host's coordinates, from this side
  if (P2.t2side) gfx::px((int8_t)(MATRIX_W - 1 - x), (int8_t)(MATRIX_H - 1 - y), v);
  else gfx::px(x, y, v);
}

/* The coin's face, wf pixels wide as it turns (6 face up, 2 edge on),
   6 rows tall in the middle of the court, its corners cut. */
static bool t2inCoin(int8_t x, int8_t y, uint8_t wf) {
  if (y < 3 || y > 8) return false;
  int8_t h = (int8_t)(wf / 2), lo = (int8_t)(6 - h), hi = (int8_t)(5 + h);
  if ((y == 3 || y == 8) && wf >= 4) {
    lo++;
    hi--;
  }
  return x >= lo && x <= hi;
}

/* Before a match: both paddles, the coin spinning in the middle (its face
   6, 4, 2, 4 pixels wide as it turns, a little slower each turn), landed
   face up, then rolling as a 2 x 2 token to the paddle of the player who
   serves first, which blinks. Drawn in the host's coordinates (cpx), so
   on each board the token rolls to the server's side. */
static void t2drawCoin(const Shared& v, uint8_t me) {
  uint8_t c = v.clock;
  for (uint8_t who = 0; who < 2; who++) {
    if (c >= T2_COIN_AT && who == v.first && ((c - T2_COIN_AT) / 4) & 1) continue;  // the server's, blinking
    int8_t row = who ? 0 : PLAYER_Y;
    for (uint8_t i = 0; i < PW; i++) cpx((int8_t)(v.pad[who] + i), row, who == me ? BR_MAX : BR_MID);
  }
  if (c >= T2_COIN_ROLL) {
    uint8_t j = (uint8_t)((c - T2_COIN_ROLL) / T2_COIN_ROW + 1);
    if (j > T2_COIN_ROWS) j = T2_COIN_ROWS;
    int8_t top = v.first ? (int8_t)(5 - j) : (int8_t)(5 + j);  // toward row 0 (the guest) or row 11 (the host)
    for (int8_t y = top; y < top + 2; y++) {
      cpx(5, y, BR_MAX);
      cpx(6, y, BR_MAX);
    }
    return;
  }
  static const uint8_t WIDTH[4] = {6, 4, 2, 4};
  uint8_t k = t2coinStep(c);
  uint8_t wf = k < T2_COIN_STEPS ? WIDTH[k & 3] : 6;
  for (int8_t y = 3; y <= 8; y++) {
    for (int8_t x = 2; x <= 9; x++) {
      if (!t2inCoin(x, y, wf)) continue;
      bool rim = wf <= 2 || !t2inCoin((int8_t)(x - 1), y, wf) || !t2inCoin((int8_t)(x + 1), y, wf) ||
                 !t2inCoin(x, (int8_t)(y - 1), wf) || !t2inCoin(x, (int8_t)(y + 1), wf);
      cpx(x, y, rim ? BR_MAX : BR_MID);
    }
  }
}

static void t2num(int8_t y, uint8_t n, uint8_t v) {  // 0..99, in the middle
  if (n > 99) n = 99;
  gfx::number(n < 10 ? 6 : 8, y, n, v);
}

/* The record between the two boards: matches won by each, ever; yours on
   your side (the bottom, bright), the other's at the top, the net between.
   After a match (over) the winner's number goes up T2_COUNT_FRAMES in, and
   a bar at the right edge beside each number shows who has pressed A for
   another match (yours blinks until you have). */
static void t2drawRecord(const Shared& v, uint8_t me, bool over) {
  uint8_t other = (uint8_t)(1 - me), mine = v.wins[me], theirs = v.wins[other];
  if (over && v.clock < T2_OVER_SCORE_FRAMES + T2_COUNT_FRAMES) {  // before it goes up
    if ((uint8_t)(v.pts[1] > v.pts[0]) == me) {
      if (mine) mine--;
    } else if (theirs) {
      theirs--;
    }
  }
  t2num(0, theirs, BR_MID);
  for (int8_t x = 0; x < MATRIX_W; x++) gfx::px(x, (x & 1) ? T2_NET_B : T2_NET_A, BR_LOW);
  t2num(7, mine, BR_MAX);
  if (over) {
    if (v.ready[me]) gfx::vline(MATRIX_W - 1, 8, 10, BR_MAX);
    else if ((millis() / 300) & 1) gfx::vline(MATRIX_W - 1, 8, 10, BR_LOW);
    if (v.ready[other]) gfx::vline(MATRIX_W - 1, 1, 3, BR_MID);
  }
}

static void t2draw(const T2& t) {
  gfx::clear();
  const Shared& v = t.view;
  uint8_t me = t.host ? 0 : 1, other = (uint8_t)(1 - me);
  P2.t2side = me;
  for (int8_t x = 0; x < MATRIX_W; x++) cpx(x, (x & 1) ? T2_NET_B : T2_NET_A, BR_LOW);
  if (!t.host && !t.any) return;  // the guest, before the host's first picture
  if (v.phase == T_RECORD || (v.phase == T_OVER && v.clock >= T2_OVER_SCORE_FRAMES)) {
    gfx::clear();
    t2drawRecord(v, me, v.phase == T_OVER);
    return;
  }
  if (v.phase == T_COIN) {
    gfx::clear();
    t2drawCoin(v, me);
    return;
  }
  if (v.phase == T_POINT || v.phase == T_OVER) {  // the score: you, then the other (never turned round)
    gfx::clear();
    gfx::digit(2, 3, v.pts[me], BR_MAX);
    gfx::digit(7, 3, v.pts[other], BR_MID);
    gfx::hline(5, 6, 5, BR_LOW);
    if (v.phase == T_OVER) {
      /* A on both plays again: a bar under each digit once its player has
         pressed it (yours blinks until then); B leaves. A mark above the
         winner. */
      uint32_t ms = millis();
      if (v.ready[me]) gfx::hline(2, 4, 10, BR_MAX);
      else if ((ms / 300) & 1) gfx::hline(2, 4, 10, BR_LOW);
      if (v.ready[other]) gfx::hline(7, 9, 10, BR_MID);
      bool iWon = v.pts[me] > v.pts[other];
      gfx::hline(iWon ? 2 : 7, iWon ? 4 : 9, 1, BR_HIGH);
    }
    return;
  }
  for (uint8_t who = 0; who < 2; who++) {
    int8_t row = who ? 0 : PLAYER_Y, toward = who ? 1 : -1;
    bool mine = who == me;
    for (uint8_t i = 0; i < PW; i++) cpx((int8_t)(v.pad[who] + i), row, mine ? BR_MAX : BR_MID);
    uint8_t mark = mine ? BR_MID : BR_LOW;
    if (v.swing[who] == SW_SMASH) {
      cpx((int8_t)(v.pad[who] - 1), row, mark);
      cpx((int8_t)(v.pad[who] + PW), row, mark);
    } else if (v.swing[who] == SW_SLICE) {
      cpx((int8_t)(v.pad[who] + PW / 2), (int8_t)(row + toward), mark);
    }
  }
  if (v.ballOn) cpx((int8_t)v.ballX, (int8_t)v.ballY, BR_BRIGHT);
}

/* ---- the bot (the test firmware, the host tests) ---- */

#if KC_TWO_TEST || defined(KC_HOST)
/* Plays this board's player from what the board shows, in its own view
   (its paddle at the bottom): it follows a ball coming its way to where it
   will cross row 11 (walls included, a slice's bend not: it reads it
   late, as the CPU does), aims one pixel off now and then and misses by
   three about one return in nine, swings A or B now and then as the
   ball arrives, and asks for a rematch a second after a match. */
static void t2bot(T2& t) {
  Bot& b = t.bot;
  const Shared& v = t.view;
  uint8_t me = t.host ? 0 : 1;
  uint8_t held = 0;
  if (b.pulse) {
    b.pulse--;
    held |= b.pulseBtn;
  }
  int8_t x = (int8_t)v.ballX, y = (int8_t)v.ballY, pad = (int8_t)v.pad[me];
  if (me) {
    x = (int8_t)(MATRIX_W - 1 - x);
    y = (int8_t)(MATRIX_H - 1 - y);
    pad = (int8_t)(MATRIX_W - PW - pad);
  }
  if (v.phase == T_OVER) {
    if (!v.ready[me] && !b.pulse && ++b.wait >= 50) {
      b.wait = 0;
      b.pulse = 3;
      b.pulseBtn = BTN_A;
    }
    b.held = held;
    return;
  }
  b.wait = 0;
  if (v.phase == T_POINT || v.phase == T_COIN || v.phase == T_RECORD) {
    b.lastY = -1;
    b.dy = 0;
    b.held = held;
    return;
  }
  if (y != b.lastY) {
    if (b.lastY >= 0) {
      int8_t d = y > b.lastY ? 1 : -1;
      if (d != b.dy && d > 0) {  // it turned toward us: how well we'll read it
        uint32_t r = t2rnd(b.rng, 100);
        b.err = r < 11 ? (int8_t)(t2rnd(b.rng, 2) ? 3 : -3) : (int8_t)((int8_t)t2rnd(b.rng, 3) - 1);
      }
      b.dy = d;
      b.dx = (int8_t)(x - b.lastX);
      if (b.dx > 1 || b.dx < -1) b.dx = 0;
    }
    b.lastY = y;
    b.lastX = x;
    if (b.dy > 0 && y == PLAYER_Y - 2 && !b.pulse && t2rnd(b.rng, 100) < 30) {
      b.pulse = 3;
      b.pulseBtn = t2rnd(b.rng, 2) ? BTN_A : BTN_B;
    }
  }
  int8_t target = (MATRIX_W - PW) / 2;
  if (b.dy > 0 && v.phase == T_RALLY) {
    int8_t px = x, dx = b.dx;
    for (int8_t yy = y; yy < PLAYER_Y; yy++) {
      px = (int8_t)(px + dx);
      if (px < 0) {
        px = 0;
        dx = 1;
      } else if (px >= MATRIX_W) {
        px = MATRIX_W - 1;
        dx = -1;
      }
    }
    target = (int8_t)(px - 1 + b.err);
  }
  if (target < 0) target = 0;
  if (target > MATRIX_W - PW) target = MATRIX_W - PW;
  if (target < pad) held |= BTN_LEFT;
  else if (target > pad) held |= BTN_RIGHT;
  b.held = held;
}

void twoBot(bool on) {
  cur().bot.on = on;
  if (!on) cur().bot.held = 0;
}
bool twoBotOn() { return cur().bot.on; }
uint8_t twoBotButtons() { return cur().bot.on ? cur().bot.held : 0; }
#endif

void twoInfo(TwoInfo& i) {
  const T2& t = cur();
  const Shared& v = t.view;
  i.host = t.host;
  i.any = t.host || t.any;
  i.ballX = v.ballX;
  i.ballY = v.ballY;
  i.pad[0] = v.pad[0];
  i.pad[1] = v.pad[1];
  i.pts[0] = v.pts[0];
  i.pts[1] = v.pts[1];
  i.phase = v.phase;
  i.match = v.match;
  i.first = v.first;
  i.wins[0] = v.wins[0];
  i.wins[1] = v.wins[1];
  i.clock = v.clock;
  i.rally = t.host ? t.m.rallyHits : 0;
  i.points = t.host ? t.m.points : 0;
  i.matches = t.host ? t.m.matches : 0;
}

#ifdef KC_HOST
size_t twoStateSize() { return sizeof(T2); }
void twoUseState(void* s) { t2 = (T2*)s; }
#endif

/* ---- the engine's entry points ---- */

static void draw2() { t2draw(cur()); }

static uint8_t t2sat(uint16_t n) { return (uint8_t)(n > 255 ? 255 : n); }

/* After the session (the radio off): keep the record if it has grown
   here (a match won or lost, or the other board's larger one taken). A
   board that saw fewer matches than it had stored (the guest's picture
   from before the host weighed the records) keeps its own. */
static void save2() {
  T2& t = cur();
  if (!t.tag || !(t.host || t.any)) return;
  uint8_t me = t.host ? 0 : 1, mine = t.view.wins[me], theirs = t.view.wins[1 - me];
  if ((uint16_t)(mine + theirs) <= (uint16_t)(t.recMine + t.recTheirs)) return;
  engine::storeVersus(t.tag, mine, theirs);
}

void reset2() {
  T2& t = cur();
  Bot keep = t.bot;
  t = T2();
  t.bot.on = keep.on;
  t.bot.rng = keep.rng ? keep.rng : (micros() | 1);
  t.bot.lastY = -1;
  t.host = engine::twoHost();
  t.tag = engine::twoVersusTag();
  if (!t.tag || !engine::loadVersus(t.tag, t.recMine, t.recTheirs)) t.recMine = t.recTheirs = 0;
  if (t.host) {
    t.m.rng = (micros() * 2654435761u) ^ 0x5BD1E995u ^ ((uint32_t)t.tag << 16);
    if (!t.m.rng) t.m.rng = 1;
    t2newMatch(t.m, T_RECORD);
    t.m.s.wins[0] = t.recMine;
    t.m.s.wins[1] = t.recTheirs;
    t.view = t.m.s;
  } else {
    uint8_t rec[2] = {t.recMine, t.recTheirs};  // the host weighs it against its own
    engine::twoGuestOut(rec, 2);
  }
  t.heardSeq = t.view.evSeq;
  t.cuePhase = t.view.phase;
  t.cueClock = t.view.clock;
  engine::twoDraw = draw2;
  engine::onLeave = save2;
  t2draw(t);
}

/* The host: the guest's stored record, once heard. If it has seen more
   matches between the two than ours, it is the one kept (turned to our
   side), with the matches of this session on top. */
static void t2weigh(T2& t) {
  Match& m = t.m;
  const uint8_t* g;
  uint8_t len;
  if (m.merged || !engine::twoGuestIn(g, len) || len < 2) return;
  m.merged = true;
  if ((uint16_t)(g[0] + g[1]) <= (uint16_t)(t.recMine + t.recTheirs)) return;
  uint8_t addMine = (uint8_t)(m.s.wins[0] - t.recMine), addTheirs = (uint8_t)(m.s.wins[1] - t.recTheirs);
  m.s.wins[0] = t2sat((uint16_t)(g[1] + addMine));
  m.s.wins[1] = t2sat((uint16_t)(g[0] + addTheirs));
}

uint8_t frame2() {
  T2& t = cur();
  uint8_t me = t.host ? 0 : 1;
  if (t.host) {
    engine::Pad pads[2] = {engine::twoPad(0), engine::twoPad(1)};
    t2weigh(t);
    t2step(t.m, pads);
    t.view = t.m.s;
    uint8_t snap[TWO_SNAP_MAX];
    engine::twoOut(snap, t2encode(t.view, snap));
  } else {
    const uint8_t* d;
    uint8_t len;
    if (engine::twoIn(d, len) && t2decode(d, len, t.view)) {
      if (!t.any) {  // the first picture: no old sounds
        t.heardSeq = t.view.evSeq;
        t.cuePhase = t.view.phase;
        t.cueClock = t.view.clock;
      }
      t.any = true;
    }
  }
  if ((t.host || t.any) && t.view.evSeq != t.heardSeq) {
    t.heardSeq = t.view.evSeq;
    t2sound(t.view, me);
  }
  if (t.host || t.any) t2cues(t, me);
  engine::twoShared(t2fingerprint(t.view));
#if KC_TWO_TEST || defined(KC_HOST)
  if (t.bot.on) t2bot(t);
#endif
  if (t.view.phase == T_OVER && (engine::twoPad(0).pressed & BTN_B)) return GAME_LEAVE;  // B after a match: leave
  return GAME_ON;
}

}  // namespace tennis
#endif  // KC_RADIO

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "TENNIS";
static const char LABEL[] PROGMEM = "SCORE ";
/* Tennis: two paddles, the net, a ball mid-rally */
static const uint16_t ICON[12] PROGMEM = {
  0x070, 0x000, 0x000, 0x000, 0x000, 0x555,
  0x000, 0x040, 0x000, 0x000, 0x0E0, 0x000
};

extern const GameDef GAME_TENNIS = {tennis::reset, tennis::frame, NAME, LABEL, ICON,
                                    tennis::TUNE_INTRO, tennis::TUNE_LOSE, tennis::TUNE_WIN, 0};

#if KC_RADIO
static const char NAME2[] PROGMEM = "TENNIS FOR TWO";
/* Tennis for two: two paddles, the two-row net, a ball */
static const uint16_t ICON2[12] PROGMEM = {
  0x070, 0x000, 0x000, 0x100, 0x000, 0x555,
  0xAAA, 0x000, 0x000, 0x000, 0x0E0, 0x000
};

extern const GameDef GAME_TENNIS2 = {tennis::reset2, tennis::frame2, NAME2, LABEL, ICON2, tennis::TUNE_INTRO,
                                     tennis::TUNE_LOSE, tennis::TUNE_WIN, GF_TWO | GF_SCORELESS, TENNIS2_LINK_ID};
#endif
