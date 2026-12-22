/*
 * RALLY — a top-down arcade road race against the clock, in three races.
 *
 * The road scrolls down as you drive up it and bends left and right. Each
 * race is 3 laps of a closed course with 4 checkpoints a lap (a BR_HIGH
 * line across the road; the last one is the chequered finish). You start
 * with 35 s; every checkpoint adds time. Time out: lose. Races 1 and 2
 * must be finished on the podium (3rd or better) to move on to the next
 * course (tighter bends, a narrower road, more rivals), and race 3 must be
 * won; any other place at a finish blinks and the round is lost.
 *
 * Left/Right: steer; the lateral rate grows with speed. On a bend the road
 * drifts you outward, so steer into it. A: hold to accelerate (strongly at
 * low speed, tapering near the top); let go and you coast down. B: brake.
 * Up is the gas too and Down the brake (a diagonal steers at the same time). The grass slows you sharply, with a rumble, but is no
 * crash. Rivals (4, 5, 6): each has its own top speed and line, slows in
 * tight bends and changes lanes. Overtake one: 100. Touch one: both are
 * knocked sideways, you lose speed, crunch. Checkpoints show the time left
 * (3x5 digits) then your position; the last 5 s blink a digit.
 *
 * Score: 1 per 10 rows, 100 per overtake, at each finish a position bonus
 * (500/300/200/100...) and 10 per second left.
 *
 * Levels: you BR_MAX (2x3), rivals BR_BRIGHT/BR_HIGH, road edges BR_MID, curbs
 * dashed BR_LOW (two rows lit, two dark) and scroll with your speed, grass
 * dark with BR_LOW tufts that scroll too.
 *
 * Geometry: the camera is aligned with the road at the car's row (screen
 * row 10 = distance 0). Curvature (px per row^2) is smoothed over a few
 * rows and integrated twice to give each row's centre. Positions along the
 * course are in 1/4096 row, speeds in 1/4096 row per frame, lateral
 * positions (relative to the road's centre) in 1/256 px.
 */
#include "display.h"
#include "engine.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"
#include "sys.h"

namespace rally {

#define NRIV_MAX 6
#define START_MS 35000
#define CAR_TOP 8
#define REF_ROW 10
#define CP_PER_RACE 12
#define QUALIFY_PLACE 3  // races 1 and 2: finish this or better to go on; race 3: first to win
#define DNQ_MS 2400      // the place you didn't make blinks this long, then the round is lost

struct Seg {
  uint8_t len;
  int8_t c;  // curvature, 1/256 px per row^2 (+ bends right)
  uint8_t w; // road width in px
};

/* Each lap's length is a multiple of 4. */
static const Seg C1[] PROGMEM = {{36, 0, 7}, {28, 8, 7}, {16, 0, 7}, {28, -9, 7}, {30, 0, 7},
                                 {24, 10, 7}, {18, 0, 7}, {20, -10, 7}, {24, 0, 7}, {16, 6, 7},
                                 {20, -6, 7}, {20, 0, 7}};
static const Seg C2[] PROGMEM = {{30, 0, 6}, {26, 12, 6}, {14, 0, 6}, {24, -13, 6}, {14, 0, 6},
                                 {18, 14, 5}, {18, -14, 5}, {22, 0, 6}, {26, 12, 6}, {18, -12, 6},
                                 {30, 0, 6}, {20, 13, 6}, {14, 0, 6}, {26, -8, 6}, {20, 0, 6}};
static const Seg C3[] PROGMEM = {{24, 0, 6}, {24, 16, 5}, {14, -16, 5}, {18, 0, 5}, {26, -18, 5},
                                 {16, 18, 5}, {14, 0, 5}, {22, 16, 5}, {22, -16, 5}, {18, 0, 6},
                                 {26, 18, 5}, {20, -14, 5}, {16, 14, 5}, {24, 0, 5}, {26, -18, 5},
                                 {30, 10, 6}, {20, 0, 6}};

struct Course {
  const Seg* segs;
  uint8_t n;
  int16_t top;     // the car's top speed
  uint8_t riv;     // rivals
  uint16_t add;    // ms per checkpoint
  uint8_t pct[NRIV_MAX];  // rivals' top speeds, % of top
};
static const Course COURSES[3] PROGMEM = {
    {C1, sizeof(C1) / sizeof(Seg), 1100, 4, 7000, {78, 84, 90, 72, 0, 0}},
    {C2, sizeof(C2) / sizeof(Seg), 1180, 5, 6500, {84, 90, 95, 78, 87, 0}},
    {C3, sizeof(C3) / sizeof(Seg), 1260, 6, 6000, {88, 93, 96, 82, 90, 85}},
};
static const uint16_t POS_BONUS[7] PROGMEM = {500, 300, 200, 100, 60, 40, 20};

struct Rival {
  int32_t pos;
  int16_t spd, lat, tgt, vx;
  int16_t top;
  uint8_t timer;
  bool ahead;
};

enum : uint8_t { P_COUNT, P_RUN, P_FINISH, P_OUT, P_DNQ };

static const Seg* segs;

/* ---- sound ---- */
static const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(55), NT(E6, 2), NT(E6, 1), NT(G6, 2), NT(A6, 2), NT(B6, 2), NT(A6, 1), NT(E7, 6), TUNE_END};
static const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(80), NT(A6, 2), NT(F6, 2), NT(D6, 2), NT(A5, 3), NT(D6, 2), NT(D5, 8), TUNE_END};
static const uint8_t TUNE_WIN[] PROGMEM = {
    TEMPO(60), NT(D6, 2), NT(FS6, 2), NT(A6, 2), NT(D7, 4), NT(B6, 2), NT(D7, 2), NT(FS7, 3),
    NT(A7, 8), TUNE_END};
