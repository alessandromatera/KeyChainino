/*
 * test_game_alarm.cpp — ALARM: the time (HH over MM) with the chosen field
 * blinking, the on / off bar, changing hour and minute (wrapping, repeating,
 * faster held), the days, A on / off, the refusal without a clock, B's "IN 7H 23M",
 * cancelling a snooze with Down, saving on leave, and the exit gesture that
 * must change nothing.
 */
#include <string>

#include "time_cards.h"

namespace alarmcard {
uint8_t testField();
bool testSaying();
const char* testMsg();
}

static const GameDef& al() { return gameNamed("ALARM"); }
static void press(uint8_t b, uint32_t holdMs = 60, uint32_t afterMs = 40) { tap(al(), b, holdMs, afterMs); }
static void frames(uint32_t n) { run(al(), n * FRAME_MS); }

static void open(uint32_t clock = 0) {
  start(al());
  if (clock) timers::setClock(clock);
  frames(3);
}
/* Does the top part show these numbers at some moment of the blink? */
static bool shows(uint8_t h, uint8_t m) {
  for (int i = 0; i < 18; i++) {
    run(al(), FRAME_MS);
    if (tcTopSame(tcNow(), tcNums(h, m, BR_HIGH, BR_HIGH))) return true;
  }
  return false;
}

KC_TEST(alarm_shows_the_alarm_and_its_switch) {
  open();
  CHECK(shows(0, 0), "00 over 00 at first");
  TcPic p = tcNow();
  CHECK(p.count(BR_LOW, 11, 11) == 6 && p.count(BR_HIGH, 11, 11) == 0 && p.at(0, 11) == BR_LOW && p.at(1, 11) == 0,
        "off: a dotted bar at BR_LOW (%d)", p.count(BR_LOW, 11, 11));
  timers::setClock(tcAt(2026, 11, 13, 8, 0));
  press(BTN_A);
  p = tcNow();
  CHECK(timers::settings().alarmOn == 1, "A: on");
  run(al(), 4000);
  p = tcNow();
  CHECK(p.count(BR_HIGH, 11, 11) == 12 && p.count(BR_MAX) == 0, "on: a full bar at BR_HIGH (%d)", p.count(BR_HIGH, 11, 11));
  press(BTN_A);
  CHECK(timers::settings().alarmOn == 0, "A again: off");
}

KC_TEST(alarm_changes_hour_and_minute) {
  open(tcAt(2026, 11, 13, 6, 50));
  CHECK(alarmcard::testField() == 0, "the hour is chosen first");
  for (int i = 0; i < 7; i++) press(BTN_UP);
  CHECK(timers::settings().alarmHour == 7 && timers::settings().alarmMin == 0, "hour 7 (%u:%u)",
        timers::settings().alarmHour, timers::settings().alarmMin);
  press(BTN_RIGHT);
  CHECK(alarmcard::testField() == 1, "Right: the minute");
  for (int i = 0; i < 5; i++) press(BTN_UP);
  CHECK(timers::settings().alarmMin == 5, "minute 5");
  press(BTN_DOWN);
  press(BTN_DOWN);
  CHECK(timers::settings().alarmMin == 3, "Down twice: 3");
  press(BTN_LEFT);
  CHECK(alarmcard::testField() == 0, "Left: the hour");
  CHECK(shows(7, 3), "07 over 03");
  /* wraps */
  start(al());
  frames(3);
  press(BTN_DOWN);
  CHECK(timers::settings().alarmHour == 23, "hour 0 - 1 = 23");
  press(BTN_UP);
  CHECK(timers::settings().alarmHour == 0, "23 + 1 = 0");
  press(BTN_RIGHT);
  press(BTN_DOWN);
  CHECK(timers::settings().alarmMin == 59, "minute 0 - 1 = 59");
  press(BTN_UP);
  CHECK(timers::settings().alarmMin == 0, "59 + 1 = 0");
}

KC_TEST(alarm_change_rearms_the_alarm) {
  open(tcAt(2026, 11, 13, 6, 50));
  press(BTN_A);  // on at 00:00: tomorrow
  CHECK(timers::alarmNext() == tcAt(2026, 11, 14, 0, 0), "tomorrow 00:00");
  for (int i = 0; i < 7; i++) press(BTN_UP);
  CHECK(timers::alarmNext() == tcAt(2026, 11, 13, 7, 0), "7:00: today (%u)", timers::alarmNext());
}

KC_TEST(alarm_minutes_repeat_and_go_faster_held) {
  open();
  press(BTN_RIGHT);
  thumb = BTN_UP;
  run(al(), 300 + 120 * 3 + 40);
  uint8_t m1 = timers::settings().alarmMin;
  CHECK(m1 >= 3 && m1 <= 5, "held Up: repeats by 1 (%u)", m1);
  run(al(), 1600);  // past 1.5 s held: by 5
  thumb = 0;
  uint8_t m2 = timers::settings().alarmMin;
  CHECK(m2 - m1 >= 15, "then in fives (%u -> %u)", m1, m2);
  run(al(), 100);
  /* the hour never goes by five */
  start(al());
  frames(3);
  thumb = BTN_UP;
  run(al(), 300 + 120 * 3 + 1600);
  thumb = 0;
  CHECK(timers::settings().alarmHour >= 12 && timers::settings().alarmHour <= 22, "the hour by 1 even held (%u)", timers::settings().alarmHour);
}

