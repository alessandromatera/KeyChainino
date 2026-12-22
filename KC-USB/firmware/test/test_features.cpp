/*
 * test_features.cpp — the factory self-test, switching off by hand, the
 * pause, the held-direction menu and the USB demo.
 */
#include "brand.h"
#include "selftest.h"
#include "tests.h"
#include "text.h"

/* ------------------------------------------------------------------ *
 *  Helpers                                                            *
 * ------------------------------------------------------------------ */

/* The menu's loop until virtual time `until`; the first launch, or -1. */
static int8_t menuRun(uint32_t until) {
  int8_t sel = -1;
  while (host::nowMs() < until && sel < 0) {
    input::poll();
    sel = menu::tick();
  }
  return sel;
}

static bool fbAt(int x, int y, uint8_t v) { return display::fb[x * MATRIX_H + y] == v; }

/* ------------------------------------------------------------------ *
 *  1 Factory self-test                                                *
 * ------------------------------------------------------------------ */

/* Up alone held as the chip starts (since 2026-11-24; Up + Down before). */
KC_TEST(selftest_starts_only_on_up) {
  boot();
  script({{0, 500, BTN_UP}});
  CHECK(selftest::requested(false), "Up held at start: the self-test");

  boot();
  script({{0, 500, BTN_UP}});
  CHECK(!selftest::requested(true), "a watchdog reset never starts it, buttons or not");

  boot();
  script({{0, 500, BTN_UP | BTN_DOWN}});
  CHECK(!selftest::requested(false), "Up + Down (the old chord) is not it any more");
  boot();
  script({{0, 500, BTN_DOWN}});
  CHECK(!selftest::requested(false), "Down alone");
  boot();
  script({{0, 500, BTN_RIGHT | BTN_B}});
  CHECK(!selftest::requested(false), "other buttons without Up");
  boot();
  script({{0, 500, BTN_UP | BTN_DOWN | BTN_LEFT | BTN_A}});
  CHECK(!selftest::requested(false), "Up with others held too is not it");
  boot();
  script({{0, 500, BTN_LEFT | BTN_A}});
  CHECK(!selftest::requested(false), "the wake chord is not it");
  boot();
  script({});
  CHECK(!selftest::requested(false), "no buttons: a new cell behaves as ever");
  boot();
  script({{0, 10, BTN_UP}});
  CHECK(!selftest::requested(false), "a contact bouncing at start-up, gone after 30 ms, doesn't count");
  boot();
  script({{20, 500, BTN_UP}});
  CHECK(!selftest::requested(false), "pressed only after the chip has started");
}

/* What the matrix shows: 1 every LED at full, 0 every LED off, -1 anything
   else. */
static int8_t matrix() {
  bool on = true, off = true;
  for (int i = 0; i < MATRIX_W * MATRIX_H; i++) {
    on = on && display::fb[i] == BR_MAX;
    off = off && display::fb[i] == 0;
  }
  return on ? 1 : off ? 0 : -1;
}

/* Up + Down held from the start of run(), each button alone, two together, B + A
   held well past the exit gesture, with nothing down in between. */
static const Seg PRESSES[] = {
    {0, 400, BTN_UP | BTN_DOWN}, {400, 1000, 0},     {1000, 1300, BTN_UP},  {1300, 1600, 0},
    {1600, 1900, BTN_DOWN},      {1900, 2200, 0},    {2200, 2500, BTN_LEFT}, {2500, 2800, 0},
    {2800, 3100, BTN_RIGHT},     {3100, 3400, 0},    {3400, 3700, BTN_B},    {3700, 4000, 0},
    {4000, 4300, BTN_A},         {4300, 4600, 0},    {4600, 5000, BTN_LEFT | BTN_A},
    {5000, 5400, 0},             {5400, 8400, BTN_B | BTN_A},
};
#define LAST_PRESS_MS 8400
static uint32_t wrongMs, otherMs, onMs;  // samples: not as the buttons say; neither all on nor all off; all on

static uint8_t pressRun(uint32_t ms) {
  int8_t m = matrix();
  if (m < 0) otherMs++;
  if (m == 1) onMs++;
  for (const Seg& g : PRESSES) {
    if (ms < g.from || ms >= g.to) continue;
    /* 20 ms after an edge: the debounce (8 ms) and the next poll's flush */
    if (ms >= g.from + 20 && m != (g.b ? 1 : 0)) wrongMs++;
    return g.b;
  }
  if (ms >= LAST_PRESS_MS + 20 && m != 0) wrongMs++;
  return 0;
}

KC_TEST(selftest_lights_every_led_while_any_button_is_down) {
  boot();
  host::deadlineMs = 200000;
  save::submitScore(2, 123);
  uint32_t writes = host::flashWrites;
  wrongMs = otherMs = onMs = 0;
  host::buttonScript = pressRun;
  selftest::run();
  CHECK(wrongMs == 0, "all on while a button is down, all off while none is: %u samples wrong", wrongMs);
  CHECK(otherMs == 0, "never anything but all on or all off: %u samples", otherMs);
  CHECK(onMs > 5000, "and it was on (%u samples)", onMs);
  CHECK(host::nowMs() >= LAST_PRESS_MS + SELFTEST_IDLE_MS && host::nowMs() < LAST_PRESS_MS + SELFTEST_IDLE_MS + 100,
        "B + A held 3 s didn't leave: it ended a minute after the last release, at %u ms", host::nowMs());
  CHECK(matrix() == 0, "dark when it ends");
  CHECK(host::flashWrites == writes, "nothing written to the flash");
  CHECK(host::worstFeedGapMs < 200, "watchdog fed: %u ms", host::worstFeedGapMs);
  save::begin(engine::numGames());
  CHECK(save::hiScore(2) == 123, "the saved record is untouched");
  script({});
  CHECK(!selftest::requested(false), "no flag is kept: a later start without the buttons is a normal one");
}

