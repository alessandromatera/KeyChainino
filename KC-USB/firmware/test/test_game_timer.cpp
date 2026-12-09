/*
 * test_game_timer.cpp — TIMER: the length (MM over SS, +-1 min and +-10 s,
 * its limits), start, the countdown (rounded up) and its shrinking bar,
 * stop, the length remembered, the unanswered ring's blinking 00:00, and the
 * exit gesture that must change nothing.
 */
#include "time_cards.h"

namespace timercard {
uint16_t testLen();
}

static const GameDef& tm() { return gameNamed("TIMER"); }
static void press(uint8_t b, uint32_t holdMs = 60, uint32_t afterMs = 40) { tap(tm(), b, holdMs, afterMs); }
static void frames(uint32_t n) { run(tm(), n * FRAME_MS); }

static void open() {
  start(tm());
  frames(3);
}
static bool shows(uint8_t m, uint8_t s) { return tcTopSame(tcNow(), tcNums(m, s, BR_HIGH, BR_HIGH)); }

KC_TEST(timer_set_length_and_start) {
  open();
  CHECK(!timers::timerRunning() && shows(5, 0), "5:00 the first time");
  press(BTN_RIGHT);
  CHECK(shows(5, 10) && timercard::testLen() == 310, "Right +10 s");
  press(BTN_UP);
  CHECK(shows(6, 10), "Up +1 min");
  press(BTN_DOWN);
  press(BTN_DOWN);
  CHECK(shows(4, 10), "Down -1 min twice");
  press(BTN_LEFT);
  CHECK(shows(4, 0), "Left -10 s");
  CHECK(!timers::timerRunning(), "nothing started yet");
  press(BTN_A);
  CHECK(timers::timerRunning(), "A starts it");
  uint32_t left = timers::timerLeftMs();
  CHECK(left > 239000 && left <= 240000, "240 s (%u ms)", left);
  CHECK(timers::settings().timerS == 240, "the length is kept in the settings (%u)", timers::settings().timerS);
  timers::Settings s = {};
  CHECK(save::loadItem(ITEM_TIME, &s, sizeof(s)) == sizeof(s) && s.timerS == 240, "and in flash");
}

KC_TEST(timer_repeats_when_held) {
  open();
  thumb = BTN_UP;
  run(tm(), 300 + 3 * 120 + 40);
  thumb = 0;
  CHECK(timercard::testLen() >= 300 + 3 * 60 && timercard::testLen() <= 300 + 5 * 60, "held Up: minutes repeat (%u s)",
        timercard::testLen());
  thumb = BTN_LEFT;
  run(tm(), 300 + 3 * 120 + 40);
  thumb = 0;
  CHECK(timercard::testLen() <= 300 + 5 * 60 - 30, "held Left: tens of seconds repeat (%u s)", timercard::testLen());
}

KC_TEST(timer_limits) {
  start(tm());
  timers::Settings s = timers::settings();
  s.timerS = 10;
  timers::setSettings(s);
  tm().reset();
  frames(3);
  CHECK(shows(0, 10), "0:10");
  press(BTN_LEFT);
  press(BTN_DOWN);
  CHECK(shows(0, 10), "can't go under 0:10");
  s.timerS = 5990;
  timers::setSettings(s);
  tm().reset();
  frames(3);
  CHECK(shows(99, 50), "99:50");
  press(BTN_UP);
  press(BTN_RIGHT);
  CHECK(shows(99, 50), "can't go over 99:50");
  press(BTN_DOWN);
  CHECK(shows(98, 50), "Down: 98:50");
  s.timerS = 10;
  timers::setSettings(s);
  tm().reset();
  frames(3);
  press(BTN_UP);
  CHECK(shows(1, 10), "from 0:10 Up: 1:10");
}