KC_TEST(alarm_refuses_on_without_the_clock) {
  open();
  press(BTN_A);
  CHECK(timers::settings().alarmOn == 0, "stays off");
  CHECK(alarmcard::testSaying() && strcmp(alarmcard::testMsg(), "SET THE CLOCK FIRST") == 0, "'%s' scrolls",
        alarmcard::testMsg());
  run(al(), 14000);
  CHECK(shows(0, 0), "then the time again");
  timers::setClock(tcAt(2026, 11, 13, 8, 0));
  press(BTN_A);
  CHECK(timers::settings().alarmOn == 1 && strcmp(alarmcard::testMsg(), "ALARM ON") == 0, "with the clock set it goes on");
  /* the clock is lost (the cell came out): the setting stays, off still switches */
  wall::clear();
  press(BTN_A);
  CHECK(timers::settings().alarmOn == 0 && strcmp(alarmcard::testMsg(), "ALARM OFF") == 0, "off is never refused");
}

KC_TEST(alarm_b_says_when) {
  open(tcAt(2026, 11, 13, 6, 40, 0));
  press(BTN_B);
  CHECK(alarmcard::testSaying() && strcmp(alarmcard::testMsg(), "OFF") == 0, "off: '%s'", alarmcard::testMsg());
  run(al(), 6000);
  for (int i = 0; i < 7; i++) press(BTN_UP);
  press(BTN_RIGHT);
  for (int i = 0; i < 5; i++) press(BTN_UP);
  press(BTN_A);  // 07:05, on
  press(BTN_B);
  CHECK(strcmp(alarmcard::testMsg(), "IN 25M") == 0 || strcmp(alarmcard::testMsg(), "IN 24M") == 0, "'%s'",
        alarmcard::testMsg());
  timers::setClock(tcAt(2026, 11, 13, 6, 0, 0));  // 1 h 5 min
  press(BTN_B);
  CHECK(strcmp(alarmcard::testMsg(), "IN 1H 5M") == 0 || strcmp(alarmcard::testMsg(), "IN 1H 4M") == 0, "'%s'",
        alarmcard::testMsg());
  timers::setClock(tcAt(2026, 11, 12, 23, 40, 0));  // 7 h 25 min
  press(BTN_B);
  CHECK(strncmp(alarmcard::testMsg(), "IN 7H 2", 7) == 0, "'%s'", alarmcard::testMsg());
  timers::setClock(tcAt(2026, 11, 13, 7, 6, 0));  // just missed: tomorrow, 23 h 59
  press(BTN_B);
  CHECK(strncmp(alarmcard::testMsg(), "IN 23H 5", 8) == 0, "'%s'", alarmcard::testMsg());
  wall::clear();  // lost with the cell: on, but no clock
  press(BTN_B);
  CHECK(strcmp(alarmcard::testMsg(), "SET THE CLOCK") == 0, "'%s'", alarmcard::testMsg());
}

KC_TEST(alarm_monday_to_friday) {
  open(tcAt(2026, 11, 13, 6, 40, 0));  // a Friday
  press(BTN_A);                         // on, 00:00
  press(BTN_RIGHT);
  press(BTN_RIGHT);
  CHECK(alarmcard::testField() == 2 && strcmp(alarmcard::testMsg(), "EVERY DAY") == 0, "Right twice: the days, '%s'",
        alarmcard::testMsg());
  press(BTN_RIGHT);
  CHECK(alarmcard::testField() == 2, "the last field");
  CHECK(timers::alarmNext() == tcAt(2026, 11, 14, 0, 0), "every day: Saturday 00:00");
  press(BTN_UP);
  CHECK(strcmp(alarmcard::testMsg(), "MON TO FRI") == 0 && (timers::settings().flags & TS_WEEKDAYS), "Up: weekdays");
  CHECK(timers::alarmNext() == tcAt(2026, 11, 16, 0, 0), "next: Monday 00:00");
  CHECK(timers::settings().alarmHour == 0 && timers::settings().alarmMin == 0, "the time is as it was");
  press(BTN_B);
  CHECK(strncmp(alarmcard::testMsg(), "IN 65H ", 7) == 0, "'%s'", alarmcard::testMsg());
  run(al(), 6000);
  int full = 0, dark = 0;
  for (int i = 0; i < 48; i++) {
    run(al(), FRAME_MS);
    TcPic p = tcNow();
    int n = p.count(BR_HIGH, 11, 11);
    CHECK((n == 8 && p.at(7, 11) == BR_HIGH) || n == 0, "a bar of 8 (%d)", n);
    CHECK(tcTopSame(p, tcNums(0, 0, BR_HIGH, BR_HIGH)), "the time steady");
    full += n == 8;
    dark += n == 0;
  }
  CHECK(full > 15 && dark > 15, "the bar blinks while it is chosen (%d, %d)", full, dark);
  press(BTN_LEFT);
  CHECK(alarmcard::testField() == 1, "Left: the minute");
  press(BTN_A);  // off
  run(al(), 4000);
  TcPic p = tcNow();
  CHECK(p.count(BR_LOW, 11, 11) == 4 && p.at(6, 11) == BR_LOW && p.at(8, 11) == 0, "off: four dots");
  engine::onLeave();
  timers::begin();
  CHECK(timers::settings().flags & TS_WEEKDAYS, "kept in flash");
  press(BTN_RIGHT);
  press(BTN_DOWN);
  CHECK(!(timers::settings().flags & TS_WEEKDAYS), "Down: every day again");
}