KC_TEST(selftest_ends_after_a_minute_with_no_button_down) {
  /* Nothing pressed at all (Up let go before it began). */
  boot();
  host::deadlineMs = 200000;
  static uint32_t idsEnd;  // the IDs' scroll first (selftest.h); the minute counts from its end
  idsEnd = 0;
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (text::active()) idsEnd = ms;
    return 0;
  };
  selftest::run();
  CHECK(idsEnd > 5000 && idsEnd < 12000, "the IDs scrolled first, to %u ms", idsEnd);
  CHECK(host::nowMs() >= idsEnd + SELFTEST_IDLE_MS && host::nowMs() < idsEnd + SELFTEST_IDLE_MS + 100,
        "untouched: %u ms", host::nowMs());

  /* A button held keeps it on for as long as it is held, past the minute. */
  boot();
  host::deadlineMs = 300000;
  static bool onAt89;
  onAt89 = false;
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms >= 89000 && ms < 89100 && matrix() == 1) onAt89 = true;
    return ms >= 1000 && ms < 90000 ? BTN_RIGHT : 0;
  };
  selftest::run();
  CHECK(onAt89, "still all on after 88 s held");
  CHECK(host::nowMs() >= 150000 && host::nowMs() < 150100, "then a minute after the release: %u ms", host::nowMs());
  CHECK(host::worstFeedGapMs < 200, "watchdog fed: %u ms", host::worstFeedGapMs);
}

/* ------------------------------------------------------------------ *
 *  2 Switching off by hand                                            *
 * ------------------------------------------------------------------ */

KC_TEST(hand_switch_off) {
  /* B held 1.5 s on a card: goodbye and asleep. */
  boot();
  host::deadlineMs = 100000;
  script({{100, 2600, BTN_B}, {6000, 6500, WAKE_BUTTONS}});
  menu::enter();
  menuRun(7000);
  CHECK(host::sleeps >= 1, "B held 1.5 s switches the board off");
  CHECK(host::sleptMs >= 2000 && host::sleptMs <= 4000, "asleep from about 2.4 s: slept %u ms", host::sleptMs);

  /* a short press: the mute (test_menu.cpp has its own tests), no sleep */
  boot();
  host::deadlineMs = 100000;
  script({{100, 400, BTN_B}});
  menu::enter();
  menuRun(1000);
  CHECK(sound::volume() == VOL_OFF && host::sleeps == 0, "a short B mutes (%u), no sleep", sound::volume());
  menuRun(3000);
  CHECK(host::sleeps == 0, "still awake");

  /* B + A held is the exit gesture: nothing in the menu */
  boot();
  host::deadlineMs = 100000;
  script({{100, 5000, BTN_B | BTN_A}});
  menu::enter();
  menuRun(5500);
  CHECK(host::sleeps == 0, "B + A in the menu doesn't switch off");

  /* a B held from before the menu came up (the exit's own B) is muted until lifted */
  boot();
  host::deadlineMs = 100000;
  script({{0, 4000, BTN_B}});
  menu::enter();
  menuRun(4500);
  CHECK(host::sleeps == 0, "a B that was down as the menu came up doesn't count");

  /* settings: B is back, and a long B doesn't carry on to the goodbye */
  boot();
  host::deadlineMs = 100000;
  script({{100, 160, BTN_LEFT}, {300, 360, BTN_A}, {1000, 4000, BTN_B}});  // the gear, open, B held
  menu::enter();
  menuRun(5000);
  CHECK(host::sleeps == 0, "B held in the settings: back, no switch-off");
  CHECK(host::nowMs() >= 5000, "(ran on)");
  script({{5100, 5160, BTN_RIGHT}, {5400, 5500, BTN_A}});  // off the gear, then A
  int8_t sel = menuRun(6500);
  CHECK(sel >= 0, "back on the games: A launches (%d)", sel);

  /* on USB too */
  boot();
  host::deadlineMs = 100000;
  script({{100, 2600, BTN_B}, {6000, 6500, WAKE_BUTTONS}});
  scriptVbusFrom(0);
  menu::enter();
  menuRun(7000);
  CHECK(host::sleeps >= 1, "on USB power B held switches off too");
}

/* ------------------------------------------------------------------ *
 *  3 Pause                                                            *
 * ------------------------------------------------------------------ */

static uint32_t pFrames, pPresses, pLeft, pHeldSeen, snapPresses, snapHeld;
static void pReset() {
  pFrames = pPresses = pHeldSeen = 0;
  gfx::px(0, 0, BR_MAX);
  engine::onLeave = []() { pLeft++; };
}
static uint8_t pFrame() {
  pFrames++;
  gfx::clear();
  gfx::px(0, 0, BR_MAX);
  gfx::px((int8_t)(pFrames % 12), 11, BR_MAX);
  if (input::pressed(BTN_ALL)) pPresses++;
  pHeldSeen |= input::buttons();
  engine::score = (uint16_t)pFrames;
  return GAME_ON;
}
static const uint8_t PTUNE[] PROGMEM = {TEMPO(100), NT(C7, 40), TUNE_END};
static const GameDef PROBE = {pReset, pFrame, "PROBE", "SCORE ", NULL, PTUNE, NULL, NULL, 0};