static const uint8_t TUNE_FINISH[] PROGMEM = {
    TEMPO(55), NT(G6, 2), NT(B6, 2), NT(D7, 2), NT(G7, 5), RS(1), NT(D7, 2), NT(G7, 6), TUNE_END};
static const uint8_t TUNE_FINAL[] PROGMEM = {
    TEMPO(45), NT(A6, 2), NT(CS7, 2), NT(E7, 2), NT(A7, 6), TUNE_END};

static const Sfx FX_BEEP[] PROGMEM = {{1500, 1500, 90, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_GO[] PROGMEM = {{2400, 2400, 220, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_CHECK[] PROGMEM = {{2200, 2200, 60, SFX_TONE}, {3000, 3000, 90, SFX_TONE},
                                       {0, 0, 0, 0}};
static const Sfx FX_OVER[] PROGMEM = {{2800, 3600, 45, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_DNQ[] PROGMEM = {{900, 500, 160, SFX_TONE}, {500, 300, 220, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_BUMP[] PROGMEM = {{2000, 500, 70, SFX_NOISE}, {900, 250, 90, SFX_NOISE},
                                      {0, 0, 0, 0}};
static const Sfx FX_RUMBLE[] PROGMEM = {{500, 350, 40, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_SQUEAL[] PROGMEM = {{3700, 2700, 70, SFX_TONE}, {0, 0, 0, 0}};

static inline int ab(int v) { return v < 0 ? -v : v; }

/* ---- the course ---- */
/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  uint8_t nseg, race, nRiv, phase, nextCp, bumpCd, rumbleCd, squealCd, countBeep;
  uint8_t lapShow;
  uint8_t place;  // at the finish line: what blinks while the car rolls on and the rivals pass it
  uint16_t lapRows, cpEvery, phaseMs, hudMs, countMs, goMs;
  int16_t top, speed, carC, carVx, addMs;
  int32_t timeMs, bonus;
  uint32_t pos, distRows;
  uint16_t bumps, overtakes;
  int16_t cfCar;
  int16_t roadOff[12], roadW[12];
  Rival rv[NRIV_MAX];
};
GAME_POOL(Pool);

static void segAt(int32_t row, int8_t* c, uint8_t* w) {
  int32_t r = row % (int32_t)P.lapRows;
  if (r < 0) r += P.lapRows;
  for (uint8_t i = 0; i < P.nseg; i++) {
    uint8_t len = pgm_read_byte(&segs[i].len);
    if (r < len) {
      *c = (int8_t)pgm_read_byte(&segs[i].c);
      *w = pgm_read_byte(&segs[i].w);
      return;
    }
    r -= len;
  }
  *c = 0;
  *w = 6;
}

static void computeRoad() {
  int32_t base = (int32_t)(P.pos >> 12);
  int32_t cf = 0, h = 0, off = 0;
  for (int8_t d = -8; d <= REF_ROW; d++) {
    int8_t c;
    uint8_t w;
    segAt(base + d, &c, &w);
    if (d == -8) cf = (int32_t)c * 16;
    else cf += (((int32_t)c * 16) - cf) >> 2;
    if (d >= 1) { h += cf; off += h; }
    if (d == 0) P.cfCar = (int16_t)cf;
    int8_t r = REF_ROW - d;
    if (r >= 0 && r <= 11) {
      int32_t o = d <= 0 ? 0 : (off * 3 >> 5);
      if (o > 1150) o = 1150;
      if (o < -1150) o = -1150;
      P.roadOff[r] = (int16_t)o;
      P.roadW[r] = w;
    }
  }
}

static inline int8_t leftPx(int16_t centre) { return (int8_t)((1536 + centre - 128) >> 8); }
static int16_t limFor(int16_t w) { return (int16_t)(w * 128 - 320); }

/* ---- setup ---- */
static void setupRace() {
  const Course* c = &COURSES[P.race];
  segs = (const Seg*)pgm_read_ptr(&c->segs);
  P.nseg = pgm_read_byte(&c->n);
  P.top = (int16_t)pgm_read_word(&c->top);
  P.nRiv = pgm_read_byte(&c->riv);
  P.addMs = (int16_t)pgm_read_word(&c->add);
  P.lapRows = 0;
  for (uint8_t i = 0; i < P.nseg; i++) P.lapRows += pgm_read_byte(&segs[i].len);
  P.cpEvery = P.lapRows / 4;
  P.pos = 0;
  P.speed = 0;
  P.carC = 0;
  P.carVx = 0;
  P.timeMs = START_MS;
  P.nextCp = 1;
  P.bumpCd = P.rumbleCd = P.squealCd = 0;
  P.hudMs = 3000;
  P.lapShow = 0;
  for (uint8_t i = 0; i < P.nRiv; i++) {
    Rival& r = P.rv[i];
    r.pos = (int32_t)(3 + 4 * i) << 12;
    r.spd = 0;
    r.lat = (i & 1) ? 300 : -300;
    r.tgt = r.lat;
    r.vx = 0;
    r.top = (int16_t)((int32_t)P.top * pgm_read_byte(&c->pct[i]) / 100);
    r.timer = (uint8_t)(40 + random(0, 80));
    r.ahead = true;
  }
  P.phase = P_COUNT;
  P.countMs = 0;
  P.countBeep = 0;
  P.goMs = 0;
  computeRoad();
}

static void setScore() {
  int32_t s = (int32_t)(P.distRows / 10) + P.bonus;
  engine::score = s > 65535 ? 65535 : (uint16_t)s;
}

static uint8_t rankNow() {
  uint8_t k = 1;
  for (uint8_t i = 0; i < P.nRiv; i++)
    if (P.rv[i].pos > (int32_t)P.pos) k++;
  return k;
}

/* ---- rivals ---- */
static void updateRivals() {
  for (uint8_t i = 0; i < P.nRiv; i++) {
    Rival& r = P.rv[i];
    int8_t c;
    uint8_t w;
    segAt(r.pos >> 12, &c, &w);
    int16_t lim = limFor(w);
    int16_t tgtS = (int16_t)(r.top - ab(c) * 10);
    bool blocked = false;
    for (uint8_t j = 0; j < P.nRiv; j++) {
      if (j == i) continue;
      int32_t gap = (P.rv[j].pos - r.pos) >> 12;
      if (gap > 0 && gap < 5 && ab(P.rv[j].lat - r.lat) < 640) {
        blocked = true;
        if (tgtS > P.rv[j].spd) tgtS = P.rv[j].spd;
        if (gap < 3) tgtS -= 40;
        if (r.timer > 30) r.timer = 0;
        if (r.timer == 0) {
          r.tgt = P.rv[j].lat > 0 ? -lim : lim;
          r.timer = 30;
        }
      }
    }
    if (r.timer) r.timer--;
    else if (!blocked) {
      r.timer = (uint8_t)(50 + random(0, 100));
      if (ab(c) >= 6) r.tgt = (int16_t)((c > 0 ? 1 : -1) * lim * 2 / 3);
      else r.tgt = (int16_t)random(-lim, lim + 1);
    }
    if (tgtS < 200) tgtS = 200;
    if (r.spd < tgtS) r.spd += ((tgtS - r.spd) >> 6) + 2;
    else r.spd -= ((r.spd - tgtS) >> 4) + 1;
    int16_t st = r.tgt - r.lat;
    if (st > 12) st = 12;
    if (st < -12) st = -12;
    r.lat += st + r.vx;
    r.vx -= r.vx / 4;
    if (r.lat > lim) r.lat = lim;
    if (r.lat < -lim) r.lat = -lim;
    r.pos += r.spd;
  }
}

/* ---- the frame ---- */
static void draw() {
  gfx::clear();
  int32_t base = (int32_t)(P.pos >> 12);
  for (int8_t r = 0; r < 12; r++) {
    int32_t absRow = base + (REF_ROW - r);
    int16_t cx = 1536 + P.roadOff[r];
    int16_t w = P.roadW[r];
    int8_t L = (int8_t)((cx - w * 128 + 128) >> 8);
    int8_t R = (int8_t)(L + w - 1);
    uint8_t stripe = ((absRow >> 1) & 1) ? BR_LOW : BR_OFF;
    gfx::px(L - 1, r, BR_MID);
    gfx::px(R + 1, r, BR_MID);
    gfx::px(L - 2, r, stripe);
    gfx::px(R + 2, r, stripe);
    uint32_t hsh = (uint32_t)absRow * 0x9E3779B1u;
    if ((hsh >> 28) < 2) {
      int8_t x = (int8_t)((hsh >> 8) % 12);
      if (x < L - 2 || x > R + 2) gfx::px(x, r, BR_LOW);
    }
  }
  /* the next checkpoint line */
  if (P.nextCp <= CP_PER_RACE && (P.phase == P_RUN || P.phase == P_COUNT)) {
    int32_t cp = (int32_t)P.nextCp * P.cpEvery;
    int32_t dd = cp - base;
    int32_t r = REF_ROW - dd;
    if (dd >= 1 && r >= 0 && r <= 11) {
      int16_t cx = 1536 + P.roadOff[r];
      int16_t w = P.roadW[r];
      int8_t L = (int8_t)((cx - w * 128 + 128) >> 8);
      for (int8_t x = L; x < L + w; x++)
        gfx::px(x, (int8_t)r, P.nextCp == CP_PER_RACE ? ((x & 1) ? BR_MAX : BR_LOW) : BR_HIGH);
    }
  }
  for (uint8_t i = 0; i < P.nRiv; i++) {
    int32_t dr = (P.rv[i].pos - (int32_t)P.pos) >> 12;
    if (dr < -3 || dr > 11) continue;
    int32_t rt = CAR_TOP - dr;
    int32_t ci = rt + 1;
    if (ci < 0) ci = 0;
    if (ci > 11) ci = 11;
    int8_t x = leftPx(P.roadOff[ci] + P.rv[i].lat);
    gfx::fillRect(x, (int8_t)rt, 2, 3, (i & 1) ? BR_HIGH : BR_BRIGHT);
  }
  bool blink = P.phase == P_OUT && ((P.phaseMs / 100) & 1);
  if (!blink) gfx::fillRect(leftPx(P.carC), CAR_TOP, 2, 3, BR_MAX);
  /* overlays */
  if (P.phase == P_COUNT) {
    uint8_t n = P.countBeep > 3 ? 3 : P.countBeep;
    for (uint8_t i = 0; i < 3; i++)
      gfx::fillRect(2 + 3 * i, 1, 2, 2, i < n ? BR_HIGH : BR_LOW);
    if (P.countBeep >= 1 && P.countBeep <= 3) {
      gfx::fillRect(4, 3, 5, 7, BR_OFF);
      gfx::digit(5, 4, 4 - P.countBeep, BR_MAX);
    }
  } else if (P.phase == P_RUN) {
    if (P.goMs) gfx::fillRect(2, 1, 8, 2, BR_MAX);
    if (P.hudMs < 2400) {
      if (P.hudMs < 800) {
        gfx::fillRect(2, 0, 9, 7, BR_OFF);
        gfx::number(9, 1, (uint16_t)((P.timeMs + 999) / 1000), BR_BRIGHT);
      } else if (P.hudMs < 1500) {
        gfx::fillRect(4, 0, 5, 7, BR_OFF);
        gfx::digit(5, 1, rankNow(), BR_BRIGHT);
      } else if (P.lapShow) {
        uint8_t lap = (uint8_t)((P.nextCp - 1) / 4 + 1);
        int8_t x0 = (int8_t)((12 - (2 * lap - 1)) / 2);
        gfx::fillRect(x0 - 1, 0, 2 * lap + 1, 3, BR_OFF);
        for (uint8_t i = 0; i < lap; i++) gfx::px(x0 + 2 * i, 1, BR_BRIGHT);
      }
    }
    if (P.timeMs <= 5000 && ((P.timeMs / 250) & 1)) {
      gfx::fillRect(8, 0, 4, 7, BR_OFF);
      gfx::digit(9, 1, (uint8_t)((P.timeMs + 999) / 1000), BR_HIGH);
    }
  } else if (P.phase == P_FINISH || P.phase == P_DNQ) {
    if ((P.phaseMs / 200) & 1) {
      gfx::fillRect(4, 2, 5, 7, BR_OFF);
      gfx::digit(5, 3, P.place, BR_MAX);
    }
  }
}

void reset() {
  P.race = 0;
  P.distRows = 0;
  P.bonus = 0;
  P.bumps = P.overtakes = 0;
  engine::score = 0;
  setupRace();
  draw();
}

static void bump(Rival& r, int32_t d, int8_t pxP, int8_t pxR) {
  int8_t dir = pxP > pxR ? 1 : pxP < pxR ? -1 : ((P.pos >> 12) & 1 ? 1 : -1);
  P.carVx = (int16_t)(dir * 70);
  r.vx = (int16_t)(-dir * 70);
  if (d >= 0) P.speed = (int16_t)(P.speed * 5 / 8);
  r.spd = (int16_t)(r.spd * 7 / 8);
  P.bumpCd = 25;
  P.bumps++;
  sound::sfx(FX_BUMP);
}

uint8_t frame() {
  if (P.phase == P_COUNT) {
    P.countMs += FRAME_MS;
    static const uint16_t AT[4] = {0, 700, 1400, 2100};
    while (P.countBeep < 4 && P.countMs >= AT[P.countBeep]) {
      sound::sfx(P.countBeep == 3 ? FX_GO : FX_BEEP);
      P.countBeep++;
    }
    if (P.countMs >= 2100) {
      P.phase = P_RUN;
      P.hudMs = 1500;
      P.lapShow = 1;
      P.goMs = 400;
    }
    draw();
    return GAME_ON;
  }

  if (P.phase == P_DNQ) {  // finished out of the places: the place blinks, the car rolls to a stop
    P.phaseMs += FRAME_MS;
    P.speed -= (P.speed >> 5) + 1;
    if (P.speed < 0) P.speed = 0;
    P.pos += P.speed;
    computeRoad();
    updateRivals();
    draw();
    return P.phaseMs >= DNQ_MS ? GAME_LOSE : GAME_ON;
  }
  if (P.phase == P_OUT) {
    P.phaseMs += FRAME_MS;
    P.speed -= (P.speed >> 5) + 1;
    if (P.speed < 0) P.speed = 0;
    P.pos += P.speed;
    computeRoad();
    updateRivals();
    draw();
    return P.phaseMs >= 800 ? GAME_LOSE : GAME_ON;
  }

  uint32_t oldRow = P.pos >> 12;
  bool running = P.phase == P_RUN;
  int8_t dx = running ? input::dx() : 0;
  /* Up is the gas too, Down the brake (a newcomer presses Up to go forward in a top-down racer, and
     found it did nothing: 2026-11-22); with Left or Right it is a diagonal of the D-pad. */
  bool a = running && input::held(BTN_A | BTN_UP), b = running && input::held(BTN_B | BTN_DOWN);
  bool off = ab(P.carC) > P.roadW[REF_ROW] * 128;

  if (b) {
    if (P.speed > P.top * 6 / 10 && P.squealCd == 0 && !sound::busy()) {
      sound::sfx(FX_SQUEAL);
      P.squealCd = 11;
    }
    P.speed -= 28 + (P.speed >> 5);
  } else if (a) {
    if (P.speed < P.top) P.speed += ((P.top - P.speed) >> 6) + 3;
  } else {
    P.speed -= (P.speed >> 8) + 1;
  }
  if (dx) P.speed -= P.speed >> 9;
  if (off) {
    int16_t cap = P.top / 3;
    if (P.speed > cap) P.speed -= ((P.speed - cap) >> 3) + 2;
    if (P.speed > 80 && P.rumbleCd == 0 && !sound::busy()) {
      sound::sfx(FX_RUMBLE);
      P.rumbleCd = 6;
    }
  }
  if (P.speed > P.top) P.speed = P.top;
  if (P.speed < 0) P.speed = 0;
  if (P.squealCd) P.squealCd--;
  if (P.rumbleCd) P.rumbleCd--;
  if (P.bumpCd) P.bumpCd--;

  P.carC += (int16_t)(dx * (3 + (P.speed >> 6)) + P.carVx - (int32_t)P.cfCar * P.speed / 16384);
  P.carVx -= P.carVx / 4;
  if (P.carC > 1280) P.carC = 1280;
  if (P.carC < -1280) P.carC = -1280;

  P.pos += P.speed;
  P.distRows += (P.pos >> 12) - oldRow;
  computeRoad();
  updateRivals();

  if (running) {
    int8_t pxP = leftPx(P.carC);
    for (uint8_t i = 0; i < P.nRiv; i++) {
      Rival& r = P.rv[i];
      int32_t d = (r.pos - (int32_t)P.pos) >> 12;
      if (r.ahead && d <= -3) {
        r.ahead = false;
        P.overtakes++;
        P.bonus += 100;
        if (!sound::busy()) sound::sfx(FX_OVER);
      } else if (!r.ahead && d > 3) {
        r.ahead = true;
      }
      if (P.bumpCd == 0 && d >= -2 && d <= 2) {
        int32_t ci = CAR_TOP + 1 - d;
        if (ci < 0) ci = 0;
        if (ci > 11) ci = 11;
        int8_t pxR = leftPx(P.roadOff[ci] + r.lat);
        if (ab(pxP - pxR) <= 1) bump(r, d, pxP, pxR);
      }
    }
    if (P.goMs) P.goMs = P.goMs > FRAME_MS ? P.goMs - FRAME_MS : 0;
    if (P.hudMs < 3000) P.hudMs += FRAME_MS;

    if (P.nextCp <= CP_PER_RACE && (P.pos >> 12) >= (uint32_t)P.nextCp * P.cpEvery) {
      uint8_t k = P.nextCp++;
      if (k == CP_PER_RACE) {
        uint8_t rk = P.place = rankNow();
        P.bonus += pgm_read_word(&POS_BONUS[rk > 7 ? 6 : rk - 1]) + P.timeMs / 100;
        setScore();
        /* A race must be placed in: on the podium in races 1 and 2, first in the last (until
           2026-11-22 any place went on, and a bot that never brakes won the round). */
        if (rk > (P.race == 2 ? 1 : QUALIFY_PLACE)) {
          sound::sfx(FX_DNQ);
          P.phase = P_DNQ;
          P.phaseMs = 0;
          draw();
          return GAME_ON;
        }
        if (P.race == 2) {
          draw();
          return GAME_WIN;
        }
        sound::music(TUNE_FINISH);
        P.phase = P_FINISH;
        P.phaseMs = 0;
      } else {
        P.timeMs += P.addMs;
        P.hudMs = 0;
        P.lapShow = (k % 4 == 0);
        if (k == 8) sound::music(TUNE_FINAL);
        else sound::sfx(FX_CHECK);
      }
    }
    if (P.phase == P_RUN) {
      P.timeMs -= FRAME_MS;
      if (P.timeMs <= 0) {
        P.timeMs = 0;
        P.phase = P_OUT;
        P.phaseMs = 0;
      }
    }
  } else {  // P_FINISH
    P.phaseMs += FRAME_MS;
    if (P.phaseMs >= 2800) {
      P.race++;
      setupRace();
    }
  }
  setScore();
  draw();
  return GAME_ON;
}

/* ---- test accessors ---- */
int testPhase() { return P.phase; }
int testRace() { return P.race; }
int testSpeed() { return P.speed; }
int testTop() { return P.top; }
int testLat() { return P.carC; }
int testCarPx() { return leftPx(P.carC); }
int32_t testTimeMs() { return P.timeMs; }
int testLap() { return (P.nextCp - 1) / 4 + 1; }
int testNextCp() { return P.nextCp; }
int testRow() { return (int)(P.pos >> 12); }
int testLapRows() { return P.lapRows; }
int testCpEvery() { return P.cpEvery; }
int testRoadCx(int row) { return (1536 + P.roadOff[row]) >> 8; }
int testRoadW(int row) { return P.roadW[row]; }
bool testOffRoad() { return ab(P.carC) > P.roadW[REF_ROW] * 128; }
int testRivals() { return P.nRiv; }
int testRank() { return rankNow(); }
int testBumps() { return P.bumps; }
int testOvertakes() { return P.overtakes; }
int testRivalD(int i) { return (int)((P.rv[i].pos - (int32_t)P.pos) >> 12); }
int testRivalPx(int i) {
  int32_t d = (P.rv[i].pos - (int32_t)P.pos) >> 12;
  int32_t ci = CAR_TOP + 1 - d;
  if (ci < 0) ci = 0;
  if (ci > 11) ci = 11;
  return leftPx(P.roadOff[ci] + P.rv[i].lat);
}
int testRivalSpeed(int i) { return P.rv[i].spd; }
void testSetSpeed(int s) { P.speed = (int16_t)s; }
void testSetTime(int32_t ms) { P.timeMs = ms; }
void testSetLat(int l) { P.carC = (int16_t)l; }
void testSetRow(int row) { P.pos = (uint32_t)row << 12; computeRoad(); }
void testPlaceRival(int i, int dRows, int lat, int spd) {
  P.rv[i].pos = (int32_t)P.pos + (int32_t)dRows * 4096;  // (a shift of a negative is undefined)
  P.rv[i].lat = P.rv[i].tgt = (int16_t)lat;
  P.rv[i].spd = (int16_t)spd;
  P.rv[i].top = (int16_t)spd;
  P.rv[i].timer = 255;
  P.rv[i].ahead = dRows > 0;
}
void testParkRivals() {
  for (uint8_t i = 0; i < P.nRiv; i++) { P.rv[i].pos = (int32_t)P.pos + (80L << 12); P.rv[i].top = 100; P.rv[i].spd = 100; }
}

}  // namespace rally

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "RALLY";
static const char LABEL[] PROGMEM = "SCORE ";
/* Rally: the road narrowing away, a rival ahead, your car below */
static const uint16_t ICON[12] PROGMEM = {
  0x060, 0x060, 0x090, 0x090, 0x108, 0x168,
  0x168, 0x204, 0x204, 0x462, 0x462, 0x000
};

extern const GameDef GAME_RALLY = {rally::reset, rally::frame, NAME, LABEL, ICON,
                                   rally::TUNE_INTRO, rally::TUNE_LOSE, rally::TUNE_WIN, 0};
