/*
 * test_game_clock.cpp — CLOCK: the time on the 3x5 digits with the seconds
 * on row 11, the unset clock's dashes and hint, SET (the five fields, the
 * clamp, A sets the clock, B cancels), the date, MM over SS held on Up, the
 * time-at-wake switch (saved), the clock's details, and the exit gesture that
 * must change nothing.
 */
#include <string>

#include "time_cards.h"

namespace clockcard {
uint8_t testMode();
uint8_t testField();
bool testSaying();
const char* testMsg();
}  // namespace clockcard

static const GameDef& ck() { return gameNamed("CLOCK"); }
static void press(uint8_t b, uint32_t holdMs = 60, uint32_t afterMs = 40) { tap(ck(), b, holdMs, afterMs); }
static void frames(uint32_t n) { run(ck(), n * FRAME_MS); }

static wall::Date nowDate() {
  wall::Date d;
  wall::split(wall::now(), d);
  return d;
}

/* The clock set to this moment, the card opened with the clock's own time. */
static void open(uint32_t t) {
  start(ck());
  if (t) {  // the card opens on a clock that is set
    timers::setClock(t);
    gfx::clear();
    ck().reset();
  }
  frames(3);
}

KC_TEST(clock_registered_as_the_first_tool) {
  CHECK(gameIndex("CLOCK") == gameIndex("BADGE") + 1, "CLOCK follows BADGE in the table");
  CHECK(gameIndex("TIMER") == gameIndex("CLOCK") + 1 && gameIndex("ALARM") == gameIndex("TIMER") + 1,
        "TIMER, ALARM in turn");
  CHECK(gameIndex("POMODORO") < 0, "no POMODORO (taken out 2026-11-13)");
  CHECK(engine::toolGame(0) == gameIndex("CLOCK") && engine::toolGame(1) == gameIndex("TIMER") &&
            engine::toolGame(2) == gameIndex("ALARM") && engine::toolGame(3) == gameIndex("MUSIC") &&
            engine::toolGame(4) == gameIndex("DRAW") && engine::toolGame(5) == gameIndex("BADGE") &&
            engine::toolGame(6) == gameIndex("DICE") && engine::toolGame(7) == gameIndex("LIFE"),
        "TOOLS: CLOCK, TIMER, ALARM, MUSIC, DRAW, BADGE, DICE, LIFE");
  CHECK(engine::numTools() == 8, "eight tools");
  uint8_t fl = GF_SCORELESS | GF_PATIENT | GF_TOOL;
  CHECK(ck().flags == fl && gameNamed("TIMER").flags == fl && gameNamed("ALARM").flags == fl,
        "scoreless, patient, a tool");
}

KC_TEST(clock_view_shows_time_and_seconds) {
  open(tcAt(2026, 11, 13, 7, 5, 17));
  frames(1);
  TcPic p = tcNow();
  /* 17 s: 17 / 5 = 3, so pixels 0..3 on row 11 at BR_LOW */
  CHECK(p.count(BR_LOW, 11, 11) == 4 && p.at(3, 11) == BR_LOW && p.at(4, 11) == 0, "seconds bar: %d pixels",
        p.count(BR_LOW, 11, 11));
  TcPic want = tcNums(7, 5, BR_HIGH, BR_HIGH);
  CHECK(tcTopSame(p, want), "07 over 05");
  CHECK(p.count(BR_MAX) == 0, "nothing at BR_MAX");
  host::deadlineMs += 100000;
  run(ck(), 40000);  // 17 + ~40 s: 57 s, a full bar
  p = tcNow();
  CHECK(p.count(BR_LOW, 11, 11) == 12, "57 s: all 12 pixels (%d)", p.count(BR_LOW, 11, 11));
}

KC_TEST(clock_unset_dashes_blink_and_hint) {
  open(0);
  CHECK(clockcard::testSaying() && strcmp(clockcard::testMsg(), "A: SET THE CLOCK") == 0, "the hint scrolls: '%s'",
        clockcard::testMsg());
  run(ck(), 12000);
  CHECK(!clockcard::testSaying(), "once, then it stops");
  int on = 0, off = 0;
  TcPic shown;
  for (int i = 0; i < 100; i++) {
    run(ck(), FRAME_MS);
    TcPic p = tcNow();
    if (p.count(BR_HIGH)) {
      on++;
      shown = p;
    } else {
      off++;
    }
  }
  CHECK(on > 30 && off > 30, "the dashes blink slowly (%d on, %d off)", on, off);
  CHECK(shown.count(BR_HIGH) == 12 && shown.at(2, 2) == BR_HIGH && shown.at(9, 8) == BR_HIGH && shown.at(2, 5) == 0,
        "two dashes over two dashes (%d)", shown.count(BR_HIGH));
  press(BTN_B);  // no clock: the hint again
  CHECK(clockcard::testSaying() && strcmp(clockcard::testMsg(), "A: SET THE CLOCK") == 0, "B: the hint again");
}