static uint32_t at(uint32_t ms) { return ms; }

/* Samples taken inside the scripts. */
static uint32_t s1, s2, s3;
static bool paintOk, musicHeld, musicOn;

static uint8_t pauseScript(uint32_t ms) {
  if (ms >= 1000 && ms < 1060) return BTN_B | BTN_A;  // too short: no freeze
  if (ms >= 2000 && ms < 2600) return BTN_B | BTN_A;  // freeze at 2200, let go at 2600: paused
  if (ms == 3000) {
    s1 = pFrames;
    pPresses = 0;
    pHeldSeen = 0;
  }
  if (ms >= 3400 && ms < 3405) {
    /* the dimmed picture and the mark */
    paintOk = fbAt(0, 0, BR_LOW) && fbAt(4, 3, BR_MAX) && fbAt(5, 8, BR_MAX) && fbAt(7, 3, BR_MAX) &&
              fbAt(8, 8, BR_MAX) && fbAt(6, 5, BR_OFF);
    musicHeld = sound::musicPlaying() && R8_TMR1_INTER_EN == 0 && sound::halfPeriod() == 0;
  }
  if (ms == 3900) s2 = pFrames;
  if (ms >= 4000 && ms < 4060) return BTN_LEFT;  // resumes, and the game doesn't see it (Up / Down step the sound)
  if (ms == 4500) {
    snapPresses = pPresses;
    snapHeld = pHeldSeen;
  }
  if (ms == 5000) {
    s3 = pFrames;
    musicOn = sound::musicPlaying() && R8_TMR1_INTER_EN != 0;
  }
  if (ms >= 5500 && ms < 5540) return BTN_B;       // B, then A: the exit, from running
  if (ms >= 5540 && ms < 7000) return BTN_B | BTN_A;
  return 0;
}

KC_TEST(pause_and_resume) {
  boot();
  host::deadlineMs = 20000;
  pLeft = 0;
  s1 = s2 = s3 = 0;
  paintOk = musicHeld = musicOn = false;
  host::buttonScript = pauseScript;
  engine::runRound(PROBE, 0);
  CHECK(s1 > 90 && s1 < 120, "ran until the freeze: %u frames", s1);
  CHECK(s2 == s1, "paused: no frames (%u, then %u)", s1, s2);
  CHECK(paintOk, "paused picture: dimmed, with the pause mark");
  CHECK(musicHeld, "paused: the music is silent and the timer stopped");
  CHECK(snapPresses == 0 && !(snapHeld & BTN_LEFT), "the resuming press didn't reach the game (%u presses, held %02x)",
        snapPresses, snapHeld);
  /* resumed at about 4.0 s: 50 frames a second to 5.0 s, no burst */
  CHECK(s3 - s2 >= 40 && s3 - s2 <= 51, "frames after the resume: %u (no catch-up burst)", s3 - s2);
  CHECK(musicOn, "the music carries on");
  CHECK(pLeft == 1, "onLeave called once, on the exit from the running round (%u)", pLeft);
  CHECK(host::nowMs() >= 6700 && host::nowMs() < 7300, "exit at 1.2 s of B + A: %u ms", host::nowMs());
  CHECK(save::hiScore(0) == 0, "no score for an exit");
  CHECK(!sound::busy() || sound::musicPlaying() == false, "the exit stops the music");
  (void)at;
}

static uint8_t exitFromPauseScript(uint32_t ms) {
  if (ms >= 1000 && ms < 1500) return BTN_B | BTN_A;  // paused at 1500
  if (ms >= 3000 && ms < 3040) return BTN_B;          // B, then A 40 ms after, held on
  if (ms >= 3040 && ms < 4600) return BTN_B | BTN_A;
  return 0;
}

KC_TEST(pause_exit_by_holding_b_and_a_again) {
  boot();
  host::deadlineMs = 20000;
  pLeft = 0;
  host::buttonScript = exitFromPauseScript;
  engine::runRound(PROBE, 0);
  CHECK(pLeft == 1, "onLeave once (%u)", pLeft);
  CHECK(host::nowMs() >= 4200 && host::nowMs() < 4800, "B then A from the pause: out at 1.2 s: %u ms", host::nowMs());
  CHECK(pFrames < 70, "the game never ran again (%u frames)", pFrames);

  /* both pressed together */
  boot();
  host::deadlineMs = 20000;
  pLeft = 0;
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms >= 1000 && ms < 1500) return BTN_B | BTN_A;
    if (ms >= 3000 && ms < 4300) return BTN_B | BTN_A;
    return 0;
  };
  engine::runRound(PROBE, 0);
  CHECK(pLeft == 1 && host::nowMs() >= 4200 && host::nowMs() < 4800, "together: out at %u ms", host::nowMs());

  /* B + A pressed again and let go in the bar: still paused, picture back */
  boot();
  host::deadlineMs = 20000;
  static bool backToPause;
  backToPause = false;
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms >= 1000 && ms < 1500) return BTN_B | BTN_A;
    if (ms >= 3000 && ms < 3700) return BTN_B | BTN_A;  // the bar from 3200, let go at 3.7 s
    if (ms == 4500) backToPause = fbAt(4, 3, BR_MAX) && fbAt(0, 0, BR_LOW) && fbAt(6, 0, BR_OFF);
    if (ms >= 5000 && ms < 5060) return BTN_LEFT;
    if (ms >= 6000 && ms < 7500) return BTN_B | BTN_A;
    return 0;
  };
  engine::runRound(PROBE, 0);
  CHECK(backToPause, "let go in the bar: the pause picture is back, no bar");
  CHECK(host::nowMs() >= 7200 && host::nowMs() < 7800, "the later exit at %u ms", host::nowMs());
}

