/*
 * wall.h — time that runs through sleep, and the wall clock (2026-11-13).
 *
 * ticks() and millis() count the crystal (SysTick), which stops while the
 * chip sleeps. The RTC (hw.h) counts the chip's 32 kHz LSI, which never
 * stops but is only as good as its rate is known (20-48 kHz before
 * calibration, and it moves with temperature). So the time here is:
 *
 *   awake   the crystal's (Y1: 10 ppm), with the LSI's rate measured on the
 *           side: two readings of the RTC and the crystal a minute apart
 *           give it to about a part per million;
 *   asleep  the RTC's count at that rate. While the time matters (the clock
 *           is set, or a timer or the alarm is armed: timers.h) the sleep
 *           loop wakes every 10 minutes to count the LSI against the
 *           crystal again (12 ms, about 40 ppm each time, at random), and
 *           the 10 minutes before take the mean of the two counts (the LSI
 *           drifts with temperature in between). Otherwise the board
 *           sleeps exactly as before group 4 (no timed wakes).
 *
 * The wall clock is that time plus an offset set from the CLOCK card:
 * local time, in seconds since 2000-01-01 00:00 (Saturday), no time zones
 * or summer time (the owner corrects by hand). Kept in RAM only: lost when
 * the cell comes out (isSet() false). A reset that keeps the RAM (the
 * watchdog's, the USB link's RESTART) keeps the clock: keep.h.
 *
 * The trim: what is left is mostly the crystal's own error and any
 * difference in the LSI between sleep and the moments it is counted. When
 * the owner sets the clock again 12 h or more after the last setting, the
 * correction is read as drift: half of it goes into the trim, which
 * lengthens or shortens every interval from then on (a correction of
 * whole hours, give or take 10 minutes, is summer time and is taken out
 * first). It belongs to the chip, so it is kept in flash (timers.h).
 */
#ifndef KC_WALL_H
#define KC_WALL_H

#include <stdint.h>

namespace wall {

#define WALL_CAL_EVERY_MS (10UL * 60 * 1000)  // asleep: the LSI counted again this often (when the time matters)
#define WALL_CAL_CYCLES 400                   // a count: 400 LSI cycles, about 12 ms
#define WALL_BASELINE_MS 60000UL              // awake: a rate from readings this far apart
#define WALL_LEARN_MS (12UL * 3600 * 1000)    // a setting this long after the last one teaches the trim
#define WALL_TRIM_MAX 10000                   // the trim's limit, 0.1 ppm (1000 ppm: 86 s a day)

void begin();  // at boot

/* Milliseconds since boot, sleep included. */
uint64_t monoMs();
uint64_t monoUs();

/* Awake housekeeping (timers::due() calls it): a new reading of the LSI's
   rate once a baseline is long enough. Cheap otherwise. */
void service();

/* The sleep loop's (power.cpp). sleepBegin(): the display is parked, the
   time follows the RTC from here. woke(): after each hw::sleepUntilChange()
   (counts what passed). calibrate(): count the LSI now (display parked;
   about 14 ms) and fold the interval since the last count with the mean
   of the two. sleepEnd(): awake again, back to the crystal. */
void sleepBegin();
void woke();
void calibrate();
void sleepEnd();
bool calibrationDue();        // never counted, or WALL_CAL_EVERY_MS since the last count
uint32_t calibrationWakeMs(); // ms until it is due (at least 1)
/* RTC counts for a sleep of ms (0 = none: 0). */
uint32_t countsFor(uint32_t ms);

/* The LSI's rate in use, mHz (the tests, the CLOCK card's text). */
uint32_t lsiMhz();

/* ---- The wall clock ---- */

bool isSet();
uint32_t now();         // local seconds since 2000-01-01 00:00 (0 if not set)
uint64_t nowMs();       // the same in ms
/* Set the clock: the seconds start at 0 now (t's). Learns the trim when
   the last setting was WALL_LEARN_MS or more ago; returns true if the trim
   changed (timers.h keeps it in flash). */
bool set(uint32_t t);
void clear();           // not set (the tests)
int16_t trim();         // 0.1 ppm; + lengthens (the board was slow)
void setTrim(int16_t t);

/* ---- The calendar (2000-01-01 .. 2099-12-31) ---- */

struct Date {
  uint16_t year;   // 2000..2099
  uint8_t month;   // 1..12
  uint8_t day;     // 1..31
  uint8_t hour, minute, second;
  uint8_t weekday;  // 0 Monday .. 6 Sunday
};
void split(uint32_t t, Date& d);
uint32_t join(const Date& d);  // weekday ignored; the day clamped to the month
uint8_t daysInMonth(uint16_t year, uint8_t month);

#ifdef KC_HOST
void hostReset();  // the tests' boot(): as at power-on
#endif

}  // namespace wall

#endif
