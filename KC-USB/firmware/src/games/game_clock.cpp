/*
 * CLOCK — the time of day, set by hand (group 4, 2026-11-13). A tool card:
 * scoreless and patient, a UI over wall.h (the wall clock, kept in RAM and
 * running through sleep) and timers.h (its "time at wake" switch). The board
 * may sleep as usual; the scheduler wakes it to ring.
 *
 *  VIEW   The time as HH over MM (ring::drawTime's places: the 3x5 digits at
 *         x 2 and 7, rows 0-4 and 6-10) at BR_HIGH, 24 h, two digits (07:05).
 *         Row 11: the seconds, a pixel to each 5 s (the bar fills from the
 *         left: 1 pixel at :00, all 12 at :55), BR_LOW. The clock not set
 *         (power-on, or the cell came out): two dashes over two dashes,
 *         blinking slowly (1 Hz), and a hint scrolls once, "A: SET THE CLOCK".
 *         A           SET.
 *         B (tap)     the date scrolls once ("FRI 13 NOV 2026"), then the time
 *                     again. With no clock set, the hint again.
 *         Up (held)   MM over SS for as long as it is held (to read the clock
 *                     against a phone to the second: the drift).
 *         Down (tap)  the "time at wake" switch (TS_SHOW_AT_WAKE): "AT WAKE ON"
 *                     or "AT WAKE OFF" scrolls. Saved at the press.
 *         Left (tap)  the clock's details scroll once:
 *                     "LSI 32768.0HZ TRIM +0.0PPM".
 *  SET    Five fields in turn: hour, minute, day, month, year, the current one
 *         blinking (3 Hz, BR_HIGH and off), the others steady at BR_LOW. The
 *         picture says which: hour and minute are HH over MM, day and month are
 *         DD over MO (the day above), the year is 20 over YY; and row 11 has a
 *         pip for each of the five (the current one BR_HIGH, the rest BR_LOW).
 *         Left alone for 1.5 s on a field, its name scrolls once (HOUR, MIN,
 *         DAY, MONTH, YEAR); any press ends the scroll and acts.
 *         Up / Down   change the field, repeating when held, wrapping.
 *         Left / Right  the previous / next field (wrapping).
 *         A (tap)     done: timers::setClock() with the seconds at 0 *when A is
 *                     let go* (A acts on its release, so the exit gesture never
 *                     sets anything: about 60-100 ms after the press), a chime,
 *                     back to VIEW.
 *         B (tap)     cancel: VIEW, nothing changed.
 *         The first values are the clock's own time, or the build date at 12:00
 *         when it is not set. The day is clamped to the month's length when the
 *         month or the year changes.
 *
 * B and A act on their release, neither if the other came down while it was
 * (the B + A exit gesture changes nothing); a button held at the card's
 * opening counts only once lifted (toolin.h).
 *
 * Levels: the digits BR_HIGH (the steady fields in SET BR_LOW), the seconds bar,
 * the pips and the dashes BR_LOW / BR_HIGH, the scrolls BR_HIGH. Nothing at BR_MAX.
 *
 * Sound: a tick per step, a blip per field move, a chime for done and for the
 * switch, a low buzz never (nothing here is refused).
 *
 * No score. RAM: the Pool only.
 */
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "ring.h"
#include "sound.h"
#include "text.h"
#include "timers.h"
#include "toolin.h"
#include "wall.h"

namespace clockcard {

#define BLINK_HALF 8     // SET's blink: 16 frames a cycle, 3 Hz
#define SLOW_HALF 25     // the unset clock's dashes: 1 Hz
#define NAME_SETTLE 75   // frames left alone on a field before its name scrolls

enum Mode : uint8_t { M_VIEW, M_SET };
enum Field : uint8_t { F_HOUR, F_MIN, F_DAY, F_MONTH, F_YEAR, F_N };

const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(60), GAP(8), NT(E6, 1), NT(G6, 1), NT(C7, 2), NT(E7, 1), NT(C7, 1), NT(G6, 4), TUNE_END};

struct Pool {
  uint8_t mode, field;
  uint8_t hour, minute, day, month;
  uint16_t year;  // 2000..2099
  uint8_t blink, slow, idle;
  ToolIn t;
  Say s;
};
GAME_POOL(Pool);

/* A clock face: a ring, the hands at 12 and 3. */
const uint16_t ICON[12] PROGMEM = {
  0x1F8, 0x204, 0x462, 0x861, 0x861, 0x9E1,
  0x9E1, 0x801, 0x402, 0x204, 0x1F8, 0x000
};

static const char DAYS[] PROGMEM = "MONTUEWEDTHUFRISATSUN";
static const char MONTHS[] PROGMEM = "JANFEBMARAPRMAYJUNJULAUGSEPOCTNOVDEC";

static void word3(const char* tbl, uint8_t i) {
  uint8_t n = (uint8_t)strlen(P.s.msg);
  for (uint8_t k = 0; k < 3; k++) n = Say::putc_(P.s.msg, n, (char)pgm_read_byte(tbl + 3 * i + k));
}