/* The exit (2026-11-13): while B + A is held a ring round the edge fills
   clockwise from the top's middle (44 pixels, the head at BR_MAX on a
   BR_MID trail, the way to go dark) over the dimmed picture; full, it
   closes in square by square to the middle, and the screen ends dark. */
static uint8_t ringLit, ringHead, ringEnd, ringCorner;
static bool irisSeen, irisClean;
static uint8_t edgeLit() {
  uint8_t n = 0;
  for (int i = 0; i < 12; i++) {
    n += display::fb[i * MATRIX_H + 0] != 0;    // the top
    n += display::fb[i * MATRIX_H + 11] != 0;   // the bottom
    if (i && i < 11) n += (display::fb[0 * MATRIX_H + i] != 0) + (display::fb[11 * MATRIX_H + i] != 0);  // the sides
  }
  return n;
}
KC_TEST(exit_ring_then_iris) {
  boot();
  host::deadlineMs = 20000;
  ringLit = ringHead = ringEnd = ringCorner = 0;
  irisSeen = false;
  irisClean = true;
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms == 1700) {  // 0.7 s of B + A: half the ring
      ringLit = edgeLit();
      ringHead = display::fb[6 * MATRIX_H + 0];  // where it starts
      ringEnd = display::fb[5 * MATRIX_H + 0];   // where it ends
      ringCorner = display::fb[0 * MATRIX_H + 11];  // three quarters round
    }
    /* the iris: a lit square inset 3 (x and y 3..8), dark outside it */
    if (ms > 2200 && ms < 2500 && fbAt(3, 3, BR_MAX) && fbAt(8, 8, BR_MAX) && fbAt(3, 8, BR_MAX) && fbAt(5, 3, BR_MAX)) {
      irisSeen = true;
      for (int x = 0; x < 12; x++)
        for (int y = 0; y < 12; y++)
          if ((x < 3 || x > 8 || y < 3 || y > 8) && !fbAt(x, y, BR_OFF)) irisClean = false;
    }
    return ms >= 1000 && ms < 3000 ? BTN_B | BTN_A : 0;
  };
  engine::runRound(PROBE, 0);
  CHECK(ringLit >= 19 && ringLit <= 25, "half the ring lit at 0.7 s: %u of 44", ringLit);
  CHECK(ringHead == BR_MID && ringEnd == BR_OFF && ringCorner == BR_OFF,
        "from the top's middle, clockwise: start %u, end %u, bottom left %u", ringHead, ringEnd, ringCorner);
  CHECK(irisSeen && irisClean, "the iris closes: the square inset 3, dark outside (seen %d, clean %d)", irisSeen, irisClean);
  CHECK(host::nowMs() >= 2200 && host::nowMs() < 2500, "out at %u ms (B + A at 1 s, 1.2 s, then about 0.2 s)", host::nowMs());
  CHECK(box(1).n == 0, "ends dark");
}

KC_TEST(pause_any_single_press_resumes) {
  static uint8_t btn;
  static uint32_t framesAtPress, framesAfter;
  for (uint8_t i = 0; i < 6; i++) {
    btn = (uint8_t)(1 << i);
    if (btn & (BTN_UP | BTN_DOWN)) continue;  // they step the sound instead (pause_up_down_sound)
    boot();
    host::deadlineMs = 20000;
    host::buttonScript = [](uint32_t ms) -> uint8_t {
      if (ms >= 1000 && ms < 1400) return BTN_B | BTN_A;
      if (ms == 2000) {
        framesAtPress = pFrames;
        pPresses = 0;
        pHeldSeen = 0;
      }
      if (ms >= 2000 && ms < 2060) return btn;
      if (ms == 2600) {
        framesAfter = pFrames;
        snapPresses = pPresses;
        snapHeld = pHeldSeen;
      }
      if (ms >= 4000 && ms < 5400) return BTN_B | BTN_A;
      return 0;
    };
    engine::runRound(PROBE, 0);
    CHECK(framesAfter > framesAtPress + 20, "button %02x resumes: %u -> %u frames", btn, framesAtPress, framesAfter);
    CHECK(snapPresses == 0 && !(snapHeld & btn), "button %02x: the press stays out of the game", btn);
  }

  /* B + A tapped together is not a single press */
  boot();
  host::deadlineMs = 20000;
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms >= 1000 && ms < 1400) return BTN_B | BTN_A;
    if (ms == 2000) framesAtPress = pFrames;
    if (ms >= 2000 && ms < 2060) return BTN_B | BTN_A;
    if (ms == 3000) framesAfter = pFrames;
    if (ms >= 4000 && ms < 5400) return BTN_B | BTN_A;
    return 0;
  };
  engine::runRound(PROBE, 0);
  CHECK(framesAfter == framesAtPress, "a quick B + A tap stays paused (%u -> %u)", framesAtPress, framesAfter);

  /* one button still down when the pause starts is not a press; a button let go isn't either */
  boot();
  host::deadlineMs = 20000;
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms >= 1000 && ms < 1400) return BTN_B | BTN_A;
    if (ms >= 1400 && ms < 3000) return BTN_B;  // A let go, B kept down
    if (ms == 3500) framesAtPress = pFrames;
    if (ms == 4500) framesAfter = pFrames;
    if (ms >= 5000 && ms < 5060) return BTN_LEFT;
    if (ms >= 7000 && ms < 8400) return BTN_B | BTN_A;
    return 0;
  };
  engine::runRound(PROBE, 0);
  CHECK(framesAfter == framesAtPress && framesAtPress > 0, "B still down at the pause: still paused (%u -> %u)",
        framesAtPress, framesAfter);
  CHECK(host::nowMs() >= 8000 && pFrames > framesAtPress + 20, "then Left resumed it (%u frames)", pFrames);
}

