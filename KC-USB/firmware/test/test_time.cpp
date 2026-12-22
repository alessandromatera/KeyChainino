/*
 * test_time.cpp — group 4 (2026-11-13): the time through sleep (wall.h),
 * the alarm and the timer (timers.h), the ring (ring.h), the
 * time at wake, and the menu's TOOLS card.
 */
#include <math.h>

#include "brand.h"
#include "ring.h"
#include "tests.h"
#include "timers.h"
#include "wall.h"

static const uint32_t MIN = 60000, HOUR = 3600000;

static uint32_t at(uint16_t y, uint8_t mo, uint8_t d, uint8_t h, uint8_t mi, uint8_t s = 0) {
  wall::Date x = {y, mo, d, h, mi, s, 0};
  return wall::join(x);
}

static int32_t monoErrMs() { return (int32_t)((int64_t)wall::monoMs() - (int64_t)host::nowMs()); }

/* A long test: virtual time and sleeps long enough. */
static void longRun(uint32_t ms, uint32_t stepMs = 1) {
  host::deadlineMs = ms + HOUR;
  host::sleepLimitMs = 15 * MIN;
  host::sleepStepMs = stepMs;
}

/* ------------------------------------------------------------------ *
 *  The calendar                                                       *
 * ------------------------------------------------------------------ */

KC_TEST(wall_calendar) {
  wall::Date d;
  wall::split(0, d);
  CHECK(d.year == 2000 && d.month == 1 && d.day == 1 && d.hour == 0 && d.weekday == 5,
        "2000-01-01 00:00 is a Saturday: %u-%u-%u %u wd %u", d.year, d.month, d.day, d.hour, d.weekday);
  wall::split(at(2026, 11, 13, 23, 59, 58), d);
  CHECK(d.year == 2026 && d.month == 11 && d.day == 13 && d.hour == 23 && d.minute == 59 && d.second == 58 &&
            d.weekday == 4,
        "2026-11-13 is a Friday (%u)", d.weekday);
  CHECK(wall::daysInMonth(2000, 2) == 29 && wall::daysInMonth(2100 - 76, 2) == 29 && wall::daysInMonth(2026, 2) == 28,
        "leap Februaries");
  wall::Date feb = {2026, 2, 31, 12, 0, 0, 0};
  wall::split(wall::join(feb), d);
  CHECK(d.month == 2 && d.day == 28, "a day past the month's end is clamped: %u-%u", d.month, d.day);
  /* every day of the century at noon, there and back, the weekdays in turn */
  int bad = 0;
  uint8_t wd = 5;
  for (uint32_t day = 0; day < 36524; day++) {
    uint32_t t = day * 86400 + 12 * 3600;
    wall::split(t, d);
    if (wall::join(d) != t || d.weekday != wd || d.hour != 12) bad++;
    wd = (uint8_t)((wd + 1) % 7);
  }
  CHECK(!bad, "%d days of 2000-2099 don't come back the same", bad);
}

/* ------------------------------------------------------------------ *
 *  Time through sleep                                                 *
 * ------------------------------------------------------------------ */

KC_TEST(wall_unused_sleeps_as_before) {
  /* Nothing needs the time: no timed wake at all, no LSI counts. */
  boot();
  longRun(30 * MIN);
  host::sleepLimitMs = 25 * MIN;  // one sleep, all the way
  script({{20 * MIN, 20 * MIN + 500, WAKE_BUTTONS}});
  power::sleepUntilWake();
  CHECK(host::timedSleeps == 0 && host::lsiMeasures == 0, "timed %u, counts %u", host::timedSleeps, host::lsiMeasures);
  CHECK(!timers::needTime(), "nothing armed");
}

static double lsiSlow(uint32_t) { return 31000.0; }