KC_TEST(clock_set_through_the_fields) {
  open(tcAt(2026, 1, 31, 10, 20, 0));
  press(BTN_A);
  CHECK(clockcard::testMode() == 1 && clockcard::testField() == 0, "A opens SET on the hour");
  for (int i = 0; i < 3; i++) press(BTN_DOWN);  // 10 -> 07
  press(BTN_RIGHT);
  CHECK(clockcard::testField() == 1, "Right: the minute");
  for (int i = 0; i < 15; i++) press(BTN_DOWN);  // 20 -> 05
  TcPic p = tcNow();
  CHECK(tcTopSame(p, tcNums(7, 5, BR_LOW, BR_HIGH)) || tcTopSame(p, tcNums(7, 5, BR_LOW, 0)),
        "the picture is the edit's: 07 steady dim, 05 blinking");
  press(BTN_RIGHT);  // day 31
  press(BTN_RIGHT);  // month
  CHECK(clockcard::testField() == 3, "the month");
  press(BTN_UP);  // Jan -> Feb: the 31st is clamped to the 28th
  frames(1);
  run(ck(), 20 * 8);  // let the blink show both states
  bool dayOk = false;
  for (int i = 0; i < 16; i++) {
    run(ck(), FRAME_MS);
    dayOk = dayOk || tcTopSame(tcNow(), tcNums(28, 2, BR_LOW, BR_HIGH));
  }
  CHECK(dayOk, "day and month shown as DD over MO: 28 over 02");
  press(BTN_RIGHT);  // year
  CHECK(clockcard::testField() == 4, "the year");
  press(BTN_UP);
  press(BTN_RIGHT);  // wraps to the hour
  CHECK(clockcard::testField() == 0, "Right past the year wraps to the hour");
  press(BTN_LEFT);
  CHECK(clockcard::testField() == 4, "Left from the hour wraps to the year");
  press(BTN_A);
  CHECK(clockcard::testMode() == 0, "A: back to VIEW");
  CHECK(wall::isSet(), "the clock is set");
  wall::Date d = nowDate();
  CHECK(d.year == 2027 && d.month == 2 && d.day == 28 && d.hour == 7 && d.minute == 5 && d.second <= 1,
        "2027-02-28 07:05:%02u (got %u-%02u-%02u %02u:%02u:%02u)", d.second, d.year, d.month, d.day, d.hour, d.minute,
        d.second);
}

KC_TEST(clock_set_from_the_build_date_at_noon) {
  open(0);
  press(BTN_A);
  CHECK(clockcard::testMode() == 1, "A on an unset clock opens SET");
  press(BTN_A);
  CHECK(wall::isSet(), "set");
  wall::Date d = nowDate();
  const char* bd = __DATE__;
  unsigned year = (unsigned)atoi(bd + 7);
  static const char MON[] = "JanFebMarAprMayJunJulAugSepOctNovDec";
  unsigned month = 0;
  for (unsigned i = 0; i < 12; i++)
    if (bd[0] == MON[3 * i] && bd[1] == MON[3 * i + 1] + 0 && bd[2] == MON[3 * i + 2]) month = i + 1;
  unsigned day = (unsigned)atoi(bd + 4);
  CHECK(d.hour == 12 && d.minute == 0 && d.year == year && d.month == month && d.day == day,
        "build date %s at 12:00: got %u-%02u-%02u %02u:%02u", bd, d.year, d.month, d.day, d.hour, d.minute);
}

KC_TEST(clock_day_clamps_and_wraps) {
  open(tcAt(2028, 3, 31, 9, 0, 0));
  press(BTN_A);
  press(BTN_RIGHT);
  press(BTN_RIGHT);  // day
  press(BTN_UP);     // 31 wraps to 1
  press(BTN_DOWN);   // back to 31
  press(BTN_RIGHT);  // month
  press(BTN_DOWN);   // March -> Feb 2028 (leap): 29
  press(BTN_RIGHT);  // year
  press(BTN_UP);     // 2029: Feb has 28
  press(BTN_A);
  wall::Date d = nowDate();
  CHECK(d.year == 2029 && d.month == 2 && d.day == 28, "31 Mar 2028 -> Feb: leap 29 -> 2029: 28 (%u-%u-%u)", d.year,
        d.month, d.day);
  /* hours and minutes wrap */
  press(BTN_A);
  press(BTN_UP);  // hour 9 -> 10
  for (int i = 0; i < 14; i++) press(BTN_UP);
  press(BTN_A);
  d = nowDate();
  CHECK(d.hour == 0, "9 + 15 wraps to 0 (%u)", d.hour);
}