/* The build date's fields, "Nov 13 2026" (a hint of when this firmware was made). */
static void buildDate() {
  const char* d = __DATE__;
  P.month = 1;
  for (uint8_t i = 0; i < 12; i++) {
    const char* m = MONTHS + 3 * i;
    if (d[0] == (char)pgm_read_byte(m) && d[1] == (char)(pgm_read_byte(m + 1) + 32) &&
        d[2] == (char)(pgm_read_byte(m + 2) + 32)) {  // __DATE__ is "Nov 13 2026"
      P.month = (uint8_t)(i + 1);
    }
  }
  P.day = (uint8_t)((d[4] == ' ' ? 0 : (d[4] - '0') * 10) + (d[5] - '0'));
  P.year = (uint16_t)((d[7] - '0') * 1000 + (d[8] - '0') * 100 + (d[9] - '0') * 10 + (d[10] - '0'));
  if (P.year < 2000 || P.year > 2099) P.year = 2026;
  P.hour = 12;
  P.minute = 0;
}

static const char HINT[] PROGMEM = "A: SET THE CLOCK";
static const char W_ON[] PROGMEM = "AT WAKE ON";
static const char W_OFF[] PROGMEM = "AT WAKE OFF";
static const char N_HOUR[] PROGMEM = "HOUR";
static const char N_MIN[] PROGMEM = "MIN";
static const char N_DAY[] PROGMEM = "DAY";
static const char N_MONTH[] PROGMEM = "MONTH";
static const char N_YEAR[] PROGMEM = "YEAR";
static const char* const NAMES[F_N] PROGMEM = {N_HOUR, N_MIN, N_DAY, N_MONTH, N_YEAR};

/* The card's way out (engine::onLeave): the switch is saved at its press;
   this writes anything left (only if it differs). */
static void leave() { timers::save(); }

void reset() {
  memset(&P, 0, sizeof(P));
  engine::onLeave = leave;
  P.t.open();
  P.mode = M_VIEW;
  if (!wall::isSet()) P.s.say(HINT);
}

/* ---- VIEW ---- */

static void fmtDate(const wall::Date& d) {  // "FRI 13 NOV 2026"
  P.s.msg[0] = 0;
  word3(DAYS, d.weekday);
  uint8_t n = Say::putc_(P.s.msg, 3, ' ');
  n = Say::putn(P.s.msg, n, d.day);
  n = Say::putc_(P.s.msg, n, ' ');
  word3(MONTHS, (uint8_t)(d.month - 1));
  n = Say::putc_(P.s.msg, (uint8_t)strlen(P.s.msg), ' ');
  Say::putn(P.s.msg, n, d.year);
}

static void fmtDetails() {  // "LSI 32768.0HZ TRIM +0.0PPM"
  static const char A[] PROGMEM = "LSI ";
  static const char B[] PROGMEM = "HZ TRIM ";
  static const char C[] PROGMEM = "PPM";
  uint32_t tenths = (wall::lsiMhz() + 50) / 100;
  int16_t tr = wall::trim();
  uint16_t at = (uint16_t)(tr < 0 ? -tr : tr);
  P.s.msg[0] = 0;
  uint8_t n = Say::puts_(P.s.msg, 0, A);
  n = Say::putn(P.s.msg, n, tenths / 10);
  n = Say::putc_(P.s.msg, n, '.');
  n = Say::putn(P.s.msg, n, tenths % 10);
  n = Say::puts_(P.s.msg, n, B);
  n = Say::putc_(P.s.msg, n, tr < 0 ? '-' : '+');
  n = Say::putn(P.s.msg, n, at / 10);
  n = Say::putc_(P.s.msg, n, '.');
  n = Say::putn(P.s.msg, n, at % 10);
  Say::puts_(P.s.msg, n, C);
}

static void startSet() {
  wall::Date d;
  if (wall::isSet()) {
    wall::split(wall::now(), d);
    P.hour = d.hour;
    P.minute = d.minute;
    P.day = d.day;
    P.month = d.month;
    P.year = d.year;
  } else {
    buildDate();
  }
  P.mode = M_SET;
  P.field = F_HOUR;
  P.blink = P.idle = 0;
  P.s.stop();
  sound::tone(2400, 20);
}

