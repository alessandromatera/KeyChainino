/*
 * hw_host.cpp — hw.h on the host: virtual time, scripted inputs,
 * emulated DataFlash as the chip has it (since 2026-11-25): an erased word
 * reads HW_FLASH_ERASED, not 0xFFFFFFFF (the flash reads through a
 * scrambler); a write programs cells (only clears bits of cells = read ^
 * key, key = ~HW_FLASH_ERASED), so a word written once reads as written.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "board.h"
#include "host.h"
#include "kcapi.h"

HostRegs hostRegs;
uint32_t hostChip[HOST_CHIP_SIZE / 4];

/* Erased, as the chip reads it: HW_FLASH_ERASED in every word (offsets are word aligned). */
static void eraseBytes(uint8_t* p, size_t n) {
  const uint32_t e = HW_FLASH_ERASED;
  for (size_t i = 0; i + 4 <= n; i += 4) memcpy(p + i, &e, 4);
}

#if KC_API
static uint8_t lib[KC_LIB_END - KC_LIB_BASE];  // the library (hw.h, libData), erased at reset
#endif

namespace host {

static uint8_t noButtons(uint32_t) { return 0; }
static bool noVbus(uint32_t) { return false; }

ButtonScript buttonScript = noButtons;
VbusScript vbusScript = noVbus;
uint32_t deadlineMs = 600000;
uint32_t worstFeedGapMs;
uint32_t sleeps, sleptMs, timedSleeps;
uint32_t sleepLimitMs = 600000;
uint32_t sleepStepMs = 1;
bool sleeping;
static double lsiConst(uint32_t) { return 32768.0; }
LsiScript lsiScript = lsiConst;
double lsiNoisePpm;
uint32_t lsiMeasures;
static double rtcAcc;       // LSI cycles counted since reset (fractional)
static uint64_t rtcAt;      // nowTicks when rtcAcc was last brought up to date
static uint32_t rtcStart;   // the count at reset (the chip's is anything)
uint32_t idles;
uint32_t idleForUs = HW_IDLE_US;
bool (*idleTick)() = nullptr;
uint8_t flash[FLASH_PAGES * SAVE_PAGE_SIZE];
uint32_t flashErases, flashWrites;
int32_t cutAfterOps = -1;
bool flashDead;
uint32_t flashFailMask;
uint16_t restMv = 2960, loadedMv = 2540;  // a new cell on the simulator's model
uint32_t supplyReads, worstLoadUs, badLoads;
bool resetWasWatchdog;
bool romFits = true;
uint32_t romSum = 0x0B0072E0u;
uint8_t uid[8] = {0x12, 0x06, 0xca, 0x50, 0x6c, 0x54, 0x48, 0xab};  // a real board's
uint32_t imageSum = 0x1A2B3C4Du;
bool updaterOk = true;
bool usbHeld;
static uint64_t loadSince;
static bool loadOn;

static uint64_t nowTicks;
static bool wdOn;
static uint64_t lastFeed;
static bool irqs = true;

uint32_t nowMs() { return (uint32_t)(nowTicks / (HW_TICKS_PER_US * 1000)); }

static void checkWatchdog() {
  if (!wdOn) return;
  uint32_t gap = (uint32_t)((nowTicks - lastFeed) / (HW_TICKS_PER_US * 1000));
  if (gap > worstFeedGapMs) worstFeedGapMs = gap;
}

void reset() {
  nowTicks = 0;
  buttonScript = noButtons;
  vbusScript = noVbus;
  deadlineMs = 600000;
  worstFeedGapMs = 0;
  sleeps = sleptMs = timedSleeps = 0;
  idles = 0;
  idleForUs = HW_IDLE_US;
  idleTick = nullptr;
  sleepLimitMs = 600000;
  sleepStepMs = 1;
  sleeping = false;
  lsiScript = lsiConst;
  lsiNoisePpm = 0;
  lsiMeasures = 0;
  rtcAcc = 0;
  rtcAt = 0;
  rtcStart = HW_RTC_WRAP - 5 * 32768;  // comes round 5 s in: the wrap is always exercised
  eraseBytes(flash, sizeof(flash));
#if KC_API
  eraseBytes(lib, sizeof(lib));
#endif
  flashErases = flashWrites = 0;
  cutAfterOps = -1;
  flashDead = false;
  flashFailMask = 0;
  restMv = 2960;
  loadedMv = 2540;
  supplyReads = worstLoadUs = badLoads = 0;
  loadOn = false;
  resetWasWatchdog = false;
  romFits = true;
  romSum = 0x0B0072E0u;
  updaterOk = true;
  usbHeld = false;
  wdOn = false;
  irqs = true;
  memset(&hostRegs, 0, sizeof(hostRegs));
  memset(hostChip, 0, sizeof(hostChip));
}

/* Returns 0 = do it, 1 = tear it, 2 = power is gone. */
static int powerCut() {
  bool fail = flashFailMask & 1;
  flashFailMask >>= 1;
  if (fail) return 3;
  if (cutAfterOps < 0) return 0;
  if (cutAfterOps == 0) {
    cutAfterOps = -2;
    return 1;
  }
  if (cutAfterOps == -2) return 2;
  cutAfterOps--;
  return 0;
}

/* The LSI's cycles up to now, at the script's rate (sampled at each
   update: the tests' rates change slowly). */
static void rtcUpdate() {
  if (nowTicks <= rtcAt) return;
  rtcAcc += (double)(nowTicks - rtcAt) / (HW_TICKS_PER_US * 1e6) * lsiScript(nowMs());
  rtcAt = nowTicks;
}

static uint32_t rtcNow() {
  rtcUpdate();
  return (uint32_t)(((uint64_t)rtcAcc + rtcStart) % HW_RTC_WRAP);
}

}  // namespace host