KC_TEST(wall_keeps_time_asleep_on_a_slow_lsi) {
  /* An LSI 5 % slow (the chip's is 20-48 kHz before calibration), a timer
     of 2.5 h, three hours asleep: the timer rings on time and the time
     hasn't drifted. The RTC's count comes round 5 s in (host.h). */
  boot();
  longRun(4 * HOUR, 20);
  host::lsiScript = lsiSlow;
  timers::timerStart(150 * MIN);
  script({{3 * HOUR, 3 * HOUR + 500, WAKE_BUTTONS}});
  power::sleepUntilWake();
  CHECK(ring::rung == 4, "the timer rang %u times (once and 3 misses)", ring::rung);
  CHECK(!timers::timerRunning(), "gave up after 3 misses");
  int32_t err = monoErrMs();
  CHECK(err > -20 && err < 20, "after 3 h asleep the time is %d ms off", err);
  CHECK(wall::lsiMhz() > 30999000 && wall::lsiMhz() < 31001000, "the LSI counted at %u mHz", wall::lsiMhz());
  uint32_t n = host::lsiMeasures;
  CHECK(n >= 17 && n <= 21, "%u counts of the LSI in 3 h (one every 10 minutes)", n);
}

static double lsiWarmCold(uint32_t ms) {
  /* 32.1 kHz, swinging 0.2 % with the temperature every 6 hours */
  return 32100.0 * (1 + 0.002 * sin(2 * M_PI * ms / (6.0 * HOUR)));
}

KC_TEST(wall_a_day_asleep_with_temperature) {
  /* The clock set, a day asleep, the LSI swinging 0.2 % and each count of
     it off by up to 50 ppm: the clock is still within a second. */
  boot();
  longRun(25 * HOUR, 100);
  host::lsiScript = lsiWarmCold;
  host::lsiNoisePpm = 50;
  srand(7);
  timers::setClock(at(2026, 11, 13, 12, 0));
  uint32_t t0 = host::nowMs();
  script({{24 * HOUR, 24 * HOUR + 500, WAKE_BUTTONS}});
  power::sleepUntilWake();
  int64_t err = (int64_t)wall::nowMs() - ((int64_t)at(2026, 11, 13, 12, 0) * 1000 + (host::nowMs() - t0));
  printf("  (a day asleep, LSI +-0.2 %%, counts +-50 ppm: the clock %+lld ms off)\n", (long long)err);
  CHECK(err > -1000 && err < 1000, "the clock is %lld ms off after a day", (long long)err);
  wall::Date d;
  wall::split(wall::now(), d);
  CHECK(d.day == 14 && d.hour == 12 && d.minute == 0, "next day, noon: %u %02u:%02u", d.day, d.hour, d.minute);
}

static double lsiWarming(uint32_t ms) { return 32000.0 * (1 + 0.01 * ms / (12.0 * HOUR)); }

KC_TEST(wall_a_warming_lsi_is_followed) {
  /* The LSI 1 % faster over 12 hours, steadily (a pocket warming up): each
     10 minutes asleep take the mean of the counts at both ends, so the
     clock follows it (folded at the old rate first, it lagged: ~3 s). */
  boot();
  longRun(13 * HOUR, 100);
  host::lsiScript = lsiWarming;
  timers::setClock(at(2026, 11, 13, 20, 0));
  uint32_t t0 = host::nowMs();
  script({{12 * HOUR, 12 * HOUR + 500, WAKE_BUTTONS}});
  power::sleepUntilWake();
  int64_t err = (int64_t)wall::nowMs() - ((int64_t)at(2026, 11, 13, 20, 0) * 1000 + (host::nowMs() - t0));
  printf("  (12 h asleep, the LSI 1 %% faster by the end: the clock %+lld ms off)\n", (long long)err);
  CHECK(err > -300 && err < 300, "the clock is %lld ms off", (long long)err);
}

