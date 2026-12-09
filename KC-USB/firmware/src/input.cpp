#include "input.h"

#include "battery.h"
#include "hw.h"
#include "power.h"

namespace input {

#define DEBOUNCE_MS 8      // a level counts once it's been stable this long
#define REPEAT_DELAY 300   // before auto-repeat starts
#define REPEAT_EVERY 120   // auto-repeat period
#define HELD_ACTIVE_MS 60000  // a button merely held counts as activity this long after its edge

static uint8_t level;      // debounced
static uint8_t settling;   // the raw level the debounce is timing
static uint32_t settlingSince;
static uint8_t mute;       // down at the last flush(): ignored until lifted
static uint8_t evPress, evRelease, evRepeat;
static uint32_t downSince[6];
static uint32_t repeatAt[6];
static uint32_t activity;
static uint32_t edgeAt;    // the last debounced change of any button, or flush()
static uint32_t presses;   // polls that saw a press: only ever compared for change
static int8_t lastHeading = -1;

static uint32_t exitSince;
static bool exitDown, exitSpent, evExit;

#if KC_TWO_TEST || defined(KC_HOST)
void (*passHook)();
uint32_t idleUs;
static uint8_t extraHeld, ignoredMask;
void inject(uint8_t held) { extraHeld = held & BTN_ALL; }
void ignore(uint8_t mask) { ignoredMask = mask; }
uint8_t injected() { return extraHeld; }
static uint8_t rawButtons() { return (uint8_t)((hw::buttons() & ~ignoredMask) | extraHeld); }
#else
static inline uint8_t rawButtons() { return hw::buttons(); }
#endif

#ifdef KC_HOST
void hostReset() {
  level = settling = mute = 0;
  settlingSince = 0;
  evPress = evRelease = evRepeat = 0;
  memset(downSince, 0, sizeof(downSince));
  memset(repeatAt, 0, sizeof(repeatAt));
  activity = edgeAt = presses = 0;
  lastHeading = -1;
  exitSince = 0;
  exitDown = exitSpent = evExit = false;
  passHook = nullptr;
  idleUs = 0;
  extraHeld = ignoredMask = 0;
}
#endif

void flush() {
  level = settling = rawButtons();
  mute = level;
  evPress = evRelease = evRepeat = 0;
  evExit = false;
  exitDown = false;
  exitSpent = (level & EXIT_BUTTONS) != 0;  // a B + A already down must be lifted first
  lastHeading = -1;
  edgeAt = millis();  // a button still down counts from here (HELD_ACTIVE_MS)
  /* Not activity: a flush is the firmware's (a round's end, the menu, a
     scroll), and the idle time runs from the last touch, not from it. */
}

void markActivity() { activity = millis(); }

KC_RAM uint8_t buttons() { return level & ~mute; }
KC_RAM bool held(uint8_t mask) { return buttons() & mask; }
uint32_t lastActivity() { return activity; }
uint32_t pressCount() { return presses; }

KC_RAM void poll() {
#if KC_TWO_TEST || defined(KC_HOST)
  if (passHook) {
    uint32_t t0 = micros();
    hw::idle();
    idleUs += micros() - t0;
  } else {
    hw::idle();
  }
#else
  hw::idle();          // the core waits: a pass every 2-3 ms (hw.h, HW_IDLE_US)
#endif
  hw::watchdogFeed();  // every loop of the firmware polls: a hang stops this
  power::service();    // USB plugged in with B held -> bootloader
#if KC_TWO_TEST || defined(KC_HOST)
  if (passHook) passHook();
#endif

  uint32_t now = millis();
  battery::watch(now);  // the cell's supply, twice a second (battery.h)
  uint8_t raw = rawButtons();
  if (raw != settling) {
    settling = raw;
    settlingSince = now;
  }
  uint8_t was = level, wasMute = mute;
  if (now - settlingSince >= DEBOUNCE_MS) level = settling;

  uint8_t up = was & ~level & ~wasMute;  // a muted button's release is no event
  mute &= level;                         // lifted: counts again from the next press
  uint8_t live = level & ~mute;
  uint8_t down = live & ~was;
  if (level != was) edgeAt = now;
  /* Presses and releases are activity. So is a button held down, but only
     for a while: a squeeze in a pocket must not keep the board awake. */
  if ((down | up) || (level && now - edgeAt < HELD_ACTIVE_MS)) activity = now;
  if (down) presses++;

  evPress |= down;
  evRepeat |= down;
  evRelease |= up;
  for (uint8_t i = 0; i < 6; i++) {
    uint8_t bit = (uint8_t)(1 << i);
    if (down & bit) {
      downSince[i] = now;
      repeatAt[i] = now + REPEAT_DELAY;
    } else if ((live & bit) && (int32_t)(now - repeatAt[i]) >= 0) {
      evRepeat |= bit;
      repeatAt[i] = now + REPEAT_EVERY;
    }
  }
  if (down & BTN_UP) lastHeading = 0;
  else if (down & BTN_RIGHT) lastHeading = 1;
  else if (down & BTN_DOWN) lastHeading = 2;
  else if (down & BTN_LEFT) lastHeading = 3;

  /* The exit gesture: B + A, both live. */
  bool both = (live & EXIT_BUTTONS) == EXIT_BUTTONS;
  if (!(level & EXIT_BUTTONS)) exitSpent = false;
  if (!both || exitSpent) {
    exitDown = false;
  } else {
    if (!exitDown) {
      exitDown = true;
      exitSince = now;
    }
    if (now - exitSince >= EXIT_HOLD_MS) {
      evExit = true;
      exitSpent = true;
      exitDown = false;
    }
  }
}

KC_RAM bool pressed(uint8_t mask) {
  bool e = evPress & mask;
  evPress &= ~mask;
  return e;
}

KC_RAM bool released(uint8_t mask) {
  bool e = evRelease & mask;
  evRelease &= ~mask;
  return e;
}

KC_RAM bool repeated(uint8_t mask) {
  bool e = evRepeat & mask;
  evRepeat &= ~mask;
  return e;
}

KC_RAM uint16_t heldMs(uint8_t btn) {
  if (!(buttons() & btn)) return 0;
  for (uint8_t i = 0; i < 6; i++) {
    if (btn & (1 << i)) {
      uint32_t t = millis() - downSince[i];
      return t > 0xFFFF ? 0xFFFF : (uint16_t)t;
    }
  }
  return 0;
}

int8_t dx() {
  uint8_t b = buttons();
  return (int8_t)(((b & BTN_RIGHT) ? 1 : 0) - ((b & BTN_LEFT) ? 1 : 0));
}

int8_t dy() {
  uint8_t b = buttons();
  return (int8_t)(((b & BTN_DOWN) ? 1 : 0) - ((b & BTN_UP) ? 1 : 0));
}

int8_t heading() {
  int8_t h = lastHeading;
  lastHeading = -1;
  evPress &= ~(BTN_UP | BTN_DOWN | BTN_LEFT | BTN_RIGHT);
  return h;
}

bool exitHold() {
  bool e = evExit;
  evExit = false;
  return e;
}

bool exitFrozen() { return exitDown && millis() - exitSince >= EXIT_FREEZE_MS; }

uint8_t exitProgress() {
  if (!exitDown) return 0;
  uint32_t t = millis() - exitSince;
  if (t < EXIT_FREEZE_MS) return 0;
  uint32_t p = (t - EXIT_FREEZE_MS) * 255 / (EXIT_HOLD_MS - EXIT_FREEZE_MS);
  return p < 1 ? 1 : (p > 255 ? 255 : (uint8_t)p);
}

}  // namespace input
