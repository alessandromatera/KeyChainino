#include "ring.h"

#include "display.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace ring {

#define GAP_SLOW_MS 1000
#define GAP_FAST_MS 150
#define REDRAW_MS 20

uint16_t gapMs(uint32_t t) {
  if (t >= RING_FAST_MS) return GAP_FAST_MS;
  return (uint16_t)(GAP_SLOW_MS - (uint32_t)(GAP_SLOW_MS - GAP_FAST_MS) * t / RING_FAST_MS);
}

/* A bell: the dome rows 1-7, the rim row 8, the clapper row 10. */
static const uint16_t BELL[] PROGMEM = {
    0b000001100000, 0b000011110000, 0b000111111000, 0b000111111000,
    0b000111111000, 0b001111111100, 0b001111111100, 0b011111111110,
    0b011111111110, 0b000000000000, 0b000001100000, 0b000000000000,
};

void drawBell(uint8_t v) { gfx::drawIconP(BELL, v, 0, 0); }

void drawTime(uint8_t hour, uint8_t minute, uint8_t v) {
  gfx::digit(2, 0, hour / 10, v);
  gfx::digit(7, 0, hour % 10, v);
  gfx::digit(2, 6, minute / 10, v);
  gfx::digit(7, 6, minute % 10, v);
}

#ifdef KC_HOST
uint32_t rung;
Answer lastAnswer;
uint32_t lastAtMs;
#endif

Answer run(void (*draw)(bool lit), void (*after)(Answer)) {
#ifdef KC_HOST
  rung++;
  lastAtMs = millis();
#endif
  static uint8_t saved[MATRIX_W * MATRIX_H];
  memcpy(saved, display::fb, sizeof(saved));
  uint16_t fade = display::fade();
  bool paused = sound::musicPaused();
  sound::pauseMusic(true);  // a game's tune stands still underneath (an effect playing is dropped)
  sound::keepMusic();
  uint8_t vol = sound::volume();
  sound::setVolume(VOL_HIGH);
  display::setFade(256);
  input::flush();  // what is down now (a player mid-game) must be lifted to count

  Answer ans = MISSED;
  uint32_t t0 = millis(), due = t0, drawn = t0 - REDRAW_MS, aAt = 0;
  uint8_t beeps = 0;  // of this group, sounded
  bool lit = false, aDown = false;
  for (;;) {
    input::poll();
    uint32_t now = millis();
    if (now - t0 >= RING_MS) break;
    if (input::pressed(BTN_ALL & ~BTN_A)) {
      ans = PRESSED;
      break;
    }
    if (input::pressed(BTN_A)) {
      aDown = true;
      aAt = now;
    }
    if (aDown) {
      if (!input::held(BTN_A)) {
        ans = PRESSED;
        break;
      }
      if (now - aAt >= RING_HOLD_MS) {
        ans = HELD;
        break;
      }
    }
    if ((int32_t)(now - due) >= 0) {
      if (beeps < 4) {
        sound::tone(RING_HZ, RING_BEEP_MS);
        beeps++;
        lit = true;
        due = now + 2 * RING_BEEP_MS;
      } else {
        beeps = 0;
        lit = false;
        due = now + gapMs(now - t0);
      }
    }
    if (now - drawn >= REDRAW_MS) {
      drawn = now;
      gfx::clear();
      draw(lit);
      display::flush();
    }
  }

  sound::stop();
#ifdef KC_HOST
  lastAnswer = ans;
#endif
  if (after) after(ans);
  sound::stop();
  sound::setVolume(vol);
  sound::restoreMusic();
  if (!paused) sound::pauseMusic(false);
  memcpy(display::fb, saved, sizeof(saved));
  display::setFade(fade);
  display::flush();
  input::flush();  // the answer's button, still down, means nothing to what comes back
  return ans;
}

}  // namespace ring
