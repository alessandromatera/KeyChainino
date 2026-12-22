/*
 * ALARM — the alarm's time, its days and its switch (group 4, 2026-11-13). A tool
 * card: scoreless and patient, a UI over timers.h's alarm, whose settings live
 * there (kept in flash, they stay through a cell change; the alarm needs the
 * clock set). It rings by itself, in any card and asleep; this card only shows
 * and changes it. The board may sleep as usual; the scheduler wakes it to ring.
 *
 *  The alarm time as HH over MM (ring::drawTime's places, 24 h, two digits) at
 *  BR_HIGH; the chosen field (hour, minute, or the days: row 11) blinks (3 Hz,
 *  its light and off). Row 11: every day the whole row, Monday to Friday only its
 *  first 8 pixels; ON a solid bar at BR_HIGH, OFF a dotted one (every other
 *  pixel) at BR_LOW. While a snooze is pending, two pixels blink at the top right
 *  (column 11, rows 0-1).
 *  Left / Right  the field before, the one after (hour, minute, days). On the
 *                days, "EVERY DAY" or "MON TO FRI" scrolls.
 *  Up / Down     change it, repeating when held, wrapping; hours by 1, minutes
 *                by 1, and by 5 once the button has been held 1.5 s. The days:
 *                every day, or Monday to Friday (a press each, and it scrolls).
 *  A (tap)       on / off: "ALARM ON" / "ALARM OFF" scrolls, a chime / a tick. With
 *                the clock not set, switching on is refused: a low buzz and "SET THE
 *                CLOCK FIRST", still off.
 *  B (tap)       when it rings next scrolls ("IN 7H 23M", "IN 5M"), or "OFF"; "SET THE CLOCK"
 *                if it is on but the clock has been lost (the cell came out).
 *  Down (while snoozing)  the first press cancels the snooze (the alarm is
 *                switched off and on again: tomorrow's ring stays) and "SNOOZE OFF"
 *                scrolls; that press changes no digit. Later presses change the minute
 *                or hour as always.
 *  Every change goes through timers::setSettings() at once (it re-arms the
 *  alarm); timers::save() writes them to flash on leaving (engine::onLeave,
 *  also when the board sleeps), only if they differ from what is stored.
 *  A scroll is ended by any press, which then acts.
 *
 * A and B act on their release, neither if the other came down while it was
 * (the B + A exit gesture changes nothing); a button held at the card's
 * opening counts only once lifted (toolin.h).
 *
 * Levels: digits BR_HIGH, the on bar BR_HIGH, the off dots BR_LOW, the scrolls BR_HIGH.
 * Nothing at BR_MAX.
 *
 * Sound: a tick per step, a blip per field move, a chime for ON, a tick for OFF
 * and for a cancelled snooze, a low buzz for a refusal.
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

namespace alarmcard {

#define BLINK_HALF 8
#define FAST_MS 1500   // held this long: minutes go by 5
#define WEEK_PX 8      // row 11's length for Monday to Friday

const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(60), GAP(8), NT(G6, 1), NT(E7, 1), NT(G6, 1), NT(E7, 1), NT(G6, 1), NT(E7, 4), TUNE_END};

struct Pool {
  uint8_t field;  // 0 hour, 1 minute, 2 the days
  uint8_t blink;
  ToolIn t;
  Say s;
};
GAME_POOL(Pool);

/* A bell: the dome, the rim, the clapper. */
const uint16_t ICON[12] PROGMEM = {
  0x060, 0x090, 0x108, 0x108, 0x108, 0x204,
  0x204, 0x402, 0x7FE, 0x0F0, 0x000, 0x000
};

static const char W_ON[] PROGMEM = "ALARM ON";
static const char W_OFF[] PROGMEM = "ALARM OFF";
static const char W_FIRST[] PROGMEM = "SET THE CLOCK FIRST";
static const char W_CLOCK[] PROGMEM = "SET THE CLOCK";
static const char W_SNOOZE[] PROGMEM = "SNOOZE OFF";
static const char W_IN[] PROGMEM = "IN ";
static const char W_DAILY[] PROGMEM = "EVERY DAY";
static const char W_WEEK[] PROGMEM = "MON TO FRI";

/* The card's way out (engine::onLeave): writes the settings, if they differ from flash. */
static void leave() { timers::save(); }

void reset() {
  memset(&P, 0, sizeof(P));
  engine::onLeave = leave;
  P.t.open();
}

static void change(int8_t dir, uint8_t by) {
  timers::Settings s = timers::settings();
  if (P.field == 0) s.alarmHour = (uint8_t)((s.alarmHour + 24 + dir) % 24);
  else s.alarmMin = (uint8_t)((s.alarmMin + 60 + dir * by) % 60);
  timers::setSettings(s);
  P.blink = 0;
  sound::tone(3200, 6);
}