KC_TEST(wall_awake_follows_the_crystal) {
  /* Awake (on USB the board never sleeps), an hour: the time is the
     crystal's, and the LSI's rate is read from the minute baselines. */
  boot();
  longRun(2 * HOUR);
  host::lsiScript = lsiSlow;
  scriptVbusFrom(0);
  timers::timerStart(2 * HOUR);
  menu::enter();
  while (host::nowMs() < HOUR) {
    input::poll();
    menu::tick();
  }
  int32_t err = monoErrMs();
  CHECK(err > -5 && err < 5, "an hour awake: %d ms off", err);
  CHECK(wall::lsiMhz() > 30990000 && wall::lsiMhz() < 31010000, "the baselines read the LSI at %u mHz", wall::lsiMhz());
  CHECK(host::lsiMeasures == 0, "no blocking counts awake (%u)", host::lsiMeasures);
}

static double lsiFastAsleep(uint32_t) { return host::sleeping ? 32768.0 * (1 + 300e-6) : 32768.0; }

KC_TEST(wall_trim_learns_from_corrections) {
  /* The LSI runs 300 ppm faster asleep than when it is counted (awake): the
     board gains 26 s a day. Each correction a day later puts half of what
     it reads into the trim, which is kept in flash; a correction of whole
     hours is summer time, not drift. */
  boot();
  longRun(3 * 24 * HOUR, 100);
  host::lsiScript = lsiFastAsleep;
  uint32_t t0 = at(2026, 11, 13, 8, 0);
  uint32_t m0 = host::nowMs();
  timers::setClock(t0);
  auto sleepADay = [&](uint32_t until) {
    script({{until, until + 500, WAKE_BUTTONS}});
    power::sleepUntilWake();
  };
  auto trueNow = [&]() { return t0 + (host::nowMs() - m0) / 1000; };

  sleepADay(24 * HOUR);
  int32_t gained = (int32_t)(wall::now() - trueNow());
  CHECK(gained >= 24 && gained <= 28, "a day: the board gained %d s", gained);
  timers::setClock(trueNow());
  CHECK(wall::trim() > -1600 && wall::trim() < -1400, "half of -300 ppm learnt: %d (0.1 ppm)", wall::trim());
  timers::Settings saved;
  CHECK(save::loadItem(ITEM_TIME, &saved, sizeof(saved)) == sizeof(saved) && saved.trim == wall::trim(),
        "the trim is in flash (%d)", saved.trim);

  sleepADay(48 * HOUR);
  gained = (int32_t)(wall::now() - trueNow());
  CHECK(gained >= 11 && gained <= 15, "the second day: %d s (half as much)", gained);
  timers::setClock(trueNow() + 3600);  // and the clocks went forward an hour
  CHECK(wall::trim() > -2350 && wall::trim() < -2150, "three quarters learnt: %d", wall::trim());

  /* a power cycle (the cell out): the clock is gone, the trim stays */
  int16_t learnt = wall::trim();
  save::begin(engine::numGames());
  wall::hostReset();
  timers::begin();
  CHECK(!wall::isSet() && wall::trim() == learnt, "after a power cycle: not set, trim %d (was %d)", wall::trim(), learnt);
}

KC_TEST(clock_survives_a_watchdog_reset) {
  /* Set, twenty minutes awake, then a hang: 2.1 s with nothing serviced,
     the watchdog's reset (the RAM's keep area and the RTC carry on, the
     rest starts again). The clock is still set and right; the next
     setting teaches no trim; a power cycle loses it as before. */
  boot();
  longRun(2 * HOUR);
  host::lsiScript = lsiSlow;
  scriptVbusFrom(0);
  uint32_t t0 = at(2026, 11, 15, 10, 0), setAt = host::nowMs();
  timers::setClock(t0);
  menu::enter();
  while (host::nowMs() < 20 * MIN) {
    input::poll();
    menu::tick();
  }
  delay(2100);
  wall::begin();    // as main() after a reset: the variables start again
  timers::begin();
  int32_t off = (int32_t)(wall::now() - (t0 + (host::nowMs() - setAt) / 1000));
  CHECK(wall::isSet(), "the clock is still set after the reset");
  CHECK(off >= -1 && off <= 1, "and right: %d s off", off);
  while (host::nowMs() < 40 * MIN) {
    input::poll();
    menu::tick();
  }
  off = (int32_t)(wall::now() - (t0 + (host::nowMs() - setAt) / 1000));
  CHECK(off >= -1 && off <= 1, "twenty minutes on: %d s off", off);
  int16_t trim = wall::trim();
  timers::setClock(wall::now() + 40);
  CHECK(wall::trim() == trim, "a setting after a reset teaches no trim (%d -> %d)", trim, wall::trim());

  wall::clear();    // the clock unset by hand: nothing to bring back
  wall::begin();
  CHECK(!wall::isSet(), "an unset clock stays unset through a reset");

  timers::setClock(t0);
  wall::hostReset();  // the cell out: the keep area holds leftovers
  CHECK(!wall::isSet(), "a power cycle loses the clock");
}