KC_TEST(timer_counts_down_rounded_up_with_a_bar) {
  open();
  press(BTN_A);  // 5:00
  run(tm(), 20);
  CHECK(shows(5, 0) || shows(4, 59), "5:00 at the start");
  TcPic p = tcNow();
  CHECK(p.count(BR_LOW, 11, 11) == 12 && p.count(BR_MAX) == 0, "a full bar at the start (%d)", p.count(BR_LOW, 11, 11));
  run(tm(), 30000);
  p = tcNow();
  CHECK(tcTopSame(p, tcNums(4, 30, BR_HIGH, BR_HIGH)) || tcTopSame(p, tcNums(4, 29, BR_HIGH, BR_HIGH)), "about 4:30");
  int n = p.count(BR_LOW, 11, 11);
  CHECK(n == 11, "the bar shrank by a twelfth to 11 pixels (%d)", n);
  CHECK(p.at(0, 11) == BR_LOW && p.at(11, 11) == 0, "it shrinks from the right");
  run(tm(), 100000);
  p = tcNow();
  CHECK(p.count(BR_LOW, 11, 11) == 7, "after 130 s: 170 s left of 300 = 7 pixels (%d)", p.count(BR_LOW, 11, 11));
  /* the last second shows 0:01 */
  uint32_t left = timers::timerLeftMs();
  run(tm(), left - 500);
  CHECK(shows(0, 1), "0:01 half a second before it rings (left %u)", timers::timerLeftMs());
  p = tcNow();
  CHECK(p.count(BR_LOW, 11, 11) == 1, "one pixel of bar");
}

KC_TEST(timer_a_stops_and_the_length_stays) {
  open();
  press(BTN_UP);
  press(BTN_A);
  CHECK(timers::timerRunning(), "running");
  run(tm(), 5000);
  press(BTN_A);
  CHECK(!timers::timerRunning(), "A stops it");
  frames(2);
  CHECK(shows(6, 0), "back to SET on its length");
  /* reopened later: the same length */
  start(tm());
  timers::Settings s = {};
  CHECK(save::loadItem(ITEM_TIME, &s, sizeof(s)) == 0 || s.timerS == 0, "(boot() clears the flash)");
  start(tm());
  press(BTN_UP);
  press(BTN_A);
  timers::timerStop();
  tm().reset();
  frames(3);
  CHECK(shows(6, 0), "the card opens on the last length");
  /* running when opened: the card shows the countdown */
  timers::timerStart(90000);
  tm().reset();
  run(tm(), 40);
  CHECK(shows(1, 30) || shows(1, 29), "a timer started elsewhere shows at once");
}

KC_TEST(timer_unanswered_ring_blinks_00_00) {
  open();
  tcLong(300000);
  timers::timerStart(1000);
  run(tm(), 1100);
  timers::service();  // rings, nobody answers: it waits to ring again
  CHECK(timers::timerRunning() && timers::timerLeftMs() == 0, "waiting to ring again");
  int on = 0, off = 0;
  TcPic last;
  for (int i = 0; i < 60; i++) {
    run(tm(), FRAME_MS);
    TcPic p = tcNow();
    if (p.count(BR_HIGH)) {
      on++;
      last = p;
    } else {
      off++;
    }
    CHECK(p.count(BR_LOW, 11, 11) == 0, "no bar");
  }
  CHECK(on > 15 && off > 15, "blinking (%d, %d)", on, off);
  CHECK(tcTopSame(last, tcNums(0, 0, BR_HIGH, BR_HIGH)), "00 over 00");
  press(BTN_A);
  CHECK(!timers::timerRunning(), "A stops it");
}

KC_TEST(timer_exit_gesture_changes_nothing) {
  open();
  thumb = BTN_B;
  run(tm(), 60);
  thumb = BTN_B | BTN_A;
  run(tm(), 600);
  thumb = 0;
  run(tm(), 100);
  CHECK(!timers::timerRunning(), "B + A: not started");
  thumb = BTN_A;
  run(tm(), 60);
  thumb = BTN_A | BTN_B;
  run(tm(), 600);
  thumb = 0;
  run(tm(), 100);
  CHECK(!timers::timerRunning(), "A then B: not started");
  press(BTN_A);
  CHECK(timers::timerRunning(), "A alone starts it");
  thumb = BTN_B;
  run(tm(), 60);
  thumb = BTN_B | BTN_A;
  run(tm(), 600);
  thumb = 0;
  run(tm(), 100);
  CHECK(timers::timerRunning(), "running: B + A doesn't stop it");
  thumb = BTN_A;
  run(tm(), 60);
  thumb = BTN_A | BTN_B;
  run(tm(), 600);
  thumb = 0;
  run(tm(), 100);
  CHECK(timers::timerRunning(), "running: A then B doesn't stop it");
}

KC_TEST(timer_held_button_at_the_opening_is_lifted_first) {
  boot();
  thumb = BTN_A;
  host::buttonScript = [](uint32_t) { return thumb; };
  input::flush();
  gfx::clear();
  engine::claimPool(tm());
  tm().reset();
  run(tm(), 300);
  thumb = 0;
  run(tm(), 100);
  CHECK(!timers::timerRunning(), "the A that opened the card didn't start the timer");
}
