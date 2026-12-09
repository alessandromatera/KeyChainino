/*
 * tests.h — the host tests' harness (make test).
 *
 * Any file in test/ may define tests with KC_TEST(name) { ... }; they run in
 * file and line order, and test_main.cpp prints the failures. Each game
 * keeps its own control tests in test/test_game_<name>.cpp.
 *
 * Built with AddressSanitizer and UBSan against the shared sources, with
 * hw.h swapped for test/hw_host.cpp (virtual time, scripted buttons and
 * USB, emulated DataFlash).
 */
#ifndef KC_TESTS_H
#define KC_TESTS_H

#include <initializer_list>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "display.h"
#include "engine.h"
#include "gfx.h"
#include "host.h"
#include "input.h"
#include "menu.h"
#include "power.h"
#include "save.h"
#include "sound.h"

extern int failures;

#define CHECK(cond, ...)                              \
  do {                                                \
    if (!(cond)) {                                    \
      failures++;                                     \
      printf("  FAIL %s:%d: ", __FILE__, __LINE__);   \
      printf(__VA_ARGS__);                            \
      printf("\n");                                   \
    }                                                 \
  } while (0)

typedef void (*TestFn)();
struct TestReg {
  TestReg(const char* name, TestFn fn);
};
#define KC_TEST(name)                          \
  static void test_##name();                   \
  static TestReg reg_##name(#name, test_##name); \
  static void test_##name()

/* ---------------------------------------------------------------- *
 *  Scripted buttons: segments of time with buttons down             *
 * ---------------------------------------------------------------- */

struct Seg {
  uint32_t from, to;  // ms, [from, to)
  uint8_t b;
};
void script(std::initializer_list<Seg> s);
void scriptVbusFrom(uint32_t ms);  // USB plugged in from this time on

/* A fresh board: time 0, blank flash, the display, sound, saves and
   power started. */
void boot();

/* ---------------------------------------------------------------- *
 *  Driving a game directly: a test thumb on the real input + frame() *
 * ---------------------------------------------------------------- */

extern uint8_t thumb;  // the buttons the test holds now

/* boot(), seed the random generator, and reset the game. */
void start(const GameDef& g, uint32_t seed = 1);

/* Poll and step frames for ms of virtual time, one every FRAME_MS from
   the first (run(g, 20) is one frame, run(g, 100) five); returns the first
   result that isn't GAME_ON, or GAME_ON. */
uint8_t run(const GameDef& g, uint32_t ms);

/* Hold btn for holdMs, then nothing for afterMs. */
uint8_t tap(const GameDef& g, uint8_t btn, uint32_t holdMs = 60, uint32_t afterMs = 40);

/* A game by its menu name ("BRICKS"); fails the test if it's missing. */
const GameDef& gameNamed(const char* name);
int8_t gameIndex(const char* name);

/* Bounding box of the pixels at levels minV..maxV, in rows y0..y1. */
struct Box {
  int x0, y0, x1, y1, n;
  int w() const { return x1 - x0 + 1; }
  int h() const { return y1 - y0 + 1; }
};
Box box(uint8_t minV, uint8_t maxV = BR_MAX, int y0 = 0, int y1 = MATRIX_H - 1);

/* Run the sound ISR until both channels end (or n steps); returns the
   virtual ticks it covered. */
uint64_t drainSound(uint32_t maxSteps = 2000000);

#endif