/* ------------------------------------------------------------------ *
 *  The alarm, the timer                                              *
 * ------------------------------------------------------------------ */

/* The alarm set for 07:00 at 06:58; a restart that keeps the clock (a game installed from the page, an update, the
   watchdog) or none; then asleep past seven. Until firmware 1.1 the alarm showed ON after the restart and never rang. */
static uint16_t ringsAtSeven(bool restart, bool on) {
  boot();
  longRun(HOUR);
  timers::setClock(at(2026, 12, 21, 6, 58));
  timers::Settings s = timers::settings();
  s.alarmOn = on;
  s.alarmHour = 7;
  s.alarmMin = 0;
  timers::setSettings(s);
  timers::save();
  if (restart) {
    delay(500);
    wall::begin();  // as main() after a reset
    timers::begin();
    CHECK(timers::alarmNext() == (on ? at(2026, 12, 21, 7, 0) : 0), "after the restart the next ring is %u", timers::alarmNext());
  }
  uint16_t before = ring::rung;
  script({{2 * MIN + 5000, 2 * MIN + 6800, BTN_A}, {30 * MIN, 30 * MIN + 500, WAKE_BUTTONS}});
  power::sleepUntilWake();
  return (uint16_t)(ring::rung - before);
}

KC_TEST(alarm_rings_after_a_restart) {
  CHECK(ringsAtSeven(false, true) == 1, "no restart: it rings");
  CHECK(ringsAtSeven(true, true) == 1, "after a restart that kept the clock: it rings");
  CHECK(ringsAtSeven(true, false) == 0, "switched off: it stays off through a restart");
}

KC_TEST(alarm_monday_to_friday_skips_the_weekend) {
  /* Every day of a year: the next ring is the first weekday whose time is still to come. */
  boot();
  timers::Settings s = timers::settings();
  s.alarmOn = 1;
  s.alarmHour = 7;
  s.flags |= TS_WEEKDAYS;
  timers::setSettings(s);
  for (uint32_t d = 0; d < 366; d++) {
    for (uint32_t h : {6u, 7u, 8u}) {
      uint32_t now = at(2028, 1, 1, 0, 0) + d * 86400 + h * 3600;
      timers::setClock(now);
      uint32_t want = now - h * 3600 + 7 * 3600;
      wall::Date w;
      for (;; want += 86400) {
        wall::split(want, w);
        if (want > now && w.weekday < 5) break;
      }
      CHECK(timers::alarmNext() == want, "day %u, %u:00: next %u, not %u", d, h, timers::alarmNext(), want);
    }
  }
  /* asleep from Friday morning: Friday's and Monday's */
  boot();
  longRun(5 * 24 * HOUR);
  timers::setClock(at(2026, 11, 13, 6, 58));
  timers::setSettings(s);
  uint32_t mon = 3 * 24 * HOUR;
  script({{2 * MIN + 5000, 2 * MIN + 6800, BTN_A},
          {mon + 2 * MIN + 5000, mon + 2 * MIN + 6800, BTN_A},
          {mon + HOUR, mon + HOUR + 500, WAKE_BUTTONS}});
  power::sleepUntilWake();
  CHECK(ring::rung == 2 && ring::lastAnswer == ring::HELD, "Friday, then Monday (rang %u times)", ring::rung);
  CHECK(timers::alarmNext() == at(2026, 11, 17, 7, 0), "next: Tuesday");
}