KC_TEST(pause_idle_sleep_and_usb) {
  /* On battery: a pause left alone sleeps (onLeave first, in case the cell
     comes out), and the wake comes back to the pause, music still held. */
  boot();
  host::deadlineMs = 150000;
  pLeft = 0;
  /* (the host runs no sound ISR, so the tune's clock is the simulator's to check) */
  static uint32_t framesPaused, framesWoken;
  static bool pausedAfterWake, heldAfterWake, onAfterResume;
  framesPaused = framesWoken = 0;
  pausedAfterWake = heldAfterWake = onAfterResume = false;
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms >= 1000 && ms < 1400) return BTN_B | BTN_A;  // paused at 1.4 s
    if (ms == 3000) framesPaused = pFrames;
    if (ms >= 70000 && ms < 70500) return WAKE_BUTTONS;
    if (ms == 72000) {
      framesWoken = pFrames;
      pausedAfterWake = fbAt(0, 0, BR_LOW) && fbAt(4, 3, BR_MAX) && fbAt(8, 8, BR_MAX) && fbAt(6, 5, BR_OFF);
      heldAfterWake = sound::musicPlaying() && R8_TMR1_INTER_EN == 0;
      pPresses = 0;
      pHeldSeen = 0;
    }
    if (ms >= 73000 && ms < 73060) return BTN_LEFT;  // resumes
    if (ms == 73300) {
      onAfterResume = sound::musicPlaying() && R8_TMR1_INTER_EN != 0;
      snapPresses = pPresses;
      snapHeld = pHeldSeen;
    }
    if (ms >= 75000 && ms < 76400) return BTN_B | BTN_A;  // and the exit
    return 0;
  };
  engine::runRound(PROBE, 0);
  CHECK(host::sleeps == 1, "paused and left alone: asleep (%u)", host::sleeps);
  CHECK(host::sleptMs >= 7000 && host::sleptMs < 9500, "from the idle time (61.4 s) to the wake (70 s): slept %u ms",
        host::sleptMs);
  CHECK(pausedAfterWake, "woken: the pause picture again, not the menu");
  CHECK(framesWoken == framesPaused, "no frame ran meanwhile (%u, %u)", framesPaused, framesWoken);
  CHECK(heldAfterWake, "the tune is kept, still held (the goodbye's and hello's jingles are gone)");
  CHECK(pFrames > framesWoken + 50, "a press after the wake resumes the round (%u -> %u frames)", framesWoken, pFrames);
  CHECK(onAfterResume, "and the tune carries on");
  CHECK(snapPresses == 0 && !(snapHeld & BTN_LEFT), "the resuming press stays out of the game");
  CHECK(pLeft == 2, "onLeave before the sleep and at the exit (%u)", pLeft);
  CHECK(host::nowMs() >= 76000 && host::nowMs() < 76800, "the exit at %u ms", host::nowMs());

  /* Paused again after the wake and left alone: it sleeps again. */
  boot();
  host::deadlineMs = 200000;
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms >= 1000 && ms < 1400) return BTN_B | BTN_A;
    if (ms >= 70000 && ms < 70500) return WAKE_BUTTONS;
    if (ms >= 150000 && ms < 150500) return WAKE_BUTTONS;
    if (ms >= 152000 && ms < 153400) return BTN_B | BTN_A;
    return 0;
  };
  engine::runRound(PROBE, 0);
  CHECK(host::sleeps == 2, "a second idle time in the pause, a second sleep (%u)", host::sleeps);

  /* On USB: no battery to save, the pause just stays. */
  boot();
  host::deadlineMs = 200000;
  pLeft = 0;
  static uint32_t framesUsb;
  framesUsb = 0;
  host::vbusScript = [](uint32_t) { return true; };
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms >= 1000 && ms < 1400) return BTN_B | BTN_A;
    if (ms == 3000) framesUsb = pFrames;
    if (ms == 99000 && pFrames != framesUsb) framesUsb = 0;  // a frame ran: wrong
    if (ms >= 100000 && ms < 101400) return BTN_B | BTN_A;
    return 0;
  };
  engine::runRound(PROBE, 0);
  CHECK(host::sleeps == 0 && pLeft == 1, "USB, paused 98 s: no sleep (%u), onLeave only at the exit (%u)",
        host::sleeps, pLeft);
  CHECK(framesUsb > 0, "still paused at 99 s");
  CHECK(host::nowMs() >= 101000 && host::nowMs() < 101800, "left with B + A at %u ms", host::nowMs());

  /* USB, an untouched round that was never paused */
  boot();
  host::deadlineMs = 150000;
  pLeft = 0;
  host::vbusScript = [](uint32_t) { return true; };
  host::buttonScript = [](uint32_t) -> uint8_t { return 0; };
  engine::runRound(PROBE, 0);
  CHECK(host::sleeps == 0 && pLeft == 1 && host::nowMs() >= 60000 && host::nowMs() < 62000,
        "USB, untouched: menu after the idle time (%u ms), onLeave %u", host::nowMs(), pLeft);

  /* USB unplugged during the round: the battery's rules at the idle time */
  boot();
  host::deadlineMs = 150000;
  pLeft = 0;
  host::vbusScript = [](uint32_t ms) { return ms < 10000; };
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms >= 80000 && ms < 80500) return WAKE_BUTTONS;
    return ms >= 82000 && ms < 83400 ? BTN_B | BTN_A : 0;
  };
  engine::runRound(PROBE, 0);
  CHECK(host::sleeps == 1 && pLeft == 2, "unplugged: it sleeps (%u), onLeave there and at the exit (%u)", host::sleeps, pLeft);
}