static void sayDays() { P.s.say((timers::settings().flags & TS_WEEKDAYS) ? W_WEEK : W_DAILY); }

static void changeDays() {
  timers::Settings s = timers::settings();
  s.flags ^= TS_WEEKDAYS;
  timers::setSettings(s);
  sound::tone(3200, 6);
  sayDays();
}

static void toggle() {
  timers::Settings s = timers::settings();
  if (!s.alarmOn && !wall::isSet()) {
    sound::sfx(FX_TOOL_BUZZ);
    P.s.say(W_FIRST);
    return;
  }
  s.alarmOn = s.alarmOn ? 0 : 1;
  timers::setSettings(s);
  P.s.say(s.alarmOn ? W_ON : W_OFF);
  if (s.alarmOn) sound::sfx(FX_TOOL_DONE);
  else sound::tone(1800, 40);
}

static void whenNext() {
  const timers::Settings& s = timers::settings();
  if (!s.alarmOn) {
    P.s.say(W_OFF + 6);  // "OFF"
    return;
  }
  uint32_t n = timers::alarmNext();
  if (!wall::isSet() || n == 0) {
    P.s.say(W_CLOCK);
    return;
  }
  uint32_t now = wall::now();
  uint32_t mins = n > now ? (n - now + 59) / 60 : 0;
  uint8_t k = Say::puts_(P.s.msg, 0, W_IN);
  if (mins >= 60) {
    k = Say::putn(P.s.msg, k, mins / 60);
    k = Say::putc_(P.s.msg, k, 'H');
    k = Say::putc_(P.s.msg, k, ' ');
  }
  k = Say::putn(P.s.msg, k, mins % 60);
  Say::putc_(P.s.msg, k, 'M');
  P.s.sayRam();
}

uint8_t frame() {
  ToolIn& t = P.t;
  t.read();
  if (P.s.on && t.pr) P.s.stop();
  if (t.pr & (BTN_LEFT | BTN_RIGHT)) {
    uint8_t to = P.field;
    if (t.pr & BTN_RIGHT) to = (uint8_t)(to < 2 ? to + 1 : 2);
    else if (to) to--;
    if (to != P.field) sound::tone(2400, 20);
    P.field = to;
    P.blink = 0;
    if (to == 2) sayDays();
  }
  if ((t.pr & BTN_DOWN) && timers::snoozing()) {  // this press ends the snooze, and is not a step
    timers::Settings s = timers::settings(), off = s;
    off.alarmOn = 0;
    timers::setSettings(off);
    timers::setSettings(s);
    P.s.say(W_SNOOZE);
    sound::tone(1800, 40);
  } else if (P.field == 2) {
    if (t.pr & (BTN_UP | BTN_DOWN)) changeDays();
  } else {
    uint8_t by = (P.field == 1 && (input::heldMs(BTN_UP) >= FAST_MS || input::heldMs(BTN_DOWN) >= FAST_MS)) ? 5 : 1;
    if (t.rep & BTN_UP) change(1, by);
    if (t.rep & BTN_DOWN) change(-1, by);
  }
  if (t.aTap) toggle();
  else if (t.bTap) whenNext();
  if (P.s.step()) return GAME_ON;
  gfx::clear();
  const timers::Settings& s = timers::settings();
  P.blink = (uint8_t)((P.blink + 1) % (2 * BLINK_HALF));
  bool on = P.blink < BLINK_HALF;
  toolNums(s.alarmHour, s.alarmMin, (P.field != 0 || on) ? BR_HIGH : 0, (P.field != 1 || on) ? BR_HIGH : 0);
  if (P.field != 2 || on) {
    uint8_t n = (s.flags & TS_WEEKDAYS) ? WEEK_PX : MATRIX_W;
    for (uint8_t x = 0; x < n; x = (uint8_t)(x + (s.alarmOn ? 1 : 2))) gfx::px((int8_t)x, 11, s.alarmOn ? BR_HIGH : BR_LOW);
  }
  if (timers::snoozing() && on) {
    gfx::px(11, 0, BR_HIGH);
    gfx::px(11, 1, BR_HIGH);
  }
  return GAME_ON;
}

/* For the tests. */
uint8_t testField() { return P.field; }
bool testSaying() { return P.s.on; }
const char* testMsg() { return P.s.msg; }

}  // namespace alarmcard

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "ALARM";
static const char LABEL[] PROGMEM = "SCORE ";

extern const GameDef GAME_ALARM = {alarmcard::reset, alarmcard::frame, NAME, LABEL, alarmcard::ICON,
                                   alarmcard::TUNE_INTRO, NULL, NULL, GF_SCORELESS | GF_PATIENT | GF_TOOL, 0};