KC_TEST(stopwatch_counts_through_sleep_and_stops_when_full) {
  boot();
  longRun(5 * HOUR);
  host::lsiScript = lsiSlow;
  CHECK(!timers::watchRunning() && timers::watchMs() == 0 && !timers::needTime(), "stopped at 0");
  delay(1000);
  timers::watchGo(200);
  CHECK(timers::watchRunning() && timers::watchMs() == 200, "from the press, 200 ms ago (%u)", timers::watchMs());
  CHECK(timers::needTime(), "the sleep keeps time for it");
  uint32_t t0 = host::nowMs();
  script({{t0 + 40 * MIN, t0 + 40 * MIN + 500, WAKE_BUTTONS}});
  power::sleepUntilWake();
  int32_t off = (int32_t)(timers::watchMs() - (host::nowMs() - t0 + 200));
  CHECK(off > -20 && off < 20 && ring::rung == 0, "40 minutes asleep on a slow LSI: %d ms off, no ring", off);
  timers::watchGo(100);
  uint32_t had = timers::watchMs();
  CHECK(!timers::watchRunning() && !timers::needTime(), "stopped");
  delay(5000);
  CHECK(timers::watchMs() == had, "it stands");
  timers::watchGo(0);
  delay(1000);
  CHECK(timers::watchMs() - had >= 1000 && timers::watchMs() - had < 1050, "it goes on from there");
  timers::watchReset();
  CHECK(!timers::watchRunning() && timers::watchMs() == 0, "back to 0");
  timers::watchGo(0);
  delay(100 * MIN);
  CHECK(!timers::needTime(), "full: nothing left to keep time for");
  CHECK(!timers::watchRunning() && timers::watchMs() == WATCH_MAX_MS, "it stops at 99:59.99");
  timers::watchGo(0);
  CHECK(!timers::watchRunning(), "full, it doesn't start");
}

KC_TEST(alarm_wakes_snoozes_and_stops) {
  /* 06:58, the alarm at 07:00, the board asleep: it wakes and rings at
     07:00; Up snoozes; it rings again 5 minutes on; A held 1 s stops it,
     and the next is tomorrow's. */
  boot();
  longRun(2 * HOUR);
  timers::setClock(at(2026, 11, 13, 6, 58));
  timers::Settings s = timers::settings();
  s.alarmOn = 1;
  s.alarmHour = 7;
  s.alarmMin = 0;
  timers::setSettings(s);
  CHECK(timers::alarmNext() == at(2026, 11, 13, 7, 0), "the next ring: today 07:00");
  CHECK(timers::needTime(), "the clock is set: the sleep keeps time");
  uint32_t ring1 = 2 * MIN, ring2 = ring1 + 5 * MIN + 5000;
  script({{ring1 + 5000, ring1 + 5100, BTN_UP},
          {ring2 + 5000, ring2 + 6500, BTN_A},
          {HOUR, HOUR + 500, WAKE_BUTTONS}});
  power::sleepUntilWake();
  CHECK(ring::rung == 2, "rang %u times", ring::rung);
  CHECK(ring::lastAnswer == ring::HELD, "A held stopped it");
  CHECK(!timers::snoozing() && timers::alarmNext() == at(2026, 11, 14, 7, 0), "next: tomorrow 07:00 (%u)",
        timers::alarmNext());
  CHECK(host::nowMs() >= HOUR && host::nowMs() < HOUR + 600, "back asleep till Left + A (%u)", host::nowMs());
}