KC_TEST(clock_set_repeats_when_held) {
  open(tcAt(2026, 6, 15, 12, 0, 0));
  press(BTN_A);
  thumb = BTN_UP;
  run(ck(), 300 + 4 * 120 + 40);
  thumb = 0;
  press(BTN_A);
  wall::Date d = nowDate();
  CHECK(d.hour >= 15 && d.hour <= 18, "held Up: the hour repeats (%u)", d.hour);
}

KC_TEST(clock_b_cancels_set) {
  open(tcAt(2026, 11, 13, 12, 0, 0));
  press(BTN_A);
  press(BTN_UP);
  press(BTN_RIGHT);
  press(BTN_UP);
  press(BTN_B);
  CHECK(clockcard::testMode() == 0, "B: VIEW");
  wall::Date d = nowDate();
  CHECK(d.hour == 12 && d.minute == 0 && d.day == 13 && d.second <= 1, "nothing changed: %02u:%02u:%02u", d.hour,
        d.minute, d.second);
  /* cancelled from an unset clock: still unset */
  open(0);
  press(BTN_A);
  press(BTN_B);
  CHECK(!wall::isSet(), "still not set");
}

KC_TEST(clock_a_sets_seconds_to_zero_at_the_release) {
  open(tcAt(2026, 11, 13, 12, 0, 40));
  press(BTN_A);
  run(ck(), 3000);  // the clock moves on while editing: the edit started from 12:00:40
  thumb = BTN_A;
  run(ck(), 100);
  thumb = 0;
  run(ck(), 40);
  wall::Date d = nowDate();
  CHECK(d.hour == 12 && d.minute == 0 && d.second == 0, "seconds start at 0 (%02u:%02u:%02u)", d.hour, d.minute, d.second);
}

KC_TEST(clock_date_scrolls_once) {
  open(tcAt(2026, 11, 13, 12, 0, 0));
  press(BTN_B);
  CHECK(clockcard::testSaying() && strcmp(clockcard::testMsg(), "FRI 13 NOV 2026") == 0, "'%s'", clockcard::testMsg());
  run(ck(), 3000);
  CHECK(clockcard::testSaying(), "still scrolling");
  run(ck(), 4000);
  CHECK(!clockcard::testSaying(), "gone");
  frames(1);
  CHECK(tcTopSame(tcNow(), tcNums(12, 0, BR_HIGH, BR_HIGH)), "the time again");
  /* other days and months */
  timers::setClock(tcAt(2000, 1, 1, 0, 0, 0));
  press(BTN_B);
  CHECK(strcmp(clockcard::testMsg(), "SAT 1 JAN 2000") == 0, "'%s'", clockcard::testMsg());
  timers::setClock(tcAt(2099, 12, 31, 23, 59, 0));
  press(BTN_B);
  CHECK(strcmp(clockcard::testMsg(), "THU 31 DEC 2099") == 0, "'%s'", clockcard::testMsg());
  /* a press ends it and acts: Left shows the details at once */
  press(BTN_LEFT);
  CHECK(strncmp(clockcard::testMsg(), "LSI ", 4) == 0, "Left over a scroll: the details (%s)", clockcard::testMsg());
}

KC_TEST(clock_up_held_shows_minutes_over_seconds) {
  open(tcAt(2026, 11, 13, 12, 34, 20));
  thumb = BTN_UP;
  run(ck(), 100);
  TcPic p = tcNow();
  thumb = 0;
  wall::Date d = nowDate();
  /* the picture of a moment ago: 34 over 20..21 */
  CHECK(tcTopSame(p, tcNums(34, 20, BR_HIGH, BR_HIGH)) || tcTopSame(p, tcNums(34, 21, BR_HIGH, BR_HIGH)),
        "MM over SS (%02u:%02u)", d.minute, d.second);
  CHECK(p.count(BR_LOW, 11, 11) == 0, "no bar then");
  run(ck(), 100);
  CHECK(tcTopSame(tcNow(), tcNums(12, 34, BR_HIGH, BR_HIGH)), "let go: HH over MM again");
}