/* A game left alone on a cell pauses by itself and sleeps, and the wake finds it in the pause: until firmware 1.1 the
   round was thrown away. A tool wakes to the menu, as before. */
KC_TEST(a_round_left_alone_waits_in_the_pause) {
  boot();
  host::deadlineMs = 200000;
  pLeft = 0;
  static uint32_t framesAsleep, framesWoken;
  static bool pausedAfterWake, heldAfterWake, onAfterResume;
  framesAsleep = framesWoken = 0;
  pausedAfterWake = heldAfterWake = onAfterResume = false;
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms == 59000) framesAsleep = pFrames;
    if (ms >= 70000 && ms < 70500) return WAKE_BUTTONS;
    if (ms == 72000) {
      framesWoken = pFrames;
      pausedAfterWake = fbAt(0, 0, BR_LOW) && fbAt(4, 3, BR_MAX) && fbAt(8, 8, BR_MAX) && fbAt(6, 5, BR_OFF);
      heldAfterWake = sound::musicPlaying() && R8_TMR1_INTER_EN == 0;
      pPresses = 0;
      pHeldSeen = 0;
    }
    if (ms >= 73000 && ms < 73060) return BTN_LEFT;  // resumes
    if (ms == 73300) {
      onAfterResume = sound::musicPlaying() && R8_TMR1_INTER_EN != 0;
      snapPresses = pPresses;
      snapHeld = pHeldSeen;
    }
    if (ms >= 75000 && ms < 76400) return BTN_B | BTN_A;  // and the exit
    return 0;
  };
  engine::runRound(PROBE, 0);
  CHECK(host::sleeps == 1 && host::sleptMs >= 8000 && host::sleptMs < 11000, "asleep once, from the minute to the wake: %u ms",
        host::sleptMs);
  CHECK(framesWoken >= framesAsleep && framesWoken <= framesAsleep + 60, "it ran up to the minute, not since (%u, %u)",
        framesAsleep, framesWoken);
  CHECK(pausedAfterWake, "woken: the pause picture, not the menu");
  CHECK(heldAfterWake, "the tune is kept, held");
  CHECK(pFrames > framesWoken + 50, "a press resumes the round (%u -> %u frames)", framesWoken, pFrames);
  CHECK(onAfterResume, "and the tune carries on");
  CHECK(snapPresses == 0 && !(snapHeld & BTN_LEFT), "the resuming press stays out of the game");
  CHECK(pLeft == 2, "onLeave before the sleep and at the exit (%u)", pLeft);

  /* a tool: asleep after its time, and the wake is the menu's */
  boot();
  host::deadlineMs = 200000;
  static GameDef tool;
  tool = PROBE;
  tool.flags = GF_TOOL | GF_SCORELESS;
  host::buttonScript = [](uint32_t ms) -> uint8_t { return ms >= 70000 && ms < 70500 ? WAKE_BUTTONS : 0; };
  engine::runRound(tool, 0);
  CHECK(host::sleeps == 1 && host::nowMs() < 73000, "a tool: back at the wake (%u ms)", host::nowMs());
}

/* The idle time runs from the last touch: a round that ends by itself
   (its end, the score scrolls, the menu) doesn't start it again. */
static uint32_t endFrames;
static void endReset() { endFrames = 0; }
static uint8_t endFrame() {
  gfx::clear();
  gfx::px((int8_t)(endFrames % 12), 5, BR_MAX);
  return ++endFrames >= 500 ? GAME_LOSE : GAME_ON;  // over by itself at 10 s
}
static const GameDef ENDS = {endReset, endFrame, "ENDS", "SCORE ", NULL, NULL, NULL, NULL, 0};

KC_TEST(idle_time_runs_from_the_last_touch) {
  boot();
  host::deadlineMs = 200000;
  /* the A that launched it at 0 s, nothing after; Left + A to wake at 90 s */
  host::buttonScript = [](uint32_t ms) -> uint8_t { return ms >= 90000 && ms < 90500 ? WAKE_BUTTONS : 0; };
  engine::runRound(ENDS, 0);
  uint32_t menuAt = host::nowMs();
  menu::enter();
  menuRun(95000);
  uint32_t asleepAt = 90000 + 300 - host::sleptMs;  // the wake came 0.3 s into the chord
  CHECK(menuAt > 10000 && menuAt < 30000, "the round ended by itself, the menu at %u ms", menuAt);
  CHECK(host::sleeps == 1, "asleep once (%u)", host::sleeps);
  CHECK(asleepAt >= 15000 && asleepAt < 17500,
        "asleep 15 s after the last touch (+ the goodbye), not 15 s after the menu: %u ms", asleepAt);
}