KC_TEST(alarm_unanswered_snoozes_three_times) {
  boot();
  longRun(2 * HOUR, 10);
  timers::setClock(at(2026, 11, 13, 6, 59));
  timers::Settings s = timers::settings();
  s.alarmOn = 1;
  s.alarmHour = 7;
  timers::setSettings(s);
  script({{HOUR, HOUR + 500, WAKE_BUTTONS}});
  power::sleepUntilWake();
  CHECK(ring::rung == 4 && ring::lastAnswer == ring::MISSED, "a minute each, then 3 snoozes by itself: %u rings",
        ring::rung);
  CHECK(!timers::snoozing() && timers::alarmNext() == at(2026, 11, 14, 7, 0), "then tomorrow's");
}

KC_TEST(alarm_off_or_clock_unset_never_rings) {
  boot();
  longRun(HOUR);
  timers::Settings s = timers::settings();
  s.alarmOn = 1;
  s.alarmHour = 0;
  s.alarmMin = 10;
  timers::setSettings(s);
  CHECK(timers::alarmNext() == 0 && !timers::needTime(), "no clock: no alarm, no timed wakes");
  timers::setClock(at(2026, 11, 13, 0, 0));
  s.alarmOn = 0;
  timers::setSettings(s);
  script({{30 * MIN, 30 * MIN + 500, WAKE_BUTTONS}});
  power::sleepUntilWake();
  CHECK(ring::rung == 0, "off: never rang (%u)", ring::rung);
}

KC_TEST(timer_rings_in_the_menu_and_a_press_ends_it) {
  /* Awake in the menu: the ring takes over, Right answers it (and doesn't
     move the carousel), the menu carries on. */
  boot();
  timers::timerStart(2000);
  CHECK(timers::timerRunning() && timers::timerLeftMs() > 1900, "counting: %u ms left", timers::timerLeftMs());
  script({{3000, 3060, BTN_RIGHT}, {4500, 4560, BTN_RIGHT}});
  menu::enter();
  uint8_t c0 = menu::card();
  bool rangAt2 = false;
  while (host::nowMs() < 6000) {
    input::poll();
    menu::tick();
    if (ring::rung && !rangAt2) rangAt2 = ring::lastAtMs >= 2000 && ring::lastAtMs < 2100;
  }
  CHECK(rangAt2, "it rang at 2 s (%u)", ring::lastAtMs);
  CHECK(ring::rung == 1 && ring::lastAnswer == ring::PRESSED && !timers::timerRunning(), "a press ended it");
  CHECK(menu::card() == (c0 + 1) % menu::cards(), "the answer didn't move the carousel, the next press did");
  CHECK(sound::volume() == VOL_HIGH, "the volume is the setting's again");
}

static bool loudSeen;
static void peekLoud() {
  if (ring::rung == 1 && host::nowMs() < 1800 && sound::volume() == VOL_HIGH) loudSeen = true;
}

KC_TEST(timer_rings_over_a_game_which_carries_on) {
  /* In a round: the game freezes under the ring and carries on after it;
     the ring sounds even with the sound setting OFF. */
  boot();
  save::Settings set = save::settings();
  set.volume = VOL_OFF;
  save::setSettings(set);
  sound::setVolume(VOL_OFF);
  int8_t dice = gameIndex("DICE");
  timers::timerStart(1500);
  script({{1800, 1860, BTN_UP}, {4000, 6000, BTN_B | BTN_A}});
  loudSeen = false;
  input::passHook = peekLoud;
  engine::runGame((uint8_t)dice);
  input::passHook = nullptr;
  CHECK(ring::rung == 1 && ring::lastAnswer == ring::PRESSED, "rang once over the game, answered");
  CHECK(loudSeen, "at the high volume though the setting is OFF");
  CHECK(sound::volume() == VOL_OFF, "then OFF again");
  CHECK(host::nowMs() > 5000, "the round carried on till B + A (%u)", host::nowMs());
}

