#include "brand.h"

#include "battery.h"
#include "display.h"
#include "engine.h"
#include "gfx.h"
#include "icons.h"
#include "input.h"
#include "jingle_tables.h"
#include "power.h"
#include "ring.h"
#include "sound.h"
#include "timers.h"
#include "wall.h"

namespace brand {

/* The face's parts (KeyChaininoFace in icons.cpp): the dot, the smile's
   corners and its bottom, from the middle outwards. */
#define DOT_Y 4
#define MOUTH_Y 7
#define CORNER_Y 6

/* The sounds: jingle_tables.h, made by tools/jingle_tables.mjs from the
   listening page (docs/jingles.html). Since 2026-11-14 "Sparkle": twinkles
   coming faster up to D8 at the hello (0.49 s, inside the face's 0.87 s), and
   falling further apart to C7 at the goodbye (0.50 s from 0.12 s in, done
   before the sleep stops the piezo at 0.8 s). The earlier arpeggio jingles
   are in firmware/archive/jingles-2026-11-14-before-modem/. */

static void dot(uint8_t v) {
  gfx::px(5, DOT_Y, v);
  gfx::px(6, DOT_Y, v);
}

/* The smile drawn to step 0..3: the middle two, the next two, the corners. */
static void smile(uint8_t steps, uint8_t newest) {
  for (uint8_t s = 0; s < steps && s < 3; s++) {
    uint8_t v = s + 1 == steps ? newest : BR_MAX;
    if (s < 2) {
      gfx::px((int8_t)(5 - s), MOUTH_Y, v);
      gfx::px((int8_t)(6 + s), MOUTH_Y, v);
    } else {
      gfx::px(3, CORNER_Y, v);
      gfx::px(8, CORNER_Y, v);
    }
  }
}

/* Show the picture for ms; true if a new press asks to skip. */
static bool hold(uint16_t ms) {
  display::flush();
  uint32_t t0 = millis();
  while (millis() - t0 < ms) {
    input::poll();
    if (input::pressed(BTN_ALL)) return true;
  }
  return false;
}

bool hello() {
  input::flush();  // the wake gesture is still down: it doesn't skip
  display::setFade(256);
  jingleHello();
  bool skip = false;
  for (uint8_t v = 1; v <= BR_MAX && !skip; v++) {  // the dot fades in
    gfx::clear();
    dot(v);
    skip = hold(35);
  }
  if (!skip) {  // a wink
    gfx::clear();
    skip = hold(90);
  }
  for (uint8_t s = 1; s <= 3 && !skip; s++) {  // the smile, from the middle
    gfx::clear();
    dot(BR_MAX);
    smile(s, BR_BRIGHT);
    skip = hold(70);
  }
  if (!skip) {
    gfx::clear();
    gfx::drawIconP(KeyChaininoFace);
    skip = hold(320);
  }
  input::flush();
  gfx::clear();
  display::flush();
  return skip;
}

#define TIME_AT_WAKE_MS 1500

/* The CLOCK card's "time at wake" (after the face,
   only if switched on): HH over MM for a moment, any press skips. */
static void timeAtWake() {
  if (!(timers::settings().flags & TS_SHOW_AT_WAKE) || !wall::isSet()) return;
  wall::Date d;
  wall::split(wall::now(), d);
  gfx::clear();
  ring::drawTime(d.hour, d.minute, BR_MAX);
  hold(TIME_AT_WAKE_MS);
  gfx::clear();
  display::flush();
}

void wake() {
  power::sleepUntilWake();
  if (!hello()) timeAtWake();  // a press that skipped the face skips the time too
  input::flush();
  power::greeted();  // left alone from here for WAKE_QUIET_MS: asleep again (power.h)
}

void goodbye() {
  sound::stop();
  gfx::clear();
  gfx::drawIconP(KeyChaininoFace);
  display::setFade(0);
  engine::fadeTo(256, 120);
  jingleGoodbye();
  engine::wait(160);
  gfx::clear();  // a wink
  smile(3, BR_MAX);
  display::flush();
  engine::wait(100);
  gfx::drawIconP(KeyChaininoFace);
  display::flush();
  engine::wait(60);
  engine::fadeTo(0, 360);
  gfx::clear();
  display::flush();
  display::setFade(256);
  /* The cell ran low while the board was on (battery::watch()): an empty
     battery, twice, before the dark. Silent. */
  if (battery::sawLow()) {
    for (uint8_t i = 0; i < 2; i++) {
      battery::draw(BR_MAX);
      display::flush();
      engine::wait(220);
      gfx::clear();
      display::flush();
      engine::wait(130);
    }
  }
}

void sleep() {
  goodbye();
  wake();
}

}  // namespace brand
