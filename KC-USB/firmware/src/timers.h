/*
 * timers.h — the alarm and the timer, and the one schedule
 * they share with the clock's own wakes (2026-11-13).
 *
 * They run whatever the board is doing: in a game, in the menu, asleep.
 * Their state lives here, outside the game pool (the cards CLOCK, TIMER
 * and ALARM only show and change it). Times are wall.h's
 * monotonic ms, so a timer runs with the clock unset; the alarm needs the
 * clock.
 *
 * When one comes due, service() rings it (ring.h) and applies the answer:
 *
 *   ALARM     at alarmHour:alarmMin, every day or Monday to Friday
 *             (TS_WEEKDAYS). Any press snoozes SNOOZE_MS;
 *             A held 1 s stops it till tomorrow; unanswered for a minute
 *             it snoozes by itself, up to MISSES_MAX times in a row.
 *   TIMER     a press (or A held) ends it; unanswered, it rings again
 *             SNOOZE_MS later, up to MISSES_MAX times, then ends.
 *
 * The stopwatch (the TIMER card's other face) only counts: it never rings
 * or wakes the board, and stops by itself at WATCH_MAX_MS.
 *
 * Who calls service(): the menu each pass, the engine between a game's
 * frames (the game frozen meanwhile, then carrying on), and the sleep
 * loop (power.cpp), which wakes for the nearest of them (nextWakeMs())
 * and goes back to sleep after the ring. Not during a two-player session
 * (the radio's timing): it rings when the session ends.
 *
 * The settings below are kept in flash (save.h, ITEM_TIME): the alarm, the
 * "time at wake" switch, the clock's trim (wall.h), the TIMER card's last
 * length. They stay through a cell change; the clock and the running
 * timers don't.
 */
#ifndef KC_TIMERS_H
#define KC_TIMERS_H

#include <stdint.h>

#define SNOOZE_MS (5UL * 60 * 1000)  // 5 minutes
#define MISSES_MAX 3                 // unanswered rings in a row before it gives up

#define TS_SHOW_AT_WAKE 0x01  // Settings::flags: the time after the KC face at a wake (CLOCK card)
#define TS_WEEKDAYS 0x02      // the alarm rings Monday to Friday only (ALARM card; firmware 1.1)

#define WATCH_MAX_MS 5999990UL  // the stopwatch stops here: 99:59.99

namespace timers {

struct Settings {
  uint8_t alarmOn;    // 1: rings at alarmHour:alarmMin, every day or with TS_WEEKDAYS (needs the clock)
  uint8_t alarmHour;  // 0..23
  uint8_t alarmMin;   // 0..59
  uint8_t flags;      // TS_*
  int16_t trim;       // the clock's trim, 0.1 ppm (wall.h)
  uint16_t timerS;    // the TIMER card's last length, s (0: none yet)
};
static_assert(sizeof(Settings) == 8, "the flash slot's layout (save.h, ITEM_TIME)");

void begin();  // at boot: the settings from flash, the trim into wall.h

const Settings& settings();
/* Change the settings (the alarm re-armed from them); written to flash by
   save(), only if they differ from what is stored: at a card's leave. */
void setSettings(const Settings& s);
void save();

/* Set the clock (wall::set()), keep a newly learnt trim, re-arm the alarm. */
void setClock(uint32_t t);

/* ---- The alarm ---- */
/* The next ring in wall seconds (a snooze if one is pending), 0 = none. */
uint32_t alarmNext();
bool snoozing();

/* ---- The timer ---- */
void timerStart(uint32_t ms);
void timerStop();
bool timerRunning();     // counting, or waiting to ring again after a miss
uint32_t timerLeftMs();  // 0 when not running (or due)

/* ---- The stopwatch ---- */
/* Start, or stop, as of agoMs ago (when the button went down); a start after a stop counts on. */
void watchGo(uint16_t agoMs);
void watchReset();       // stopped at 0
bool watchRunning();
uint32_t watchMs();      // what it has counted, at most WATCH_MAX_MS

/* ---- The schedule ---- */
/* The clock is set, or something is armed: the sleep keeps time
   (wall.h's 10-minute counts). */
bool needTime();
/* Something is due: due() for awake loops (looks every 50 ms of the
   crystal's time, cheap otherwise; also wall.h's awake housekeeping),
   dueNow() every time (the sleep loop: the crystal stops asleep). */
bool due();
bool dueNow();
/* Ring what is due, one thing, and apply the answer; true if it rang.
   Call where a blocking screen is fine. */
bool service();
/* ms from now to the sleep loop's next wake: the nearest event, the
   clock's 10-minute count when needTime(); 0 = none (sleep till a button). */
uint32_t nextWakeMs();

#ifdef KC_HOST
void hostReset();
#endif

}  // namespace timers

#endif
