#include "power.h"

#include "battery.h"
#include "display.h"
#include "hw.h"
#include "gfx.h"
#include "input.h"
#include "kcboot.h"
#include "sound.h"
#include "timers.h"
#include "usblink.h"
#include "wall.h"

namespace power {

#define WAKE_HOLD_MS 300  // the wake chord must stay down this long

static bool usbWas;
static bool woke;             // sleepUntilWake() has returned at least once
static uint32_t wakePresses;  // input::pressCount() then
static uint32_t greetedAt;    // when the greeting after it was over

void greeted() { greetedAt = millis(); }

bool leftAloneSinceWake() {
  return woke && !hw::vbus() && input::pressCount() == wakePresses && millis() - greetedAt >= WAKE_QUIET_MS;
}

static bool refused;  // B + USB met a bootloader the jump isn't written for: the cross is due
#ifdef KC_HOST
uint32_t refusals;
void hostReset() {
  woke = false;
  refused = false;
}
#endif

/* B held: the ROM bootloader, if it is the build the jump is written for
   (hw::romBootloaderFits). Another one and the jump could land anywhere and
   hang the board: no jump, and a cross once the screen runs (service()).
   Down held, in a build behind our bootloader (KC_BOOT): its drive, unless
   Up is down too (Up at the start is the factory self-test's button,
   selftest.h; the bootloader's start-up keeps the same rule). B wins if both are down. noinline: kept in flash, out of input::poll()'s RAM
   copy. */
__attribute__((noinline)) static void rescueIfAsked(uint8_t b) {
  if (b & BTN_B) {
    if (hw::romBootloaderFits()) hw::enterRomBootloader();
    refused = true;
    return;
  }
  if (KC_BOOT && (b & (BTN_DOWN | BTN_UP)) == BTN_DOWN) hw::enterDrive();
}

/* The cross for REFUSED_MS over whatever was on the screen, then the
   screen as it was. Blocking, the watchdog fed. noinline: service() is
   inlined into input::poll(), which runs from RAM, and this needn't (nor
   its 144-byte copy of the screen on every poll's stack). */
#define REFUSED_MS 1500
__attribute__((noinline)) static void showRefused() {
  uint8_t saved[MATRIX_W * MATRIX_H];
  memcpy(saved, display::fb, sizeof(saved));
  gfx::clear();
  gfx::line(2, 2, MATRIX_W - 3, MATRIX_H - 3, BR_MAX);
  gfx::line(MATRIX_W - 3, 2, 2, MATRIX_H - 3, BR_MAX);
  display::flush();
  for (uint16_t i = 0; i < REFUSED_MS / 10; i++) {
    hw::watchdogFeed();
    delay(10);
  }
  memcpy(display::fb, saved, sizeof(saved));
  display::flush();
#ifdef KC_HOST
  refusals++;
#endif
}

void begin() {
  usbWas = hw::vbus();
  if (usbWas) rescueIfAsked(hw::buttons());
}

void service() {
  bool v = hw::vbus();
  if (v && !usbWas) rescueIfAsked(hw::buttons());
  usbWas = v;
  if (refused && display::running()) {
    refused = false;
    showRefused();
  }
}

static bool wakeHeld(uint8_t b) { return (b & WAKE_BUTTONS) == WAKE_BUTTONS; }

/* Both buttons down and staying down for WAKE_HOLD_MS: a real chord, not
   a squeeze in a pocket or a contact bouncing while the other finger
   lifts. Runs with the watchdog off and interrupts off: bounded by the
   count, about 0.3 s. */
static bool chordConfirmed() {
  for (uint16_t i = 0; i < WAKE_HOLD_MS / 2; i++) {
    if (!wakeHeld(hw::buttons())) return false;
    delayMicroseconds(2000);
  }
  return true;
}

/* Asleep, something came due (timers.h): the board wakes for the ring
   alone, and goes back to sleep after it (no face, no menu). */
static void ringAsleep() {
  hw::watchdogEnable(true);
  display::resume();
  gfx::clear();
  display::flush();
  while (timers::service()) {
  }
  gfx::clear();
  display::flush();
  display::park();
  hw::watchdogEnable(false);
}

void sleepUntilWake() {
  usblink::off();  // off the bus while asleep: the computer sees the board go
  sound::stop();
  display::park();  // scan off, every line at 0 V
  hw::watchdogEnable(false);
  wall::sleepBegin();  // from here the time follows the RTC

  /* Arm only once both wake buttons have been seen released: Left + A is
     also an exit chord, so going down with it still pressed must not wake
     (= restart) straight away. Until then every change just wakes us for
     a moment to look.

     The levels are read with interrupts off, and hw::sleepUntilChange()
     arms each pin for the edge away from the level it is at, reads the
     pins again once armed and doesn't sleep if one has moved: a change
     after the read either stops the sleep or ends it. */
  bool armed = false;
  bool usb = hw::vbus();
  bool timed = false;
  for (;;) {
    /* A timed wake (the clock's count, a timer, the alarm):
       do what is due, and sleep again straight away; no contact moved, so
       no settling either. */
    if (timed) {
      if (timers::dueNow()) {
        ringAsleep();
        armed = false;  // the answer's buttons must be let go before Left + A counts
      }
    } else {
      delayMicroseconds(2000);  // let the contacts settle
    }
    hw::irqOff();
    uint8_t b = hw::buttons();
    bool v = hw::vbus();
    if (v && !usb) {  // plugged in while asleep
      rescueIfAsked(b);
      break;  // otherwise USB wakes the board
    }
    usb = v;
    if (!(b & WAKE_BUTTONS)) armed = true;
    else if (armed && wakeHeld(b) && chordConfirmed()) break;

    uint32_t ms = timers::nextWakeMs();
    timed = hw::sleepUntilChange(WAKE_BUTTONS, true, wall::countsFor(ms));
    hw::irqOn();
    /* The LSI counted again when it is due, before anything folds the sleep
       just ended: that whole interval then takes the mean of the old count
       and the new. Folded first at the old rate, the mean would cover only
       the moment after, and a warming LSI would be followed 10 minutes late
       (found on the simulator: 1.8 s in 2 h for 0.6 % of drift). */
    if (timed && timers::needTime() && wall::calibrationDue()) wall::calibrate();
    else wall::woke();
  }
  hw::irqOn();
  wall::sleepEnd();

  usbWas = hw::vbus();
  battery::watchReset();  // the cell's lowest reading starts again (battery.h)
  input::markActivity();  // the wake gesture is a touch: the idle time starts here
  woke = true;
  wakePresses = input::pressCount();  // the chord itself is no press (swallowed asleep)
  greetedAt = millis();               // brand::wake() moves it to the greeting's end
  hw::watchdogEnable(true);
  display::resume();
}

}  // namespace power
