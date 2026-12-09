#include "battery.h"

#include "display.h"
#include "gfx.h"
#include "hw.h"
#include "radio.h"

namespace battery {

static uint16_t lowest;
static uint32_t watchAt;

/* The reading itself, twice a second: kept out of line (and in flash), so that
   input::poll(), which runs from RAM at every pass, holds only the time check. */
static __attribute__((noinline)) void sample() {
  if (hw::vbus() || !display::running()) return;  // the LDO feeds the chip; or nothing is lit
#if KC_RADIO
  if (radio::isOn()) return;  // a reading takes some 50 us: not while the radio's answers are timed
#endif
  uint16_t mv = hw::supplyMvRunning();
  if (mv && (!lowest || mv < lowest)) lowest = mv;
}

void watch(uint32_t nowMs) {
  if ((int32_t)(nowMs - watchAt) < 0) return;
  watchAt = nowMs + BATT_WATCH_MS;
  sample();
}

void watchReset() {
  lowest = 0;
  watchAt = millis() + BATT_WATCH_MS;
}

bool sawLow() { return lowest && lowest < BATT_LOW_SEEN_MV; }
uint16_t lowestMv() { return lowest; }

char* voltsText(char* s, uint16_t mv) {
  uint16_t cv = (uint16_t)((mv + 5) / 10);
  *s++ = (char)('0' + cv / 100 % 10);
  *s++ = '.';
  *s++ = (char)('0' + cv / 10 % 10);
  *s++ = (char)('0' + cv % 10);
  *s++ = 'V';
  *s = 0;
  return s;
}

void draw(uint8_t outline, int8_t oy) {
  gfx::rect(0, (int8_t)(3 + oy), 10, 6, outline);
  gfx::vline(10, (int8_t)(5 + oy), (int8_t)(6 + oy), outline);  // the + cap
}

}  // namespace battery
