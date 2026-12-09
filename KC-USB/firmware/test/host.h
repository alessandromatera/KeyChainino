/*
 * host.h — the test double's controls: virtual time, scripted buttons
 * and USB, emulated DataFlash with power-cut injection, the watchdog
 * monitor and the bootloader trap.
 */
#ifndef KC_HOST_H
#define KC_HOST_H

#include <stdint.h>

#include "hw.h"

namespace host {

/* Button and VBUS levels as a function of virtual time (ms). */
typedef uint8_t (*ButtonScript)(uint32_t ms);
typedef bool (*VbusScript)(uint32_t ms);

extern ButtonScript buttonScript;
extern VbusScript vbusScript;

uint32_t nowMs();
void reset();  // time 0, no buttons, no USB, blank flash, clean monitors

/* Virtual time past this fails the run (a game that never ends). */
extern uint32_t deadlineMs;

/* Watchdog: the longest stretch between feeds while it was enabled. */
extern uint32_t worstFeedGapMs;

/* Sleep: how many times the chip slept, and total time asleep. */
extern uint32_t sleeps;
extern uint32_t sleptMs;
extern uint32_t timedSleeps;  // of those, with a wake time (the clock's, a timer's)
/* Fail the test if a sleep would never end (no change scripted). */
extern uint32_t sleepLimitMs;
/* Virtual time a step of the sleep (1 ms; more for long sleeps with no
   button scripted inside them: the tests of a day asleep). */
extern uint32_t sleepStepMs;
/* True inside hw::sleepUntilChange() (an LSI script may run another rate
   asleep: the bias the clock's trim learns). */
extern bool sleeping;

/* The LSI the RTC counts (hw::rtcCount), its rate in Hz as a function of
   virtual time (32768 at reset; a test may make it slow, fast or drift),
   and how far off one of hw::lsiMeasure()'s counts may be (ppm, at
   random). The count starts 5 s short of its wrap. */
typedef double (*LsiScript)(uint32_t ms);
extern LsiScript lsiScript;
extern double lsiNoisePpm;
extern uint32_t lsiMeasures;  // hw::lsiMeasure() calls
/* hw::idle() calls (the core waiting for an interrupt), and the wait the
   last hw::idleFor() / hw::idleFine() asked for (us; 0 = every interrupt). */
extern uint32_t idles;
extern uint32_t idleForUs;
/* During a wait of more than 1 ms, called every 0.25 ms of it: the test
   moves its world on to now and returns true if this board's radio has
   something for it (the wait ends, as the chip's radio interrupt ends
   it). Null: such a wait is one 0.25 ms step, as every other. */
extern bool (*idleTick)();

/* DataFlash: FLASH_PAGES x SAVE_PAGE_SIZE bytes. */
extern uint8_t flash[FLASH_PAGES * SAVE_PAGE_SIZE];
extern uint32_t flashErases, flashWrites;
/* Power cut: after this many more flash operations (erase or write),
   the next one is torn (erase leaves junk, write stops half-way) and
   every later one fails. -1 = never. */
extern int32_t cutAfterOps;
/* Every erase and write fails (a dead flash). */
extern bool flashDead;
/* The next flash operations, one bit each (bit 0 = the next): a set bit
   fails that one, doing nothing, and later ones work (a slow erase or a
   write that timed out, not a power cut). */
extern uint32_t flashFailMask;

/* The supply hw::supplyMv() reads: restMv, or loadedMv while a matrix line
   is driven high (the battery's load test). supplyReads counts the calls;
   worstLoadUs is the longest a line stayed high across readings. */
extern uint16_t restMv, loadedMv;
extern uint32_t supplyReads, worstLoadUs;
/* Readings taken under a load that wasn't one line high with the other 12
   driven low (12 LEDs lit). */
extern uint32_t badLoads;

/* What hw::watchdogReset() answers: the last reset was the watchdog's. */
extern bool resetWasWatchdog;

/* What hw::romBootloaderFits() and hw::romBootloaderSum() answer: the
   chip's ROM bootloader is (true) or isn't the build the jump is written
   for, and its fingerprint. */
extern bool romFits;
extern uint32_t romSum;

/* enterRomBootloader() throws this. */
struct Bootloader {};
/* enterDrive() (our bootloader's drive, Down + USB) throws this. */
struct Drive {};
/* restart() (the stock link's RESTART, and the end of a session that
   rewrote the saves) throws this. */
struct Restart {};
/* runUpdater() (the stock link's UPDATE) throws this, with what it was given;
   updaterReady() answers updaterOk. */
struct Update {
  uint32_t length, sum, family;
};
extern bool updaterOk;
extern bool usbHeld;  // usbcdc::holdOut() was called: the OUT endpoint answers NAK
/* What hw::uid() and hw::imageSum() answer. */
extern uint8_t uid[8];
extern uint32_t imageSum;
/* powerCycle() throws this. */
struct PowerCycle {
  uint16_t ms;
};

}  // namespace host

#endif
