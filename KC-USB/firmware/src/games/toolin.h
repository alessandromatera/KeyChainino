/*
 * toolin.h — what the time cards (CLOCK, TIMER, ALARM) share:
 * the buttons as a frame sees them, and a one-line scroller that never blocks.
 *
 * ToolIn lives in each card's Pool (a struct with no initialisers). open()
 * at the card's reset(); read() once a frame. Then, for this frame:
 *   pr / rel / rep   the buttons pressed, let go, repeated (the D-pad)
 *   phys             the buttons down now, but those still to be lifted
 *   aTap / bTap      B or A let go cleanly: neither came down while the
 *                    other was, so the engine's exit gesture (B + A held)
 *                    never fires either (as game_badge.cpp does it)
 * A button held when the card opened (ign) counts only after it is lifted.
 * aLong(ms) is true once, when A has been held that long alone (B + A never).
 *
 * Say is the scroller: say(P) copies a PROGMEM message (or sayRam() a RAM
 * one) and scrolls it once at BR_HIGH; step() advances it a frame and returns
 * true while it runs: the card draws nothing meanwhile. A press ends it at once
 * and acts as it would have.
 */
#ifndef KC_TOOLIN_H
#define KC_TOOLIN_H

#include "engine.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"
#include "text.h"

struct ToolIn {
  uint8_t ign, pr, rel, rep, phys;
  bool aS, aT, bS, bT;  // A / B went down alone / was touched by the other
  bool aTap, bTap;

  void open() {
    ign = input::buttons();
    aS = aT = bS = bT = false;
    aTap = bTap = false;
  }

  void read() {
    pr = rel = rep = 0;
    uint8_t held = input::buttons();
    for (uint8_t i = 0; i < 6; i++) {
      uint8_t b = (uint8_t)(1 << i);
      if (input::pressed(b)) pr |= b;
      if (input::released(b)) rel |= b;
      if (input::repeated(b)) rep |= b;
    }
    pr &= (uint8_t)~ign;
    rel &= (uint8_t)~ign;
    rep &= (uint8_t)~ign;
    ign &= held;
    phys = (uint8_t)(held & ~ign);
    if (pr & BTN_B) {
      bS = true;
      bT = (phys & BTN_A) != 0;
    }
    if (pr & BTN_A) {
      aS = true;
      aT = (phys & BTN_B) != 0;
    }
    if (bS && (phys & BTN_A)) bT = true;  // B + A: nothing of either
    if (aS && (phys & BTN_B)) aT = true;
    aTap = bTap = false;
    if (rel & BTN_A) {
      aTap = aS && !aT;
      aS = false;
    }
    if (rel & BTN_B) {
      bTap = bS && !bT;
      bS = false;
    }
    if (!(phys & BTN_A) && !(rel & BTN_A)) aS = false;
    if (!(phys & BTN_B) && !(rel & BTN_B)) bS = false;
  }

  bool aLong(uint16_t ms) {
    if (aS && !aT && (phys & BTN_A) && !(phys & BTN_B) && input::heldMs(BTN_A) >= ms) {
      aS = false;  // its release is no tap
      return true;
    }
    return false;
  }
  /* The A hold's progress, 0..ms (for a bar). */
  uint16_t aHeld(uint16_t ms) const {
    if (!(aS && !aT && (phys & BTN_A) && !(phys & BTN_B))) return 0;
    uint16_t h = input::heldMs(BTN_A);
    return h > ms ? ms : h;
  }
};

struct Say {
  char msg[32];
  uint8_t acc;
  bool on;

  void sayRam() {  // msg is filled
    gfx::clear();
    text::startR(msg, BR_HIGH);
    acc = 0;
    on = true;
  }
  void say(const char* p) {
    uint8_t i = 0;
    while (i < sizeof(msg) - 1) {
      char c = (char)pgm_read_byte(p + i);
      if (!c) break;
      msg[i++] = c;
    }
    msg[i] = 0;
    sayRam();
  }
  void stop() {
    if (on) text::stop();
    on = false;
  }
  /* One frame of the scroll; true while it runs. */
  bool step() {
    if (!on) return false;
    acc = (uint8_t)(acc + FRAME_MS);
    while (acc >= TEXT_STEP_MS) {
      acc = (uint8_t)(acc - TEXT_STEP_MS);
      if (!text::step()) {
        on = false;
        gfx::clear();
        return false;
      }
    }
    return true;
  }
  /* Append at msg + n (RAM text for the date, the times). */
  static uint8_t putc_(char* m, uint8_t n, char c) {
    if (n < 31) m[n++] = c;
    m[n] = 0;
    return n;
  }
  static uint8_t puts_(char* m, uint8_t n, const char* p) {  // PROGMEM
    for (uint8_t i = 0; pgm_read_byte(p + i); i++) n = putc_(m, n, (char)pgm_read_byte(p + i));
    return n;
  }
  static uint8_t putn(char* m, uint8_t n, uint32_t v, uint8_t digits = 0) {  // at least `digits` digits
    char t[10];
    uint8_t k = 0;
    do {
      t[k++] = (char)('0' + v % 10);
      v /= 10;
    } while (v);
    while (k < digits) t[k++] = '0';
    while (k) n = putc_(m, n, t[--k]);
    return n;
  }
};

/* ---- shared sound and drawing ---- */

static const Sfx FX_TOOL_DONE[] PROGMEM = {{2200, 2200, 45, SFX_TONE}, {0, 0, 10, 0},
                                           {2900, 2900, 45, SFX_TONE}, {0, 0, 10, 0},
                                           {3500, 3500, 90, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_TOOL_BUZZ[] PROGMEM = {{800, 400, 150, SFX_NOISE}, {0, 0, 0, 0}};
static const Sfx FX_TOOL_DOWN[] PROGMEM = {{3200, 900, 220, SFX_TONE}, {0, 0, 0, 0}};

/* A two-digit number on the picture's top (a) or bottom (b) half, in ring::drawTime's places; 0: not drawn. */
static inline void toolNums(uint8_t a, uint8_t b, uint8_t va, uint8_t vb) {
  if (va) {
    gfx::digit(2, 0, a / 10, va);
    gfx::digit(7, 0, a % 10, va);
  }
  if (vb) {
    gfx::digit(2, 6, b / 10, vb);
    gfx::digit(7, 6, b % 10, vb);
  }
}
/* Two dashes in the digits' places: not known. */
static inline void toolDashes(uint8_t v) {
  for (uint8_t i = 0; i < 2; i++) {
    gfx::hline(2, 4, (int8_t)(2 + 6 * i), v);
    gfx::hline(7, 9, (int8_t)(2 + 6 * i), v);
  }
}

#endif
