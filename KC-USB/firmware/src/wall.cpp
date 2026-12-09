#include "wall.h"

#include "hw.h"
#include "keep.h"
#include "sys.h"

namespace wall {

#define NOMINAL_MHZ 32768000UL
#define SANE_MIN_MHZ 15000000UL  // a count outside 15..60 kHz is a bad count, not the LSI
#define SANE_MAX_MHZ 60000000UL
#define TICKS_PER_MS (HW_TICKS_PER_US * 1000ULL)
#define SETTLE_US 2000           // after a wake the crystal settles (datasheet 20-5: up to 3 ms) before a count

static uint64_t monoUsAt;    // the time at the last fold
static uint64_t foldTick;    // awake: ticks() at the last fold (the time follows the crystal)
static uint32_t foldCount;   // asleep: the RTC count at the last fold (the time follows the LSI)
static uint64_t remainder;   // asleep: what the last division left (count x 1e9 mod rate)
static bool asleep;
static uint32_t rateMhz = NOMINAL_MHZ;
static bool counted;         // the rate has been measured at least once
static uint64_t calAtUs;     // the time of the last measurement
static uint32_t baseCount;   // awake: where the running baseline started
static uint64_t baseTick;

static bool clockSet;
static int64_t offsetMs;     // wall ms = mono ms + offsetMs
static uint64_t setAtUs;     // mono us at the last setting
static int16_t trimTenths;   // 0.1 ppm
static bool restored;        // the clock came back from keep.h after a reset: the next setting teaches no trim

/* The clock's note for a reset (keep.h): the wall time at RTC count c,
   where monoUsAt stands. */
static void keepAt(uint32_t c) {
  if (clockSet) keep::storeClock(c, (int64_t)(monoUsAt / 1000) + offsetMs, rateMhz);
}

static uint32_t since(uint32_t c, uint32_t from) { return c >= from ? c - from : c + HW_RTC_WRAP - from; }

/* An interval with the trim applied (us x (1 + trim)). */
static uint64_t trimmed(uint64_t us) { return us + (uint64_t)((int64_t)us * trimTenths / 10000000); }

static bool sane(uint32_t mhz) { return mhz >= SANE_MIN_MHZ && mhz <= SANE_MAX_MHZ; }

/* Asleep: the time at RTC count c, and what the division leaves. */
static uint64_t sleptUs(uint32_t c, uint32_t mhz, uint64_t* rem) {
  uint64_t num = (uint64_t)since(c, foldCount) * 1000000000ULL + remainder;
  if (rem) *rem = num % mhz;
  return trimmed(num / mhz);
}

/* Awake: the time at tick t. */
/* n RTC counts at mhz, in microseconds (no remainder kept). */
static uint64_t sleptUsAt(uint32_t n, uint32_t mhz) { return trimmed((uint64_t)n * 1000000000ULL / mhz); }

static uint64_t awakeUs(uint64_t t) { return trimmed((t - foldTick) / HW_TICKS_PER_US); }

void begin() {
  monoUsAt = 0;
  remainder = 0;
  asleep = false;
  rateMhz = NOMINAL_MHZ;
  counted = false;
  calAtUs = 0;
  clockSet = false;
  offsetMs = 0;
  setAtUs = 0;
  restored = false;
  hw::rtcSample(baseCount, baseTick);
  foldTick = baseTick;
  foldCount = baseCount;
  /* After a reset that kept the RAM (the watchdog's): the clock from its
     note, the RTC having counted on meanwhile. The note is at most ten
     minutes old (a minute, awake), so the count can't have come round. */
  uint32_t c0, rate;
  int64_t wall0;
  if (keep::loadClock(c0, wall0, rate) && sane(rate)) {
    rateMhz = rate;
    offsetMs = wall0 + (int64_t)(sleptUsAt(since(baseCount, c0), rate) / 1000);  // mono starts again at 0
    clockSet = true;
    restored = true;
    keepAt(baseCount);
  }
}

#ifdef KC_HOST
void hostReset() {
  trimTenths = 0;
  keep::hostClear();
  begin();
}
#endif

uint64_t monoUs() {
  if (asleep) return monoUsAt + sleptUs(hw::rtcCount(), rateMhz, nullptr);
  return monoUsAt + awakeUs(hw::ticks());
}

uint64_t monoMs() { return monoUs() / 1000; }

uint32_t lsiMhz() { return rateMhz; }

/* The rate from the running baseline (awake), if it is at least minMs
   long; the baseline starts again from here either way. */
static void takeBaseline(uint32_t c, uint64_t t, uint32_t minMs) {
  if (t - baseTick >= (uint64_t)minMs * TICKS_PER_MS) {
    uint64_t dt = t - baseTick;  // ticks at HW_TICKS_PER_US MHz
    uint32_t mhz = (uint32_t)(((uint64_t)since(c, baseCount) * HW_TICKS_PER_US * 1000000000ULL + dt / 2) / dt);
    if (sane(mhz)) {
      rateMhz = mhz;
      counted = true;
      calAtUs = monoUsAt + awakeUs(t);
    }
  }
  baseCount = c;
  baseTick = t;
}

void service() {
  if (asleep) return;
  uint64_t t = hw::ticks();
  if (t - baseTick < WALL_BASELINE_MS * TICKS_PER_MS) return;
  uint32_t c;
  hw::rtcSample(c, t);
  monoUsAt += awakeUs(t);  // fold: the baseline's end is a clean point to start again from
  foldTick = t;
  takeBaseline(c, t, WALL_BASELINE_MS);
  keepAt(c);
}

void sleepBegin() {
  if (asleep) return;
  uint32_t c;
  uint64_t t;
  hw::rtcSample(c, t);
  monoUsAt += awakeUs(t);
  foldTick = t;
  takeBaseline(c, t, 10000);  // ten seconds awake give a rate to 6 ppm: better than an old one
  foldCount = c;
  remainder = 0;
  asleep = true;
  keepAt(c);
}

/* Asleep: count up to RTC count c, the interval at the mean of the old
   rate and newMhz (0: no new count). */
static void fold(uint32_t c, uint32_t newMhz) {
  uint32_t r = newMhz ? (uint32_t)(((uint64_t)rateMhz + newMhz) / 2) : rateMhz;
  uint64_t rem;
  monoUsAt += sleptUs(c, r, &rem);
  remainder = rem;
  foldCount = c;
  if (newMhz) {
    rateMhz = newMhz;
    counted = true;
    calAtUs = monoUsAt;
  }
  keepAt(c);
}

void woke() {
  if (asleep) fold(hw::rtcCount(), 0);
}

void calibrate() {
  if (!asleep) return;
  delayMicroseconds(SETTLE_US);
  uint32_t mhz = hw::lsiMeasure(WALL_CAL_CYCLES);
  fold(hw::rtcCount(), sane(mhz) ? mhz : 0);
  if (!sane(mhz)) calAtUs = monoUsAt;  // a bad count: try again at the next wake, not at once
}

bool calibrationDue() { return !counted || monoUs() - calAtUs >= WALL_CAL_EVERY_MS * 1000ULL; }

uint32_t calibrationWakeMs() {
  if (!counted) return 1;
  uint64_t since = monoUs() - calAtUs, every = WALL_CAL_EVERY_MS * 1000ULL;
  return since >= every ? 1 : (uint32_t)((every - since + 999) / 1000);
}

void sleepEnd() {
  if (!asleep) return;
  uint32_t c;
  uint64_t t;
  hw::rtcSample(c, t);
  fold(c, 0);
  asleep = false;
  foldTick = t;
  baseCount = c;
  baseTick = t;
}

uint32_t countsFor(uint32_t ms) {
  if (!ms) return 0;
  uint64_t n = ((uint64_t)ms * rateMhz + 999999) / 1000000;
  if (n < 33) n = 33;
  if (n > HW_RTC_WRAP / 2) n = HW_RTC_WRAP / 2;
  return (uint32_t)n;
}

/* ---- The wall clock ---- */

bool isSet() { return clockSet; }

uint64_t nowMs() { return clockSet ? (uint64_t)((int64_t)monoMs() + offsetMs) : 0; }

uint32_t now() { return (uint32_t)(nowMs() / 1000); }

int16_t trim() { return trimTenths; }

void setTrim(int16_t t) {
  if (t > WALL_TRIM_MAX) t = WALL_TRIM_MAX;
  if (t < -WALL_TRIM_MAX) t = -WALL_TRIM_MAX;
  trimTenths = t;
}

void clear() {
  clockSet = false;
  keep::dropClock();
}

bool set(uint32_t t) {
  /* Fold first (awake: the time so far at the old trim), so a new trim
     only touches what comes after. */
  uint32_t c;
  uint64_t tk;
  hw::rtcSample(c, tk);
  uint64_t m = asleep ? monoUs() : monoUsAt + awakeUs(tk);
  if (!asleep) {
    foldTick = tk;
    monoUsAt = m;
  }
  bool learnt = false;
  if (clockSet && !restored && m - setAtUs >= WALL_LEARN_MS * 1000ULL) {
    int64_t errMs = (int64_t)t * 1000 - (int64_t)(m / 1000 + offsetMs);
    int64_t h = (errMs + (errMs >= 0 ? 1800000 : -1800000)) / 3600000;  // the nearest whole hour
    int64_t rest = errMs - h * 3600000;
    if (h && rest <= 600000 && rest >= -600000) errMs = rest;  // summer time, not drift
    int64_t elapsedMs = (int64_t)((m - setAtUs) / 1000);
    int64_t tenths = errMs * 10000000 / elapsedMs;  // 0.1 ppm
    if (tenths <= 2 * WALL_TRIM_MAX && tenths >= -2 * WALL_TRIM_MAX && tenths / 2) {
      setTrim((int16_t)(trimTenths + tenths / 2));
      learnt = true;
    }
  }
  offsetMs = (int64_t)t * 1000 - (int64_t)(m / 1000);
  clockSet = true;
  restored = false;
  setAtUs = m;
  if (!asleep) keepAt(c);  // asleep (never today): the next fold notes it
  return learnt;
}

/* ---- The calendar ---- */

static bool leap(uint16_t y) { return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0; }

uint8_t daysInMonth(uint16_t y, uint8_t m) {
  static const uint8_t D[12] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
  if (m < 1 || m > 12) return 31;
  return (uint8_t)(D[m - 1] + (m == 2 && leap(y)));
}

void split(uint32_t t, Date& d) {
  uint32_t days = t / 86400, s = t % 86400;
  d.hour = (uint8_t)(s / 3600);
  d.minute = (uint8_t)(s / 60 % 60);
  d.second = (uint8_t)(s % 60);
  d.weekday = (uint8_t)((days + 5) % 7);  // 2000-01-01 was a Saturday
  uint16_t y = 2000;
  for (;;) {
    uint16_t n = leap(y) ? 366 : 365;
    if (days < n) break;
    days -= n;
    y++;
  }
  uint8_t m = 1;
  while (days >= daysInMonth(y, m)) days -= daysInMonth(y, m++);
  d.year = y;
  d.month = m;
  d.day = (uint8_t)(days + 1);
}

uint32_t join(const Date& d) {
  uint32_t days = 0;
  for (uint16_t y = 2000; y < d.year; y++) days += leap(y) ? 366 : 365;
  for (uint8_t m = 1; m < d.month; m++) days += daysInMonth(d.year, m);
  uint8_t dim = daysInMonth(d.year, d.month);
  days += (d.day < 1 ? 1 : (d.day > dim ? dim : d.day)) - 1;
  return days * 86400 + d.hour * 3600UL + d.minute * 60UL + d.second;
}

}  // namespace wall