static void view() {
  ToolIn& t = P.t;
  if (P.s.on && t.pr) P.s.stop();  // a press ends the scroll and acts
  if (P.s.step()) return;
  if (t.aTap) {
    startSet();
    return;
  }
  if (t.bTap) {
    if (wall::isSet()) {
      wall::Date d;
      wall::split(wall::now(), d);
      fmtDate(d);
      P.s.sayRam();
    } else {
      P.s.say(HINT);
    }
    return;
  }
  if (t.pr & BTN_DOWN) {
    timers::Settings s = timers::settings();
    s.flags ^= TS_SHOW_AT_WAKE;
    timers::setSettings(s);
    timers::save();
    P.s.say((s.flags & TS_SHOW_AT_WAKE) ? W_ON : W_OFF);
    sound::sfx(FX_TOOL_DONE);
    return;
  }
  if (t.pr & BTN_LEFT) {
    fmtDetails();
    P.s.sayRam();
    return;
  }
  gfx::clear();
  if (!wall::isSet()) {
    P.slow = (uint8_t)((P.slow + 1) % (2 * SLOW_HALF));
    if (P.slow < SLOW_HALF) toolDashes(BR_HIGH);
    return;
  }
  wall::Date d;
  wall::split(wall::now(), d);
  if (t.phys & BTN_UP) {
    toolNums(d.minute, d.second, BR_HIGH, BR_HIGH);
  } else {
    toolNums(d.hour, d.minute, BR_HIGH, BR_HIGH);
    gfx::hline(0, (int8_t)(d.second / 5), 11, BR_LOW);
  }
}

/* ---- SET ---- */

static void step(int8_t dir) {
  switch (P.field) {
    case F_HOUR: P.hour = (uint8_t)((P.hour + 24 + dir) % 24); break;
    case F_MIN: P.minute = (uint8_t)((P.minute + 60 + dir) % 60); break;
    case F_DAY: {
      uint8_t n = wall::daysInMonth(P.year, P.month);
      P.day = (uint8_t)((P.day - 1 + n + dir) % n + 1);
      break;
    }
    case F_MONTH: P.month = (uint8_t)((P.month - 1 + 12 + dir) % 12 + 1); break;
    default: P.year = (uint16_t)(2000 + (P.year - 2000 + 100 + dir) % 100); break;
  }
  uint8_t n = wall::daysInMonth(P.year, P.month);
  if (P.day > n) P.day = n;  // the month or the year changed under it
  sound::tone(3200, 6);
}

static void moveField(int8_t dir) {
  P.field = (uint8_t)((P.field + F_N + dir) % F_N);
  sound::tone(2400, 20);
}

static void done() {
  wall::Date d = {P.year, P.month, P.day, P.hour, P.minute, 0, 0};
  timers::setClock(wall::join(d));
  sound::sfx(FX_TOOL_DONE);
  P.mode = M_VIEW;
  P.s.stop();
}

static void setMode() {
  ToolIn& t = P.t;
  if (t.pr) {
    P.s.stop();
    P.idle = 0;
  }
  if (t.aTap) {
    done();
    return;
  }
  if (t.bTap) {
    P.mode = M_VIEW;
    P.s.stop();
    return;
  }
  bool changed = false;
  if (t.rep & BTN_UP) {
    step(1);
    changed = true;
  }
  if (t.rep & BTN_DOWN) {
    step(-1);
    changed = true;
  }
  if (t.pr & BTN_RIGHT) {
    moveField(1);
    changed = true;
  }
  if (t.pr & BTN_LEFT) {
    moveField(-1);
    changed = true;
  }
  if (changed) P.blink = P.idle = 0;
  if (P.s.step()) return;
  if (!P.s.on && ++P.idle == NAME_SETTLE) {  // left alone: the field's name
    P.s.say((const char*)pgm_read_ptr(&NAMES[P.field]));
    return;
  }
  if (P.idle > NAME_SETTLE) P.idle = NAME_SETTLE + 1;
  P.blink = (uint8_t)((P.blink + 1) % (2 * BLINK_HALF));
  bool on = P.blink < BLINK_HALF;
  uint8_t lv[F_N];
  for (uint8_t i = 0; i < F_N; i++) lv[i] = (i == P.field) ? (on ? BR_HIGH : 0) : BR_LOW;
  gfx::clear();
  if (P.field <= F_MIN) toolNums(P.hour, P.minute, lv[F_HOUR], lv[F_MIN]);
  else if (P.field <= F_MONTH) toolNums(P.day, P.month, lv[F_DAY], lv[F_MONTH]);
  else toolNums(20, (uint8_t)(P.year - 2000), BR_LOW, lv[F_YEAR]);
  for (uint8_t i = 0; i < F_N; i++) gfx::px((int8_t)(1 + 2 * i), 11, i == P.field ? BR_HIGH : BR_LOW);
}

uint8_t frame() {
  P.t.read();
  if (P.mode == M_VIEW) view();
  else setMode();
  return GAME_ON;
}

/* For the tests. */
uint8_t testMode() { return P.mode; }
uint8_t testField() { return P.field; }
bool testSaying() { return P.s.on; }
const char* testMsg() { return P.s.msg; }

}  // namespace clockcard

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "CLOCK";
static const char LABEL[] PROGMEM = "SCORE ";

extern const GameDef GAME_CLOCK = {clockcard::reset, clockcard::frame, NAME, LABEL, clockcard::ICON,
                                   clockcard::TUNE_INTRO, NULL, NULL, GF_SCORELESS | GF_PATIENT | GF_TOOL, 0};
