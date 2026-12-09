#include "sys.h"

#include "hw.h"

/* Time comes from the free-running SysTick. Like millis() on the 328P it
   stands still while the chip sleeps. millis() is called several times a
   pass of the main loop, so it and hw::ticks() run from RAM (KC_RAM). */
/* The tick count is 64 bits and a 64-bit divide is a library routine in
   flash (__udivdi3: a sixth of the menu's loop, 2026-11-15). Long division
   in 16-bit digits with the core's own divider gives the same low 32 bits
   of ticks / 2000. */
KC_RAM uint32_t millis() {
  const uint32_t d = HW_TICKS_PER_US * 1000u;
  static_assert(HW_TICKS_PER_US * 1000u < 65536, "a remainder and 16 more bits must fit a word");
  uint64_t t = hw::ticks();
  uint32_t lo = (uint32_t)t;
  uint32_t a = (((uint32_t)(t >> 32) % d) << 16) | (lo >> 16);
  uint32_t b = ((a % d) << 16) | (lo & 0xFFFF);
  return ((a / d) << 16) + b / d;
}

KC_RAM uint32_t micros() { return (uint32_t)(hw::ticks() / HW_TICKS_PER_US); }

void delayMicroseconds(uint32_t us) {
  uint64_t end = hw::ticks() + (uint64_t)us * HW_TICKS_PER_US;
  while ((int64_t)(hw::ticks() - end) < 0) {
  }
}

/* Blocking effects chain delays (death flashes, then the outro face), so
   delay() feeds the watchdog as input::poll() does. A real hang — a stray
   loop, the fault handler — calls neither. delayMicroseconds() stays a
   busy wait: it's used with interrupts off. */
void delay(uint32_t ms) {
  uint64_t end = hw::ticks() + (uint64_t)ms * 1000 * HW_TICKS_PER_US;
  while ((int64_t)(hw::ticks() - end) < 0) {
    hw::watchdogFeed();
    hw::idle();  // the core waits (2-3 ms, hw.h): the delay ends up to that much late
  }
}

/* avr-libc's do_random(): x(n+1) = 16807 * x(n) mod (2^31 - 1), computed
   with Schrage's method; the 0 seed is mapped away. */
static unsigned long rngState = 1;

static long nextRandom() {
  long x = (long)rngState;
  if (x == 0) x = 123459876;
  long hi = x / 127773;
  long lo = x % 127773;
  x = 16807 * lo - 2836 * hi;
  if (x < 0) x += 0x7FFFFFFF;
  rngState = (unsigned long)x;
  return x;
}

void randomSeed(unsigned long seed) {
  if (seed != 0) rngState = seed;
}

long random(long howbig) {
  if (howbig == 0) return 0;
  return nextRandom() % howbig;
}

long random(long howsmall, long howbig) {
  if (howsmall >= howbig) return howsmall;
  return random(howbig - howsmall) + howsmall;
}

extern "C" char* utoa(unsigned value, char* buf, int radix) {
  char tmp[33];
  int n = 0;
  do {
    unsigned d = value % (unsigned)radix;
    tmp[n++] = (char)(d < 10 ? '0' + d : 'a' + d - 10);
    value /= (unsigned)radix;
  } while (value);
  for (int i = 0; i < n; i++) buf[i] = tmp[n - 1 - i];
  buf[n] = 0;
  return buf;
}