using namespace host;

namespace hw {

void init() {}

/* Each look at the clock costs 10 us of virtual time, so busy-wait loops
   move time forward. */
uint64_t ticks() {
  nowTicks += 10 * HW_TICKS_PER_US;
  checkWatchdog();
  if (nowMs() > deadlineMs) {
    fprintf(stderr, "FAIL: still running at %u ms of virtual time\n", deadlineMs);
    exit(1);
  }
  return nowTicks;
}

uint32_t rtcCount() { return rtcNow(); }

void rtcSample(uint32_t& count, uint64_t& tick) {
  count = rtcNow();
  tick = nowTicks;
}

/* The rate as the chip's loop would count it over that many cycles: the
   true rate now, off by up to lsiNoisePpm, and the time it takes. */
uint32_t lsiMeasure(uint16_t cycles) {
  lsiMeasures++;
  double hz = lsiScript(nowMs());
  if (lsiNoisePpm) hz *= 1 + lsiNoisePpm * 1e-6 * (2.0 * rand() / RAND_MAX - 1);
  nowTicks += (uint64_t)(cycles / hz * HW_TICKS_PER_US * 1e6) + 30 * HW_TICKS_PER_US;
  return (uint32_t)(hz * 1000 + 0.5);
}

uint8_t buttons() { return buttonScript(nowMs()); }
bool vbus() { return vbusScript(nowMs()); }

void irqOff() { irqs = false; }
void irqOn() { irqs = true; }

/* The next interrupt comes within a slot or a pad chunk: 0.25 ms. A
   longer wait (idleFor over 1 ms: the radio's loops, 2026-11-20) goes on
   in more such steps, the test's world moving on at each (idleTick), until
   it says the board's radio woke it (the chip's hw_idleWake) or the wait
   is over; so is the default wait (HW_IDLE_US, 2 ms since Q18 step 7b)
   where a test's world ticks. Waits up to 1 ms, and every wait where none
   ticks, stay one step, as before: the games' tests were timed on that
   (run() starts a frame at next = now + FRAME_MS, scripts look at exact
   milliseconds; with the chip's 2-3 ms passes they drift, 2026-11-28).
   The chip's own spacing is measured on the simulator (frame_timing.mjs,
   cpu_profile.mjs, input_latency.mjs). */
void idle() {
  idles++;
  nowTicks += 250 * HW_TICKS_PER_US;
  if (idleForUs > 1000 && idleTick) {
    for (uint32_t waited = 250; waited < idleForUs; waited += 250) {
      if (idleTick()) break;
      nowTicks += 250 * HW_TICKS_PER_US;
    }
  }
}

void idleFine(bool on) { idleForUs = on ? 0 : HW_IDLE_US; }
void idleFor(uint32_t us) { idleForUs = us; }

static uint32_t keepWords[HW_KEEP_BYTES / 4];
uint32_t* keepArea() { return keepWords; }

bool sleepUntilChange(uint8_t mask, bool watchVbus, uint32_t wakeAfterCounts, bool) {
  if (irqs) {
    fprintf(stderr, "FAIL: sleepUntilChange with interrupts on\n");
    exit(1);
  }
  sleeps++;
  if (wakeAfterCounts) timedSleeps++;
  if (wakeAfterCounts && wakeAfterCounts < 33) wakeAfterCounts = 33;  // as the chip's
  uint8_t b0 = buttons() & mask;
  bool v0 = vbus();
  uint32_t start = nowMs();
  rtcUpdate();
  double wakeAt = rtcAcc + wakeAfterCounts;
  bool timed = false;
  sleeping = true;
  for (;;) {
    /* asleep: no watchdog; 1 ms steps (sleepStepMs: coarser for long
       untouched sleeps), the last one cut at the trigger's count */
    uint64_t step = (uint64_t)HW_TICKS_PER_US * 1000 * sleepStepMs;
    if (wakeAfterCounts) {
      double left = (wakeAt - rtcAcc) / lsiScript(nowMs()) * HW_TICKS_PER_US * 1e6;
      if (left < (double)step) step = left > 1 ? (uint64_t)left + 1 : 1;
    }
    nowTicks += step;
    rtcUpdate();
    if ((buttons() & mask) != b0 || (watchVbus && vbus() != v0)) break;
    if (wakeAfterCounts && rtcAcc >= wakeAt) {
      timed = true;
      break;
    }
    if (nowMs() - start > sleepLimitMs) {
      fprintf(stderr, "FAIL: slept %u ms with nothing to wake it\n", sleepLimitMs);
      exit(1);
    }
  }
  sleeping = false;
  sleptMs += nowMs() - start;
  return timed;
}

void watchdogFeed() {
  checkWatchdog();
  lastFeed = nowTicks;
}

void watchdogEnable(bool on) {
  checkWatchdog();
  wdOn = on;
  lastFeed = nowTicks;
}

const uint8_t* flashData() { return flash; }

#if KC_API
static bool inLib(uint32_t addr, uint32_t len) {
  return addr >= KC_LIB_BASE && addr <= KC_LIB_END && len <= KC_LIB_END - addr;
}
const uint8_t* libData(uint32_t addr) { return lib + (addr - KC_LIB_BASE); }
bool libErase(uint32_t addr) {
  if ((addr % 256) || !inLib(addr, 256) || flashDead) return false;
  flashErases++;
  eraseBytes(lib + (addr - KC_LIB_BASE), 256);
  return true;
}
int32_t libEraseSector(uint32_t addr) {
  if ((addr % 4096) || !inLib(addr, 4096) || flashDead) return -1;
  flashErases++;
  eraseBytes(lib + (addr - KC_LIB_BASE), 4096);
  return 1;
}
bool libWrite(uint32_t addr, const uint32_t* words, uint16_t nWords) {
  if ((addr & 3) || !inLib(addr, nWords * 4u) || flashDead) return false;
  flashWrites++;
  uint8_t* at = lib + (addr - KC_LIB_BASE);
  for (uint16_t i = 0; i < nWords; i++) {  // programs cells: only clears bits of what reads as written
    uint32_t was;
    memcpy(&was, at + 4 * i, 4);
    uint32_t key = ~HW_FLASH_ERASED, cells = was ^ key, want = words[i] ^ key, now = cells & want;
    uint32_t v = now ^ key;
    memcpy(at + 4 * i, &v, 4);
  }
  return true;
}
#endif

bool flashErasePage(uint16_t page) {
  if (page >= FLASH_PAGES || flashDead) return false;
  int cut = powerCut();
  if (cut >= 2) return false;
  flashErases++;
  uint8_t* p = flash + page * SAVE_PAGE_SIZE;
  if (cut == 1) {  // torn erase: half done, the rest left as it was
    eraseBytes(p, SAVE_PAGE_SIZE / 2);
    return false;
  }
  eraseBytes(p, SAVE_PAGE_SIZE);
  return true;
}

bool flashWrite(uint32_t offset, const uint32_t* words, uint16_t nWords) {
  if ((offset & 3) || offset > sizeof(flash) || nWords * 4u > sizeof(flash) - offset || flashDead) return false;
  int cut = powerCut();
  if (cut >= 2) return false;
  flashWrites++;
  uint16_t n = cut == 1 ? nWords / 2 : nWords;  // torn write: half the words
  for (uint16_t i = 0; i < n; i++) {
    uint32_t w;
    memcpy(&w, flash + offset + 4 * i, 4);
    const uint32_t key = ~HW_FLASH_ERASED;
    w = ((w ^ key) & (words[i] ^ key)) ^ key;  // programming only clears bits of the cells
    memcpy(flash + offset + 4 * i, &w, 4);
  }
  return cut == 0;
}

uint16_t supplyMv() {
  static const uint32_t LINE[N_LINES] = LINE_PINS;
  int nHigh = 0, nOut = 0;
  for (uint32_t p : LINE) {
    bool b = PIN_IS_B(p);
    if ((b ? R32_PB_DIR : R32_PA_DIR) & PIN_BIT(p)) {
      nOut++;
      if ((b ? R32_PB_OUT : R32_PA_OUT) & PIN_BIT(p)) nHigh++;
    }
  }
  bool high = nHigh > 0;
  if (high && (nHigh != 1 || nOut != N_LINES)) badLoads++;
  nowTicks += 35 * HW_TICKS_PER_US;
  supplyReads++;
  if (high && !loadOn) loadSince = nowTicks;
  if (high) {
    uint32_t us = (uint32_t)((nowTicks - loadSince) / HW_TICKS_PER_US);
    if (us > worstLoadUs) worstLoadUs = us;
  }
  loadOn = high;
  return high ? loadedMv : restMv;
}

/* Under the scan: the cell under the picture's load, taken here as
   loadedMv (restMv with the scan off); none of the load test's
   bookkeeping, and no time. */
uint16_t supplyMvRunning() { return R8_TMR0_INTER_EN ? loadedMv : restMv; }

bool watchdogReset() { return resetWasWatchdog; }

uint32_t entropy() { return 12345; }

uint32_t romBootloaderSum() { return romSum; }

bool romBootloaderFits() { return romFits; }

void enterRomBootloader() { throw Bootloader(); }

void enterDrive() { throw Drive(); }

void restart() { throw Restart(); }

bool updaterReady() { return updaterOk; }

void runUpdater(uint32_t length, uint32_t sum, uint32_t family) { throw Update{length, sum, family}; }

void uid(uint8_t out[8]) { memcpy(out, host::uid, 8); }

uint32_t imageSum() { return host::imageSum; }

void powerCycle(uint16_t ms) { throw PowerCycle{ms}; }

}  // namespace hw