KC_TEST(clock_down_toggles_the_wake_switch_and_saves) {
  open(tcAt(2026, 11, 13, 12, 0, 0));
  CHECK(!(timers::settings().flags & TS_SHOW_AT_WAKE), "off at first");
  press(BTN_DOWN);
  CHECK((timers::settings().flags & TS_SHOW_AT_WAKE) != 0, "on");
  CHECK(strcmp(clockcard::testMsg(), "AT WAKE ON") == 0 && clockcard::testSaying(), "'AT WAKE ON' scrolls");
  timers::Settings s = {};
  CHECK(save::loadItem(ITEM_TIME, &s, sizeof(s)) == sizeof(s) && (s.flags & TS_SHOW_AT_WAKE), "saved in flash");
  press(BTN_DOWN);
  CHECK(!(timers::settings().flags & TS_SHOW_AT_WAKE) && strcmp(clockcard::testMsg(), "AT WAKE OFF") == 0, "off again");
  CHECK(save::loadItem(ITEM_TIME, &s, sizeof(s)) == sizeof(s) && !(s.flags & TS_SHOW_AT_WAKE), "saved off");
  press(BTN_DOWN);
  CHECK(engine::onLeave != nullptr, "onLeave set");
  engine::onLeave();
  CHECK(save::loadItem(ITEM_TIME, &s, sizeof(s)) == sizeof(s) && (s.flags & TS_SHOW_AT_WAKE), "and kept through onLeave");
  /* it is the board's: a reboot reads it back */
  timers::begin();
  CHECK((timers::settings().flags & TS_SHOW_AT_WAKE) != 0, "after a reboot");
}

KC_TEST(clock_left_shows_the_rig_details) {
  open(tcAt(2026, 11, 13, 12, 0, 0));
  press(BTN_LEFT);
  uint32_t t = (wall::lsiMhz() + 50) / 100;
  int16_t tr = wall::trim();
  char want[48];
  snprintf(want, sizeof(want), "LSI %u.%uHZ TRIM %c%d.%dPPM", t / 10, t % 10, tr < 0 ? '-' : '+', abs(tr) / 10, abs(tr) % 10);
  CHECK(strcmp(clockcard::testMsg(), want) == 0, "'%s' vs '%s'", clockcard::testMsg(), want);
  wall::setTrim(-123);
  press(BTN_LEFT);
  CHECK(strstr(clockcard::testMsg(), "TRIM -12.3PPM") != nullptr, "'%s'", clockcard::testMsg());
}

KC_TEST(clock_exit_gesture_changes_nothing) {
  open(tcAt(2026, 11, 13, 12, 0, 0));
  /* in VIEW: B then A, held together 600 ms: no SET, no scroll */
  thumb = BTN_B;
  run(ck(), 60);
  thumb = BTN_B | BTN_A;
  run(ck(), 600);
  thumb = 0;
  run(ck(), 100);
  CHECK(clockcard::testMode() == 0 && !clockcard::testSaying(), "VIEW: B + A does nothing");
  /* A first, then B */
  thumb = BTN_A;
  run(ck(), 60);
  thumb = BTN_A | BTN_B;
  run(ck(), 600);
  thumb = 0;
  run(ck(), 100);
  CHECK(clockcard::testMode() == 0 && !clockcard::testSaying(), "VIEW: A then B: nothing");
  /* in SET */
  press(BTN_A);
  press(BTN_UP);
  thumb = BTN_B;
  run(ck(), 60);
  thumb = BTN_B | BTN_A;
  run(ck(), 600);
  thumb = 0;
  run(ck(), 100);
  CHECK(clockcard::testMode() == 1, "SET: still there (neither done nor cancelled)");
  thumb = BTN_A;
  run(ck(), 60);
  thumb = BTN_A | BTN_B;
  run(ck(), 600);
  thumb = 0;
  run(ck(), 100);
  CHECK(clockcard::testMode() == 1, "SET: A then B: still there");
  wall::Date d = nowDate();
  CHECK(d.hour == 12 && d.minute == 0, "the clock unchanged (%02u:%02u)", d.hour, d.minute);
}

KC_TEST(clock_buttons_held_at_the_opening_are_lifted_first) {
  boot();
  timers::setClock(tcAt(2026, 11, 13, 12, 0, 0));
  thumb = BTN_A;
  host::buttonScript = [](uint32_t) { return thumb; };
  input::flush();
  gfx::clear();
  engine::claimPool(ck());
  ck().reset();
  run(ck(), 300);  // A is still down from the menu's open
  thumb = 0;
  run(ck(), 100);
  CHECK(clockcard::testMode() == 0, "the A that opened the card didn't open SET");
  press(BTN_A);
  CHECK(clockcard::testMode() == 1, "a new A does");
}

KC_TEST(clock_levels) {
  open(tcAt(2026, 11, 13, 23, 59, 58));
  TcPic p = tcNow();
  CHECK(p.count(BR_MAX) == 0 && p.count(BR_BRIGHT) == 0, "no BR_MAX or BR_BRIGHT in VIEW");
  press(BTN_A);
  run(ck(), 100);
  p = tcNow();
  CHECK(p.count(BR_MAX) == 0 && p.count(BR_BRIGHT) == 0, "none in SET");
}