/* ------------------------------------------------------------------ *
 *  4 The held direction                                               *
 * ------------------------------------------------------------------ */

KC_TEST(menu_hold_accelerates) {
  boot();
  host::deadlineMs = 100000;
  uint8_t n = menu::cards();
  script({{100, 6000, BTN_RIGHT}});
  menu::enter();
  uint8_t card = menu::card();
  uint32_t at[40];
  int steps = 0;
  while (host::nowMs() < 6000 && steps < 40) {
    input::poll();
    menu::tick();
    if (menu::card() != card) {
      card = menu::card();
      at[steps++] = host::nowMs();
    }
  }
  /* a hold stops at the last card (the gear): only a new press goes round (2026-11-15) */
  CHECK(steps == n - 1 && menu::card() == n - 1, "ran through %d cards in 6 s, to card %u of %u", steps, menu::card(), n);
  /* a step is noticed when its slide is over: slow = 108 ms, fast = 36 ms */
  uint32_t t1 = at[0] - 108;
  CHECK(t1 >= 90 && t1 <= 140, "the first card at the press: %u", t1);
  CHECK(at[1] - at[0] >= 290 && at[1] - at[0] <= 330, "the second after 300 ms, as ever: %u", at[1] - at[0]);
  CHECK(at[2] - at[1] >= 105 && at[2] - at[1] <= 135, "the third after 120 ms, as ever: %u", at[2] - at[1]);
  uint32_t round = at[n - 2] - t1;
  /* about 70-100 ms a card: the hold speeds up along the way, so a shorter carousel (21 cards since the eight games went, 2026-11-21) averages slower per card */
  CHECK(round >= (uint32_t)(n - 2) * 70 && round <= (uint32_t)(n - 2) * 100, "the whole carousel of %u cards in %u ms", n, round);
  uint32_t lo = 999, hi = 0;
  for (int i = 6; i < n - 2; i++) {
    uint32_t d = at[i + 1] - at[i];
    if (d < lo) lo = d;
    if (d > hi) hi = d;
  }
  CHECK(lo >= 70 && hi <= 95, "fast steps %u..%u ms apart", lo, hi);

  /* the other way, and it stops when let go */
  boot();
  host::deadlineMs = 100000;
  script({{100, 1500, BTN_LEFT}});
  menu::enter();
  uint8_t start = menu::card();
  menuRun(1500);
  uint8_t held = menu::card();
  CHECK(held != start && (start + n - held) % n >= 8, "Left runs backwards: %u -> %u", start, held);
  menuRun(2500);
  CHECK(menu::card() == held || menu::card() == (held + n - 1) % n, "it stops when let go (%u -> %u)", held, menu::card());
}

/* The menu's look (2026-11-15): it comes up out of the dark with the
   buttons live, the position bar stays under a card's scrolling name, and
   B held shows the exit's ring before the board switches off. */
KC_TEST(menu_fade_bar_under_the_name_and_off_ring) {
  boot();
  host::deadlineMs = 100000;
  script({{3000, 3900, BTN_B}, {6000, 8000, BTN_B}, {12000, 12500, WAKE_BUTTONS}});
  menu::enter();
  menuRun(50);
  CHECK(display::fade() < 256, "the menu fades in: %u at 50 ms", display::fade());
  menuRun(300);
  CHECK(display::fade() == 256, "and is full by 300 ms: %u", display::fade());
  menuRun(1300);
  CHECK(text::active(), "the name scrolls");
  CHECK(gfx::get(0, 11) == BR_MAX && gfx::get(1, 11) == BR_MAX && gfx::get(2, 11) == BR_LOW && gfx::get(5, 11) == BR_LOW,
        "the bar stays under the name: %u %u %u %u", gfx::get(0, 11), gfx::get(1, 11), gfx::get(2, 11), gfx::get(5, 11));
  menuRun(1700);
  CHECK(text::active() && gfx::get(0, 11) == BR_MAX && gfx::get(2, 11) == BR_LOW && gfx::get(11, 11) == BR_LOW,
        "and doesn't scroll with it");
  menuRun(3300);
  CHECK(gfx::get(6, 0) != BR_MID || text::active(), "no ring in a short press's first 0.3 s");
  menuRun(3750);  // B down 0.75 s: the ring a third of the way round, from the top's middle
  CHECK(!text::active() && gfx::get(6, 0) == BR_MID && gfx::get(5, 0) == BR_OFF && gfx::get(0, 5) == BR_OFF,
        "the ring fills while B is held: %u %u %u", gfx::get(6, 0), gfx::get(5, 0), gfx::get(0, 5));
  menuRun(4300);  // let go at 0.9 s: the card again
  CHECK(host::sleeps == 0, "let go before 1.5 s: still on");
  CHECK(gfx::get(0, 11) == BR_MAX && gfx::get(2, 11) == BR_LOW, "the card and its bar are back");
  menuRun(11000);  // held 2 s from 6.0 s: off at 7.5 s
  CHECK(host::sleeps == 1, "B held 1.5 s switches the board off (%u)", host::sleeps);
}

