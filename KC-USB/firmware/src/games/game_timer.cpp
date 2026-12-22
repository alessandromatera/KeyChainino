/*
 * TIMER — a countdown that rings (group 4, 2026-11-13), and a stopwatch
 * (B goes from one to the other: 2026-12-22). A tool card:
 * scoreless and patient, a UI over timers.h's timer, whose state lives there
 * (not in the pool): it keeps running when the card is closed, in the other
 * cards and asleep, and rings by itself. The card reads that state every
 * frame, so it shows the truth whenever it is opened or comes back from a ring.
 * The board may sleep as usual; the scheduler wakes it to ring.
 *
 *  SET      (no timer running) The length as MM over SS (ring::drawTime's
 *           places) at BR_HIGH, from the settings' last length (5:00 the first
 *           time). Range 0:10 .. 99:50 (it stops at the ends).
 *           Up / Down     plus / minus 1 minute, repeating when held.
 *           Left / Right  minus / plus 10 seconds, repeating when held.
 *           A (tap)       start: timers::timerStart(), the length is kept in
 *                         the settings (timerS, written to flash at once), a
 *                         chime.
 *  RUNNING  The time left as MM over SS at BR_HIGH, rounded up to the second
 *           (0:01 is the last second before it rings); row 11 a bar shrinking
 *           with the time left (BR_LOW, a pixel to each twelfth of the length).
 *           A (tap)       stop it (a short falling sweep), back to SET on the
 *                         length it had.
 *           Rung and unanswered, waiting to ring again (timerRunning() with 0 left):
 *           00 over 00 blinking (2 Hz); A stops it.
 *  B (tap)       the stopwatch, and back: "STOPWATCH" / "TIMER" scrolls once, any
 *                press ends it and acts. Both can run at the same time.
 *
 *  STOPWATCH  MM over SS at BR_HIGH, up to 99:59 (it stops there). Row 11: one
 *           pixel at the tenth of a second (columns 1 to 10), so it runs along
 *           the row and stands still when the watch does.
 *           A (tap)       start, stop, go on: counted from the press, not from
 *                         the release that acts.
 *           Down          stopped: back to 00:00 (a falling sweep).
 *           Up (held)     SS over the hundredths.
 *           Its state is in timers.h too: it counts on in the other cards and
 *           asleep, and the card opens on it while it runs (unless a timer does).
 *           Running, the board stays awake for WATCH_LIT_MS after the last press,
 *           then sleeps as usual, the watch counting.
 *  A ring while the card is open: the engine freezes the card under the ring
 *  and carries on after it; the card just draws the state it reads then.
 *
 * A acts on its release and not if B came down while it was (the B + A exit
 * gesture changes nothing); so does B. A button held at the card's
 * opening counts only once lifted (toolin.h).
 *
 * Levels: the digits BR_HIGH, the bar BR_LOW. Nothing at BR_MAX.
 *
 * Sound: a tick per step, a chime on start, a falling sweep on stop; the
 * stopwatch a high blip on start, a lower one on stop.
 *
 * No score. RAM: the Pool only.
 */
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "ring.h"
#include "sound.h"
#include "timers.h"
#include "toolin.h"

namespace timercard {

#define LEN_MIN 10      // s
#define LEN_MAX 5990    // 99:50
#define LEN_FIRST 300   // the first time: 5:00
#define BLINK_HALF 12   // the unanswered ring's 00:00: 2 Hz
#define WATCH_LIT_MS (10UL * 60 * 1000)  // the stopwatch running: awake this long after the last press

const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(60), GAP(8), NT(C7, 1), NT(C7, 1), NT(G6, 1), NT(C7, 2), NT(E7, 4), TUNE_END};

struct Pool {
  uint16_t len;  // s: the length SET shows
  uint8_t blink;
  bool watch;      // the stopwatch's face
  uint16_t aMs;    // since A went down
  uint32_t quiet;  // since the last press
  ToolIn t;
  Say s;
};
GAME_POOL(Pool);

/* An hourglass: the bars, a little sand above, a heap below. */
const uint16_t ICON[12] PROGMEM = {
  0x7FE, 0x204, 0x168, 0x090, 0x060, 0x060,
  0x090, 0x108, 0x264, 0x4F2, 0x7FE, 0x000
};

static const char W_TIMER[] PROGMEM = "TIMER";
static const char W_WATCH[] PROGMEM = "STOPWATCH";

static uint16_t lastLen() {
  uint16_t s = timers::settings().timerS;
  if (s < LEN_MIN || s > LEN_MAX) s = LEN_FIRST;
  return s;
}

