#include "selftest.h"

#include "display.h"
#include "gfx.h"
#include "hw.h"
#include "input.h"
#include "text.h"

namespace selftest {

/* Up held, and no other button. */
static bool chord() { return hw::buttons() == BTN_UP; }

bool requested(bool watchdogReset) {
  if (watchdogReset || !chord()) return false;
  delay(30);
  return chord();
}

static char hexDigit(uint8_t v) { return "0123456789ABCDEF"[v & 15]; }

/* The board's IDs, once, as INFO gives them (usblink.h): "FW 3D3B0E87 ID 8C21 0A1B 2C3D 4E5F",
   the image's sum (FW -: no image sum) and the chip's 16-digit unique ID in fours, its first
   four the board's name. Up still held from the start doesn't skip it; a new press does. */
static void showIds() {
  char t[40];
  char* p = t;
  *p++ = 'F'; *p++ = 'W'; *p++ = ' ';
  uint32_t img = hw::imageSum();
  if (img) {
    for (int8_t i = 7; i >= 0; i--) *p++ = hexDigit((uint8_t)(img >> (4 * i)));
  } else {
    *p++ = '-';
  }
  *p++ = ' '; *p++ = 'I'; *p++ = 'D';
  uint8_t u[8];
  hw::uid(u);
  for (uint8_t i = 0; i < 8; i++) {
    if (!(i & 1)) *p++ = ' ';
    *p++ = hexDigit(u[i] >> 4);
    *p++ = hexDigit(u[i]);
  }
  *p = 0;
  gfx::clear();
  display::flush();
  text::startR(t, BR_MAX);
  uint32_t last = millis();
  bool upFree = false;  // Up, held from the start, counts only once it has been let go (the pin)
  while (text::active()) {
    input::poll();  // feeds the watchdog
    if (!(hw::buttons() & BTN_UP)) upFree = true;
    if (!upFree) input::pressed(BTN_UP);  // Up's first edge, as input sees it settle: dropped
    if (input::pressed(BTN_ALL)) break;   // no flush: Up held still lights the test after
    if (millis() - last >= TEXT_STEP_MS) {
      last += TEXT_STEP_MS;
      text::step();
    }
  }
  text::stop();
  gfx::clear();
  display::flush();
}

void run() {
  display::setFade(256);
  showIds();
  uint32_t lastDown = millis();
  int8_t shown = -1;  // what the matrix shows: -1 nothing drawn yet, 0 off, 1 all on
  for (;;) {
    input::poll();  // waits for the next interrupt, feeds the watchdog
    bool down = input::buttons() != 0;
    if (down) lastDown = millis();
    else if (millis() - lastDown >= SELFTEST_IDLE_MS) break;
    if ((int8_t)down != shown) {
      if (down) gfx::fillAll(BR_MAX);
      else gfx::clear();
      display::flush();
      shown = (int8_t)down;
    }
  }
  gfx::clear();
  display::flush();
  input::flush();  // the last press doesn't reach the menu
}

}  // namespace selftest