KC_TEST(ring_gaps_shrink) {
  CHECK(ring::gapMs(0) == 1000 && ring::gapMs(10000) < 600 && ring::gapMs(20000) == 150 && ring::gapMs(50000) == 150,
        "1 s down to 0.15 s over 20 s: %u %u %u", ring::gapMs(0), ring::gapMs(10000), ring::gapMs(20000));
}

/* ------------------------------------------------------------------ *
 *  The time at wake                                                   *
 * ------------------------------------------------------------------ */

static uint8_t timePic[MATRIX_W * MATRIX_H];
static bool timeSeen;
static void lookForTime() {
  if (!memcmp(display::fb, timePic, sizeof(timePic))) timeSeen = true;
}

KC_TEST(time_after_the_face_only_when_on) {
  for (int on = 0; on < 2; on++) {
    boot();
    timers::setClock(at(2026, 11, 13, 12, 34, 10));
    timers::Settings s = timers::settings();
    s.flags = on ? TS_SHOW_AT_WAKE : 0;
    timers::setSettings(s);
    gfx::clear();
    ring::drawTime(12, 34, BR_MAX);
    memcpy(timePic, display::fb, sizeof(timePic));
    gfx::clear();
    timeSeen = false;
    input::passHook = lookForTime;
    script({{1000, 1500, WAKE_BUTTONS}});
    brand::wake();
    input::passHook = nullptr;
    CHECK(timeSeen == (bool)on, "switch %s: the time %s after the face", on ? "on" : "off", timeSeen ? "shown" : "not shown");
  }
}

/* ------------------------------------------------------------------ *
 *  The TOOLS card                                                     *
 * ------------------------------------------------------------------ */

static int8_t menuUntil(uint32_t ms) {
  int8_t sel = -1;
  while (sel < 0 && host::nowMs() < ms) {
    input::poll();
    sel = menu::tick();
  }
  return sel;
}

KC_TEST(menu_tools_card) {
  boot();
  uint8_t tools = 0;
  for (uint8_t g = 0; g < engine::numGames(); g++)
    if (engine::game(g).flags & GF_TOOL) tools++;
  CHECK(tools == engine::numTools(), "every GF_TOOL card is in the TOOLS carousel (%u of %u)", engine::numTools(), tools);
  CHECK(menu::cards() == engine::numGames() - tools + 2, "main cards: %u (the games, TOOLS, the gear)", menu::cards());
  CHECK(!(engine::game(engine::gameOfSlot(34)).flags & GF_TOOL), "TENNIS FOR TWO is a main card, not a tool");

  /* Left from the first: the gear, TOOLS (after every game since 2026-11-15,
     TENNIS FOR TWO included); A opens it, Right, A runs the second tool. */
  script({{100, 160, BTN_LEFT},
          {500, 560, BTN_LEFT},
          {1300, 1360, BTN_A},
          {1900, 1960, BTN_RIGHT},
          {2400, 2460, BTN_A}});
  menu::enter();
  int8_t sel = menuUntil(5000);
  CHECK(sel == engine::toolGame(1), "ran tool %d, want %u", sel, engine::toolGame(1));
  CHECK(save::lastGame() == engine::saveSlot((uint8_t)sel), "remembered (stored as the record slot)");

  /* after its round: back in the TOOLS carousel, on it; B: the TOOLS card */
  menu::enter();
  CHECK(menu::inToolsCarousel() && menu::tool() == 1, "back in TOOLS on tool 1");
  uint32_t t = host::nowMs();
  script({{t + 100, t + 160, BTN_B}});
  menuUntil(t + 1000);
  CHECK(!menu::inToolsCarousel() && menu::card() == menu::cards() - 2, "B: the TOOLS card (%u)", menu::card());

  /* a reboot with a tool last: the TOOLS card under the cursor */
  menu::begin();
  CHECK(menu::card() == menu::cards() - 2 && menu::tool() == 1, "boot: on TOOLS (%u), tool 1 (%u)", menu::card(),
        menu::tool());
}