KC_TEST(menu_single_press_is_as_before) {
  boot();
  host::deadlineMs = 100000;
  script({{100, 160, BTN_RIGHT}, {1000, 1060, BTN_LEFT}, {2000, 2350, BTN_RIGHT}});
  menu::enter();
  uint8_t c0 = menu::card(), n = menu::cards();
  uint32_t t0 = 0, t1 = 0;
  while (host::nowMs() < 900) {
    input::poll();
    uint32_t before = host::nowMs();
    menu::tick();
    if (menu::card() != c0 && !t0) {
      t0 = before;
      t1 = host::nowMs();
    }
  }
  CHECK(menu::card() == (c0 + 1) % n, "one press, one card");
  CHECK(t1 - t0 >= 105 && t1 - t0 <= 125, "the slide takes 6 steps of 18 ms: %u ms", t1 - t0);
  menuRun(1900);
  CHECK(menu::card() == c0, "a Left press goes back one");
  menuRun(3000);
  CHECK(menu::card() == (c0 + 2) % n, "a 350 ms hold: the press and one repeat (%u)", menu::card());
}

/* ------------------------------------------------------------------ *
 *  5 USB: no sleep, and a demo                                        *
 * ------------------------------------------------------------------ */

static uint8_t cardChanges, lastCard, textSeen;
static uint32_t firstChange;
static void watchCards(uint32_t until) {
  while (host::nowMs() < until) {
    input::poll();
    int8_t sel = menu::tick();
    CHECK(sel < 0, "the menu launched game %d", sel);
    if (menu::card() != lastCard) {
      CHECK(menu::card() == (lastCard + 1) % menu::cards(), "the demo moves on by one card");
      lastCard = menu::card();
      if (!cardChanges++) firstChange = host::nowMs();
    }
    if (text::active()) textSeen = 1;
  }
}

KC_TEST(usb_demo) {
  boot();
  host::deadlineMs = 400000;
  script({});
  scriptVbusFrom(0);
  menu::enter();
  cardChanges = textSeen = 0;
  lastCard = menu::card();
  watchCards(14000);
  CHECK(cardChanges == 0, "no demo before the idle time (%u moves)", cardChanges);
  watchCards(100000);
  CHECK(host::sleeps == 0, "USB: the menu never sleeps (%u)", host::sleeps);
  CHECK(firstChange >= 15000, "the demo starts after the idle time (first move at %u)", firstChange);
  /* each card's name scrolls: 0.7 s, the name (2-3 s), the icon 1.5 s: 4.5-6 s a card */
  CHECK(cardChanges >= 12 && cardChanges <= 21, "85 s of demo: %u cards (a card every 4-7 s)", cardChanges);
  CHECK(textSeen, "the names scroll");

  /* A press stops it, stays on the card, and does nothing else. */
  boot();
  host::deadlineMs = 400000;
  script({{50000, 50100, BTN_DOWN}, {60000, 60100, BTN_A}});  // A before the demo starts again (15 s)
  scriptVbusFrom(0);
  menu::enter();
  cardChanges = textSeen = 0;
  lastCard = menu::card();
  watchCards(50000);
  uint8_t shown = menu::card();
  CHECK(cardChanges >= 2, "the demo ran (%u)", cardChanges);
  lastCard = shown;
  cardChanges = 0;
  watchCards(55000);
  CHECK(menu::card() == shown && cardChanges == 0, "the press stopped the demo on the card shown (%u -> %u)", shown,
        menu::card());
  /* Down didn't open the settings: A plays the card shown (a launch is
     not what watchCards expects, so run by hand) */
  int8_t sel = menuRun(95000);
  CHECK(sel == (shown < engine::numGames() ? (int8_t)shown : -1) || shown == engine::numGames(),
        "the press did nothing else: A at 60 s plays game %d (card %u)", sel, shown);
}

KC_TEST(usb_demo_from_the_settings_and_unplug) {
  /* the settings are left (and saved), then the demo runs */
  boot();
  host::deadlineMs = 400000;
  script({{500, 560, BTN_LEFT}, {800, 860, BTN_A}});  // the gear, open
  scriptVbusFrom(0);
  menu::enter();
  menuRun(1200);  // the gear, the settings open; then watch from there
  cardChanges = textSeen = 0;
  lastCard = menu::card();
  watchCards(80000);
  CHECK(host::sleeps == 0 && cardChanges >= 3, "idle in the settings on USB: back to the cards, demo (%u moves)", cardChanges);

  /* USB goes while the demo runs: the battery's rules at once */
  boot();
  host::deadlineMs = 400000;
  host::vbusScript = [](uint32_t ms) { return ms < 50000; };
  host::buttonScript = [](uint32_t ms) -> uint8_t { return ms >= 70000 && ms < 70500 ? WAKE_BUTTONS : 0; };
  menu::enter();
  uint32_t sleptAt = 0;
  uint32_t s0 = host::sleeps;
  while (host::nowMs() < 74000) {
    input::poll();
    menu::tick();
    if (host::sleeps > s0 && !sleptAt) sleptAt = host::nowMs();
  }
  CHECK(host::sleeps >= 1, "unplugged during the demo: the board sleeps");
  CHECK(host::sleptMs >= 15000, "asleep until the wake chord at 70 s (%u ms asleep)", host::sleptMs);
  /* it went to sleep at once: sleptMs counts from about 50.5 s + the goodbye */
  CHECK(host::sleptMs <= 20000, "and went down at about 51 s, not later (%u ms asleep)", host::sleptMs);

  /* On battery nothing changes: it sleeps at the idle time and no demo. */
  boot();
  host::deadlineMs = 400000;
  script({{70000, 70500, WAKE_BUTTONS}});
  menu::enter();
  cardChanges = textSeen = 0;
  lastCard = menu::card();
  watchCards(74000);
  CHECK(host::sleeps >= 1 && cardChanges == 0, "battery: sleeps (%u), no demo (%u)", host::sleeps, cardChanges);
}