void reset() {
  memset(&P, 0, sizeof(P));
  P.t.open();
  P.len = lastLen();
  P.watch = timers::watchRunning() && !timers::timerRunning();
}

static void bump(int16_t by) {
  int32_t n = (int32_t)P.len + by;
  if (n < LEN_MIN) n = LEN_MIN;
  if (n > LEN_MAX) n = LEN_MAX;
  if (n != P.len) {
    P.len = (uint16_t)n;
    sound::tone(3200, 6);
  }
}

static uint8_t watchFrame() {
  ToolIn& t = P.t;
  if (t.aTap) {
    timers::watchGo(P.aMs);
    sound::tone(timers::watchRunning() ? 3200 : 1800, 40);
  } else if ((t.pr & BTN_DOWN) && !timers::watchRunning() && timers::watchMs()) {
    timers::watchReset();
    sound::sfx(FX_TOOL_DOWN);
  }
  uint32_t ms = timers::watchMs();
  uint16_t secs = (uint16_t)(ms / 1000), cs = (uint16_t)(ms % 1000 / 10);
  if (t.phys & BTN_UP) toolNums((uint8_t)(secs % 60), (uint8_t)cs, BR_HIGH, BR_HIGH);
  else toolNums((uint8_t)(secs / 60), (uint8_t)(secs % 60), BR_HIGH, BR_HIGH);
  gfx::px((int8_t)(1 + cs / 10), 11, BR_HIGH);
  return GAME_ON;
}

uint8_t frame() {
  ToolIn& t = P.t;
  t.read();
  if (t.pr & BTN_A) P.aMs = 0;
  else if (P.aMs < 60000) P.aMs = (uint16_t)(P.aMs + FRAME_MS);
  if (t.phys | t.pr) P.quiet = 0;
  else P.quiet += FRAME_MS;
  if (P.s.on && t.pr) P.s.stop();
  if (t.bTap) {
    P.watch = !P.watch;
    P.s.say(P.watch ? W_WATCH : W_TIMER);
    sound::tone(2400, 20);
  }
  engine::keepAwake = P.watch && P.quiet < WATCH_LIT_MS && timers::watchRunning();
  if (P.s.step()) return GAME_ON;
  gfx::clear();
  if (P.watch) return watchFrame();
  if (!timers::timerRunning()) {
    if (t.rep & BTN_UP) bump(60);
    if (t.rep & BTN_DOWN) bump(-60);
    if (t.rep & BTN_RIGHT) bump(10);
    if (t.rep & BTN_LEFT) bump(-10);
    if (t.aTap) {
      timers::Settings s = timers::settings();
      s.timerS = P.len;
      timers::setSettings(s);
      timers::save();
      timers::timerStart((uint32_t)P.len * 1000);
      sound::sfx(FX_TOOL_DONE);
    } else {
      toolNums((uint8_t)(P.len / 60), (uint8_t)(P.len % 60), BR_HIGH, BR_HIGH);
      return GAME_ON;
    }
  } else if (t.aTap) {
    timers::timerStop();
    P.len = lastLen();
    sound::sfx(FX_TOOL_DOWN);
    toolNums((uint8_t)(P.len / 60), (uint8_t)(P.len % 60), BR_HIGH, BR_HIGH);
    return GAME_ON;
  }
  /* RUNNING (a start this frame included) */
  uint32_t left = timers::timerLeftMs();
  if (left == 0) {  // rung, unanswered, waiting to ring again
    P.blink = (uint8_t)((P.blink + 1) % (2 * BLINK_HALF));
    if (P.blink < BLINK_HALF) toolNums(0, 0, BR_HIGH, BR_HIGH);
    return GAME_ON;
  }
  uint32_t secs = (left + 999) / 1000;
  if (secs > 5999) secs = 5999;
  toolNums((uint8_t)(secs / 60), (uint8_t)(secs % 60), BR_HIGH, BR_HIGH);
  uint32_t total = (uint32_t)lastLen() * 1000;
  if (total < left) total = left;
  uint8_t n = (uint8_t)((left * MATRIX_W + total - 1) / total);  // 1..12
  if (n) gfx::hline(0, (int8_t)(n - 1), 11, BR_LOW);
  return GAME_ON;
}

/* For the tests. */
uint16_t testLen() { return P.len; }
bool testWatch() { return P.watch; }
bool testSaying() { return P.s.on; }

}  // namespace timercard

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "TIMER";
static const char LABEL[] PROGMEM = "SCORE ";

extern const GameDef GAME_TIMER = {timercard::reset, timercard::frame, NAME, LABEL, timercard::ICON,
                                   timercard::TUNE_INTRO, NULL, NULL, GF_SCORELESS | GF_PATIENT | GF_TOOL, 0};
