#include "timers.h"

#include "engine.h"
#include "gfx.h"
#include "hw.h"
#include "ring.h"
#include "save.h"
#include "wall.h"

namespace timers {

static Settings cfg;

static uint64_t alarmAt;   // monotonic ms of the next daily ring, 0 = none
static uint64_t snoozeAt;  // of a snooze's ring, 0 = none
static uint8_t alarmMisses;
static uint64_t timerAt;
static uint8_t timerMisses;

static void sanitize(Settings& s) {
  if (s.alarmOn > 1) s.alarmOn = 0;
  if (s.alarmHour > 23) s.alarmHour = 0;
  if (s.alarmMin > 59) s.alarmMin = 0;
  s.flags &= TS_SHOW_AT_WAKE;
}

/* The next alarmHour:alarmMin after the wall clock's now, as monotonic ms. */
static void armAlarm() {
  alarmAt = 0;
  if (!cfg.alarmOn || !wall::isSet()) return;
  uint64_t m = wall::monoMs(), w = wall::nowMs();
  uint32_t t = (uint32_t)(w / 1000);
  uint32_t at = t - t % 86400 + cfg.alarmHour * 3600UL + cfg.alarmMin * 60UL;
  if ((uint64_t)at * 1000 <= w) at += 86400;
  alarmAt = m + ((uint64_t)at * 1000 - w);
}

void begin() {
  memset(&cfg, 0, sizeof(cfg));
  if (save::loadItem(ITEM_TIME, &cfg, sizeof(cfg)) != sizeof(cfg)) memset(&cfg, 0, sizeof(cfg));
  sanitize(cfg);
  wall::setTrim(cfg.trim);
  cfg.trim = wall::trim();
  alarmAt = snoozeAt = timerAt = 0;
  alarmMisses = timerMisses = 0;
}

static uint64_t lookAt;  // due(): ticks() of the next look

#ifdef KC_HOST
void hostReset() {
  begin();
  lookAt = 0;  // the tests' virtual time starts again at 0 (the chip's ticks() never goes back)
}
#endif

const Settings& settings() { return cfg; }

void setSettings(const Settings& s) {
  Settings n = s;
  sanitize(n);
  n.trim = wall::trim();  // the clock's own (setClock() learns it)
  cfg = n;
  if (!cfg.alarmOn) {
    snoozeAt = 0;
    alarmMisses = 0;
  }
  armAlarm();
}

void save() { save::storeItem(ITEM_TIME, &cfg, sizeof(cfg)); }

void setClock(uint32_t t) {
  bool learnt = wall::set(t);
  cfg.trim = wall::trim();
  armAlarm();
  if (learnt) save();
}

/* A monotonic time as wall seconds (the clock set). */
static uint32_t toWall(uint64_t at) {
  int64_t d = (int64_t)at - (int64_t)wall::monoMs();
  return (uint32_t)(((int64_t)wall::nowMs() + d) / 1000);
}

uint32_t alarmNext() {
  if (!wall::isSet()) return 0;
  if (snoozeAt) return toWall(snoozeAt);
  return alarmAt ? toWall(alarmAt) : 0;
}

bool snoozing() { return snoozeAt != 0; }

void timerStart(uint32_t ms) {
  timerAt = wall::monoMs() + (ms ? ms : 1);
  timerMisses = 0;
}

void timerStop() {
  timerAt = 0;
  timerMisses = 0;
}

bool timerRunning() { return timerAt != 0; }

uint32_t timerLeftMs() {
  if (!timerAt || timerMisses) return 0;
  uint64_t now = wall::monoMs();
  return timerAt > now ? (uint32_t)(timerAt - now) : 0;
}

bool needTime() { return wall::isSet() || alarmAt || snoozeAt || timerAt; }

static bool reached(uint64_t at, uint64_t now) { return at && at <= now; }

bool dueNow() {
  if (!needTime()) return false;
  uint64_t now = wall::monoMs();
  return reached(alarmAt, now) || reached(snoozeAt, now) || reached(timerAt, now);
}

#define DUE_EVERY_MS 50  // awake loops look this often: the 64-bit time isn't free on the chip

bool due() {
  uint64_t t = hw::ticks();
  if (t < lookAt) return false;
  lookAt = t + DUE_EVERY_MS * HW_TICKS_PER_US * 1000ULL;
  wall::service();
  return dueNow();
}

/* ---- The rings ---- */

static void drawAlarm(bool lit) {
  wall::Date d;
  wall::split(wall::now(), d);
  ring::drawTime(d.hour, d.minute, lit ? BR_MAX : BR_LOW);
}

static void drawBell(bool lit) { ring::drawBell(lit ? BR_MAX : BR_LOW); }

static uint64_t answeredAt;  // when the ring was answered (the snooze counts from there, not from after the word)

static void alarmSaid(ring::Answer a) {
  answeredAt = wall::monoMs();
  if (a == ring::PRESSED) engine::scrollP(PSTR("SNOOZE"));
  else if (a == ring::HELD) engine::scrollP(PSTR("ALARM OFF"));
}

bool service() {
  if (!dueNow()) return false;
  uint64_t now = wall::monoMs();

  if (reached(alarmAt, now) || reached(snoozeAt, now)) {
    if (reached(alarmAt, now)) armAlarm();  // the day's alarm: tomorrow's is next (a snooze pending is replaced)
    snoozeAt = 0;
    ring::Answer a = ring::run(drawAlarm, alarmSaid);
    now = answeredAt;
    if (a == ring::PRESSED) {
      snoozeAt = now + SNOOZE_MS;
      alarmMisses = 0;
    } else if (a == ring::HELD) {
      alarmMisses = 0;
    } else if (alarmMisses < MISSES_MAX) {
      alarmMisses++;
      snoozeAt = now + SNOOZE_MS;
    } else {
      alarmMisses = 0;
    }
    return true;
  }

  /* the timer's */
  ring::Answer a = ring::run(drawBell);
  if (a != ring::MISSED || timerMisses >= MISSES_MAX) {
    timerStop();
  } else {
    timerMisses++;
    timerAt = wall::monoMs() + SNOOZE_MS;
  }
  return true;
}

uint32_t nextWakeMs() {
  if (!needTime()) return 0;
  uint64_t now = wall::monoMs(), best = wall::calibrationWakeMs();
  const uint64_t at[3] = {alarmAt, snoozeAt, timerAt};
  for (uint64_t t : at) {
    if (!t) continue;
    uint64_t d = t > now ? t - now : 1;
    if (d < best) best = d;
  }
  return best > 0xFFFFFFFFULL ? 0xFFFFFFFFUL : (uint32_t)(best ? best : 1);
}

}  // namespace timers