KC_TEST(alarm_down_cancels_a_snooze) {
  open(tcAt(2026, 11, 13, 6, 59, 50));
  tcLong(2 * 3600000UL);
  timers::Settings s = timers::settings();
  s.alarmOn = 1;
  s.alarmHour = 7;
  s.alarmMin = 0;
  timers::setSettings(s);
  run(al(), 11000);
  CHECK(timers::due(), "due at 07:00");
  timers::service();  // rings a minute, nobody answers: it snoozes
  CHECK(timers::snoozing(), "snoozing after the miss");
  run(al(), 100);
  press(BTN_DOWN);
  CHECK(strcmp(alarmcard::testMsg(), "SNOOZE OFF") == 0, "'SNOOZE OFF' scrolls");
  CHECK(!timers::snoozing(), "Down cancels the snooze");
  CHECK(timers::settings().alarmOn == 1 && timers::settings().alarmMin == 0 && timers::settings().alarmHour == 7,
        "the alarm stays on, unchanged (%u %u:%u)", timers::settings().alarmOn, timers::settings().alarmHour,
        timers::settings().alarmMin);
  CHECK(timers::alarmNext() == tcAt(2026, 11, 14, 7, 0), "next: tomorrow 07:00");
  /* and with no snooze, Down is the usual step */
  press(BTN_DOWN);
  CHECK(timers::settings().alarmHour == 6, "later Downs change the hour");
}

KC_TEST(alarm_snooze_mark_blinks) {
  open(tcAt(2026, 11, 13, 6, 59, 50));
  tcLong(2 * 3600000UL);
  timers::Settings s = timers::settings();
  s.alarmOn = 1;
  s.alarmHour = 7;
  timers::setSettings(s);
  run(al(), 11000);
  timers::service();
  int on = 0, off = 0;
  for (int i = 0; i < 40; i++) {
    run(al(), FRAME_MS);
    TcPic p = tcNow();
    if (p.at(11, 0) == BR_HIGH && p.at(11, 1) == BR_HIGH) on++;
    else off++;
  }
  CHECK(on > 5 && off > 5, "two pixels blink at the top right while snoozing (%d, %d)", on, off);
}

KC_TEST(alarm_saved_on_leave) {
  open(tcAt(2026, 11, 13, 6, 0));
  press(BTN_UP);
  press(BTN_UP);
  press(BTN_A);
  timers::Settings s = {};
  CHECK(engine::onLeave != nullptr, "onLeave is set");
  engine::onLeave();  // what the engine does at the card's leave
  CHECK(save::loadItem(ITEM_TIME, &s, sizeof(s)) == sizeof(s) && s.alarmHour == 2 && s.alarmOn == 1, "in flash");
}

KC_TEST(alarm_exit_gesture_changes_nothing) {
  open(tcAt(2026, 11, 13, 6, 0));
  timers::Settings before = timers::settings();
  for (int pass = 0; pass < 2; pass++) {
    uint8_t first = pass ? BTN_A : BTN_B;
    thumb = first;
    run(al(), 60);
    thumb = BTN_B | BTN_A;
    run(al(), 600);
    thumb = 0;
    run(al(), 100);
    const timers::Settings& s = timers::settings();
    CHECK(s.alarmOn == before.alarmOn && s.alarmHour == before.alarmHour && s.alarmMin == before.alarmMin,
          "pass %d: B + A changes nothing (on %u %u:%u)", pass, s.alarmOn, s.alarmHour, s.alarmMin);
  }
}

KC_TEST(alarm_held_button_at_the_opening_is_lifted_first) {
  boot();
  timers::setClock(tcAt(2026, 11, 13, 8, 0));
  thumb = BTN_A;
  host::buttonScript = [](uint32_t) { return thumb; };
  input::flush();
  gfx::clear();
  engine::claimPool(al());
  al().reset();
  run(al(), 300);
  thumb = 0;
  run(al(), 100);
  CHECK(timers::settings().alarmOn == 0, "the A that opened the card didn't switch the alarm on");
}
