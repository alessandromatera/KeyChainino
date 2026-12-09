/*
 * test_main.cpp — the harness's helpers and main(): runs every KC_TEST
 * (see tests.h) in registration order.
 */
#include "tests.h"
#include "usblink.h"
#include "ring.h"
#include "timers.h"
#include "wall.h"

int failures = 0;

/* ---------------------------------------------------------------- *
 *  Registry                                                         *
 * ---------------------------------------------------------------- */

struct Entry {
  const char* name;
  TestFn fn;
};
#define MAX_TESTS 1000
static Entry* entries() {
  static Entry e[MAX_TESTS];
  return e;
}
static int nEntries;
static bool overflow;

TestReg::TestReg(const char* name, TestFn fn) {
  if (nEntries < MAX_TESTS) entries()[nEntries++] = {name, fn};
  else overflow = true;  // reported by main(): a test must never be dropped silently
}

/* ---------------------------------------------------------------- *
 *  Scripts                                                          *
 * ---------------------------------------------------------------- */

static Seg segs[64];
static int nSegs;
static uint32_t vbusFrom = 0xFFFFFFFF;

static uint8_t segScript(uint32_t ms) {
  uint8_t b = 0;
  for (int i = 0; i < nSegs; i++) {
    if (ms >= segs[i].from && ms < segs[i].to) b |= segs[i].b;
  }
  return b;
}
static bool vbusScript(uint32_t ms) { return ms >= vbusFrom; }

void script(std::initializer_list<Seg> s) {
  nSegs = 0;
  for (const Seg& g : s) {
    if (nSegs < 64) segs[nSegs++] = g;
  }
  host::buttonScript = segScript;
  vbusFrom = 0xFFFFFFFF;
  host::vbusScript = vbusScript;
}

void scriptVbusFrom(uint32_t ms) {
  vbusFrom = ms;
  host::vbusScript = vbusScript;
}

void boot() {
  host::reset();
  memset(engine::pool, 0, POOL_BYTES);  // a fresh chip's zeroed RAM: nobody's variables in the pool
  engine::dropPool();
  input::hostReset();     // no press left over from the last test
  input::markActivity();  // time 0, as a fresh chip's zeroed RAM has it
  display::begin();
  display::setFade(256);  // as a fresh chip (a dimmed menu of the last test must not reach this one)
  power::hostReset();     // never slept yet
  usblink::hostReset();   // the USB link off (test_usblink.cpp switches it on)
  sound::begin();
  save::begin(engine::numGames());
  wall::hostReset();    // the clock unset, the trim 0, the RTC as at power-on (host::reset)
  timers::hostReset();  // nothing armed; the settings from the (blank) flash
  ring::rung = 0;
  ring::lastAtMs = 0;
  ring::lastAnswer = ring::MISSED;
  power::begin();
  menu::begin();
}

/* ---------------------------------------------------------------- *
 *  Games                                                            *
 * ---------------------------------------------------------------- */

uint8_t thumb;
static uint8_t thumbScript(uint32_t) { return thumb; }

void start(const GameDef& g, uint32_t seed) {
  boot();
  thumb = 0;
  host::buttonScript = thumbScript;
  engine::score = 0;
  randomSeed(seed);
  input::flush();
  gfx::clear();
  engine::onLeave = nullptr;
  engine::claimPool(g);  // as the engine does before every round
  g.reset();
}

uint8_t run(const GameDef& g, uint32_t ms) {
  uint32_t end = host::nowMs() + ms;
  uint32_t next = host::nowMs();
  while (host::nowMs() < end) {
    input::poll();
    uint32_t now = host::nowMs();
    if (now >= end) break;  // run(g, 20) is one frame, as in the engine
    if ((int32_t)(now - next) >= 0) {
      next = now + FRAME_MS;
      uint8_t r = g.frame();
      if (r != GAME_ON) return r;
    }
  }
  return GAME_ON;
}

uint8_t tap(const GameDef& g, uint8_t btn, uint32_t holdMs, uint32_t afterMs) {
  thumb = btn;
  uint8_t r = run(g, holdMs);
  thumb = 0;
  return r != GAME_ON ? r : run(g, afterMs);
}

int8_t gameIndex(const char* name) {
  for (uint8_t i = 0; i < engine::numGames(); i++) {
    if (strcmp(engine::game(i).name, name) == 0) return (int8_t)i;
  }
  return -1;
}

const GameDef& gameNamed(const char* name) {
  int8_t i = gameIndex(name);
  CHECK(i >= 0, "no game named %s", name);
  return engine::game(i < 0 ? 0 : (uint8_t)i);
}

Box box(uint8_t minV, uint8_t maxV, int y0, int y1) {
  Box b = {99, 99, -1, -1, 0};
  for (int y = y0; y <= y1; y++) {
    for (int x = 0; x < MATRIX_W; x++) {
      uint8_t v = gfx::get((int8_t)x, (int8_t)y);
      if (v < minV || v > maxV) continue;
      b.n++;
      if (x < b.x0) b.x0 = x;
      if (x > b.x1) b.x1 = x;
      if (y < b.y0) b.y0 = y;
      if (y > b.y1) b.y1 = y;
    }
  }
  return b;
}

uint64_t drainSound(uint32_t maxSteps) {
  uint64_t ticks = 0;
  for (uint32_t i = 0; i < maxSteps && R8_TMR1_INTER_EN; i++) {
    ticks += R32_TMR1_CNT_END;
    sound::timerStep();
  }
  return ticks;
}

int main(int argc, char** argv) {
  if (overflow) {
    printf("FAIL: more than %d tests: raise MAX_TESTS in test_main.cpp\n", MAX_TESTS);
    return 1;
  }
  const char* only = argc > 1 ? argv[1] : NULL;  // make test T=name runs one
  for (int i = 0; i < nEntries; i++) {
    if (only && !strstr(entries()[i].name, only)) continue;
    printf("%s\n", entries()[i].name);
    entries()[i].fn();
  }
  int ran = 0;
  for (int i = 0; i < nEntries; i++) ran += !only || strstr(entries()[i].name, only);
  if (failures) {
    printf("%d failures in %d tests\n", failures, ran);
    return 1;
  }
  printf("all passed: %d tests\n", ran);
  return 0;
}
