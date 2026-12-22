/*
 * test_menu.cpp — the menu's order (its groups went 2026-11-22, the
 * owner), the position bar, Up / Down doing nothing, the record in the name,
 * the TOOLS keys, the sound's four steps (EFFECTS), the B mute and the
 * pause's Up / Down (2026-11-21).
 */
#include <math.h>

#include "gfx.h"
#include "icons.h"
#include "input.h"
#include "ring.h"
#include "save.h"
#include "tests.h"
#include "text.h"

/* ------------------------------------------------------------------ *
 *  Driving the menu one press at a time                               *
 * ------------------------------------------------------------------ */

static int8_t launched;
static uint32_t tapFrom;
static uint8_t tapBtn;
static uint32_t tapLen;

static uint8_t tapFn(uint32_t ms) { return ms >= tapFrom && ms < tapFrom + tapLen ? tapBtn : 0; }

static void menuFor(uint32_t untilMs) {
  while (host::nowMs() < untilMs) {
    input::poll();
    int8_t sel = menu::tick();
    if (sel >= 0 && launched < 0) launched = sel;
  }
}

/* Press btn for holdMs from 50 ms on, then run on for settleMs more. */
static void press(uint8_t btn, uint32_t holdMs = 60, uint32_t settleMs = 500) {
  tapFrom = host::nowMs() + 50;
  tapBtn = btn;
  tapLen = holdMs;
  host::buttonScript = tapFn;
  menuFor(tapFrom + holdMs + settleMs);
}

static void freshMenu() {
  boot();
  host::deadlineMs = 400000;
  launched = -1;
  host::buttonScript = tapFn;
  tapLen = 0;
  menu::enter();
  menuFor(300);
}

#if KC_RADIO
#define CARDS 21
#else
#define CARDS 20
#endif

/* ------------------------------------------------------------------ *
 *  The order, the slots                                               *
 * ------------------------------------------------------------------ */

struct Row {
  const char* name;
  uint8_t slot;
};

KC_TEST(menu_order_and_slots) {
  boot();
  static const Row ROWS[] = {
      {"BRICKS", 0},   {"SNAKE", 1},
      {"BLOCKS", 2},   {"INVADERS", 3},
      {"TENNIS", 4},   {"TOWER", 5},
      {"FROG", 6},     {"FLAP", 7},
      {"MUNCHER", 15}, {"STEROIDS", 16},
      {"PINBALL", 17}, {"ARENA", 23},
      {"ECHO", 9},    {"WHACK", 12},
      {"LEAP", 20},   {"RALLY", 21},
      {"LANTERN", 27}, {"PALACE", 35},
#if KC_RADIO
      {"TENNIS FOR TWO", 34},
#endif
  };
  const uint8_t N = sizeof(ROWS) / sizeof(ROWS[0]);
  for (uint8_t i = 0; i < N; i++) {
    CHECK(strcmp(engine::game(i).name, ROWS[i].name) == 0, "row %u is %s, want %s", i, engine::game(i).name,
          ROWS[i].name);
    CHECK(engine::saveSlot(i) == ROWS[i].slot, "%s keeps its slot %u (%u)", ROWS[i].name, ROWS[i].slot,
          engine::saveSlot(i));
    CHECK(!(engine::game(i).flags & GF_TOOL), "%s is a game, not a tool", ROWS[i].name);
    CHECK(!((SAVE_SLOTS_RETIRED >> ROWS[i].slot) & 1), "%s's slot is not a retired one", ROWS[i].name);
  }
  /* the tools after them, keeping their slots; the carousel's own order */
  static const Row TOOLS[] = {{"CLOCK", 31}, {"TIMER", 32}, {"ALARM", 33}, {"MUSIC", 28},
                              {"DRAW", 29},  {"BADGE", 30}, {"DICE", 13},  {"LIFE", 14}};
  CHECK(engine::numGames() == N + 8, "%u rows", engine::numGames());
  CHECK(engine::numTools() == 8, "eight tools");
  for (uint8_t i = 0; i < 8; i++) {
    uint8_t g = engine::toolGame(i);
    CHECK(strcmp(engine::game(g).name, TOOLS[i].name) == 0, "tool %u is %s", i, engine::game(g).name);
    CHECK(engine::saveSlot(g) == TOOLS[i].slot && (engine::game(g).flags & GF_TOOL), "%s keeps slot %u", TOOLS[i].name,
          TOOLS[i].slot);
    CHECK(!((SAVE_SLOTS_RETIRED >> TOOLS[i].slot) & 1), "%s's slot is not a retired one", TOOLS[i].name);
  }
  menu::begin();
  CHECK(menu::cards() == CARDS, "%u cards (%d)", menu::cards(), CARDS);
}

/* ------------------------------------------------------------------ *
 *  Up / Down do nothing on the main carousel (no groups: 2026-11-22)  *
 * ------------------------------------------------------------------ */

KC_TEST(menu_up_down_do_nothing) {
  freshMenu();
  CHECK(menu::card() == 0, "opens on the first card");
  press(BTN_DOWN);
  CHECK(menu::card() == 0 && launched < 0, "Down on the first card: still there (%u)", menu::card());
  press(BTN_UP);
  CHECK(menu::card() == 0 && launched < 0, "Up: still there (%u)", menu::card());
  for (int i = 0; i < 7; i++) press(BTN_RIGHT, 60, 300);
  press(BTN_DOWN);
  press(BTN_UP);
  CHECK(menu::card() == 7, "in the middle: Up and Down leave the card (%u)", menu::card());
  press(BTN_LEFT, 60, 300);
  for (int i = 0; i < 7; i++) press(BTN_LEFT, 60, 300);
  CHECK(menu::card() == CARDS - 1, "the gear (%u)", menu::card());
  press(BTN_DOWN);
  press(BTN_UP);
  CHECK(menu::card() == CARDS - 1 && launched < 0, "on the gear too (%u)", menu::card());
}

/* ------------------------------------------------------------------ *
 *  The position bar: one dim line, the bright two at the card's place *
 * ------------------------------------------------------------------ */

KC_TEST(menu_bar_one_line) {
  freshMenu();
  int last = -1;
  for (uint8_t c = 0; c < CARDS; c++) {
    CHECK(menu::card() == c, "card %u (%u)", c, menu::card());
    int bright = 0, first = -1, other = 0;
    for (int x = 0; x < 12; x++) {
      uint8_t v = gfx::get((int8_t)x, 11);
      if (v == BR_MAX) {
        bright++;
        if (first < 0) first = x;
      } else if (v != BR_LOW) {
        other++;
      }
    }
    CHECK(bright == 2 && other == 0, "card %u: row 11 all dim but two bright (%d bright, %d dark)", c, bright, other);
    CHECK(first >= last, "card %u: the thumb never goes back (%d after %d)", c, first, last);
    if (c == 0) CHECK(first == 0, "the first card: at the left end (%d)", first);
    if (c == CARDS - 1) CHECK(first == 10, "the last card: at the right end (%d)", first);
    last = first;
    press(BTN_RIGHT, 60, 300);
  }
}

/* ------------------------------------------------------------------ *
 *  The record in the name                                             *
 * ------------------------------------------------------------------ */

/* Steps the text takes from its start to its end, as the menu times them (TEXT_STEP_MS each). */
static uint32_t menuTextSteps() {
  while (!text::active() && host::nowMs() < 20000) menuFor(host::nowMs() + 5);
  uint32_t t0 = host::nowMs();
  while (text::active() && host::nowMs() < 40000) menuFor(host::nowMs() + 5);
  return (host::nowMs() - t0 + TEXT_STEP_MS / 2) / TEXT_STEP_MS;
}

static uint32_t directSteps(const char* labelP, const char* ram) {
  text::startP2(labelP, ram);
  uint32_t n = 0;
  while (text::step()) n++;
  text::stop();
  return n;
}

KC_TEST(menu_name_text_with_and_without_a_record) {
  freshMenu();  // BRICKS, no record yet
  uint32_t plain = menuTextSteps();
  uint32_t wantPlain = directSteps(engine::game(0).name, NULL);
  CHECK(plain + 2 >= wantPlain && plain <= wantPlain + 2, "no record: the name only, %u steps (want %u)", plain, wantPlain);

  boot();
  host::deadlineMs = 400000;
  launched = -1;
  save::submitScore(engine::saveSlot(0), 1240);
  host::buttonScript = tapFn;
  tapLen = 0;
  menu::enter();
  uint32_t best = menuTextSteps();
  uint32_t wantBest = directSteps(engine::game(0).name, "  BEST 1240");
  CHECK(best + 2 >= wantBest && best <= wantBest + 2, "a record: NAME  BEST 1240, %u steps (want %u)", best, wantBest);
  CHECK(best > plain + 10, "and longer than the name alone (%u vs %u)", best, plain);

  /* the TOOLS card and the gear: the name only, whatever record their slot may hold */
  save::submitScore(engine::saveSlot(engine::toolGame(0)), 99);
  press(BTN_LEFT, 60, 100);  // the gear
  uint32_t gear = menuTextSteps();
  CHECK(gear + 2 >= directSteps(PSTR("SETTINGS"), NULL) && gear <= directSteps(PSTR("SETTINGS"), NULL) + 2,
        "the gear: SETTINGS only (%u steps)", gear);

  /* Up and Down show nothing: no BEST text at once, the card stays */
  boot();
  host::deadlineMs = 400000;
  launched = -1;
  save::submitScore(engine::saveSlot(0), 1240);
  host::buttonScript = tapFn;
  tapLen = 0;
  menu::enter();
  menuFor(300);
  press(BTN_DOWN, 60, 20);
  press(BTN_UP, 60, 20);  // done by 0.56 s, before the name's 0.7 s settle
  CHECK(menu::card() == 0 && !text::active(), "Down, Up on BRICKS: no move, no BEST text (%d)", text::active());
}

/* ------------------------------------------------------------------ *
 *  TOOLS                                                              *
 * ------------------------------------------------------------------ */

KC_TEST(menu_tools_up_down_nothing_b_back) {
  freshMenu();
  press(BTN_LEFT, 60, 400);
  press(BTN_LEFT, 60, 400);
  CHECK(menu::card() == CARDS - 2, "the TOOLS card (%u)", menu::card());
  press(BTN_A, 60, 600);
  CHECK(menu::inToolsCarousel() && menu::tool() == 0, "inside TOOLS");
  press(BTN_UP);
  CHECK(menu::inToolsCarousel() && menu::tool() == 0, "Up does nothing in TOOLS");
  press(BTN_DOWN);
  CHECK(menu::inToolsCarousel() && menu::tool() == 0, "Down does nothing in TOOLS");
  press(BTN_RIGHT, 60, 400);
  CHECK(menu::inToolsCarousel() && menu::tool() == 1, "Right still steps (%u)", menu::tool());
  press(BTN_B, 60, 600);
  CHECK(!menu::inToolsCarousel() && menu::card() == CARDS - 2, "B goes back to the TOOLS card (%u)", menu::card());
  CHECK(sound::volume() == VOL_HIGH, "and is not a mute there");
}

/* ------------------------------------------------------------------ *
 *  The sound's steps                                                  *
 * ------------------------------------------------------------------ */

KC_TEST(sound_steps_and_stored_volumes) {
  boot();
  CHECK(sound::stepOf(VOL_OFF) == 0 && sound::stepOf(VOL_EFFECTS) == 1 && sound::stepOf(VOL_LOW) == 2 &&
            sound::stepOf(VOL_HIGH) == 3,
        "the steps are OFF, EFFECTS, LOW, HIGH");
  for (uint8_t i = 0; i < VOL_STEPS; i++) CHECK(sound::stepOf(sound::volumeOfStep(i)) == i, "step %u round trip", i);
  CHECK(sound::volumeOfStep(9) == VOL_HIGH, "clamped at the top");
  CHECK(VOL_OFF == 0 && VOL_LOW == 1 && VOL_HIGH == 2 && VOL_EFFECTS == 3, "the stored values: 0, 1, 2 as ever, EFFECTS 3");

  /* what older records say still reads the same; 3 is EFFECTS; nonsense is HIGH */
  const uint8_t want[5] = {VOL_OFF, VOL_LOW, VOL_HIGH, VOL_EFFECTS, VOL_HIGH};
  for (uint8_t v = 0; v < 5; v++) {
    boot();
    save::Settings s = save::settings();
    s.volume = v == 4 ? 77 : v;
    save::setSettings(s);
    menu::begin();
    CHECK(sound::volume() == want[v], "stored %u loads as %u (%u)", s.volume, want[v], sound::volume());
  }
  sound::setVolume(5);
  CHECK(sound::volume() == VOL_HIGH, "a volume out of range is ignored");

  /* the settings card: four steps (Down quieter, Up louder), no wrap, heard at once, kept when left */
  freshMenu();
  press(BTN_LEFT, 60, 400);
  press(BTN_A, 60, 600);
  static const uint8_t SEQ[] = {VOL_LOW, VOL_EFFECTS, VOL_OFF, VOL_OFF};
  for (uint8_t i = 0; i < 4; i++) {
    press(BTN_DOWN, 60, 150);
    CHECK(sound::volume() == SEQ[i], "Down %u: volume %u (%u)", i, SEQ[i], sound::volume());
  }
  press(BTN_UP, 60, 150);
  CHECK(sound::volume() == VOL_EFFECTS, "Up: EFFECTS (%u)", sound::volume());
  menuFor(host::nowMs() + 200);
  CHECK(gfx::get(1, 10) == BR_MAX && gfx::get(5, 10) == BR_LOW && gfx::get(9, 10) == BR_LOW,
        "EFFECTS: one of three segments lit");
  CHECK(gfx::get(7, 4) == BR_MAX && gfx::get(9, 2) == BR_MAX && gfx::get(9, 4) == 0 && gfx::get(7, 3) == 0,
        "and the sparkle by the speaker, not a bar");
  press(BTN_B, 60, 600);
  CHECK(save::settings().volume == VOL_EFFECTS, "leaving the settings keeps it (%u)", save::settings().volume);
}

KC_TEST(sound_picture_per_step) {
  boot();
  static const uint16_t SPK[12] = {0x020, 0x030, 0x038, 0x03E, 0x03E, 0x03E, 0x03E, 0x038, 0x030, 0x020, 0x000, 0x000};
  for (uint8_t i = 0; i < 12; i++) CHECK(pgm_read_word(&ICON_SET_SOUND[i]) == SPK[i], "speaker row %u", i);
  static const uint16_t GEAR[12] = {0x060, 0x36C, 0x3FC, 0x1F8, 0x79E, 0x79E, 0x1F8, 0x3FC, 0x36C, 0x060, 0x000, 0x000};
  static const uint16_t SCORES[12] = {0x3FC, 0xFFF, 0xBFD, 0xBFD, 0xDFB, 0x1F8, 0x0F0, 0x060, 0x060, 0x1F8, 0x000, 0x000};
  for (uint8_t i = 0; i < 12; i++) {
    CHECK(pgm_read_word(&ICON_SET_GEAR[i]) == GEAR[i], "gear row %u", i);
    CHECK(pgm_read_word(&ICON_SET_SCORES[i]) == SCORES[i], "scores row %u", i);
  }
  for (uint8_t step = 0; step < VOL_STEPS; step++) {
    gfx::clear();
    icons::drawSound(step);
    bool bar7 = gfx::get(7, 3) && gfx::get(7, 6), bar9 = gfx::get(9, 2) && gfx::get(9, 7),
         bar11 = gfx::get(11, 1) && gfx::get(11, 8);
    bool cross = gfx::get(8, 3) && gfx::get(9, 4) && gfx::get(10, 5) && gfx::get(11, 6) && gfx::get(11, 3) &&
                 gfx::get(10, 4) && gfx::get(9, 5) && gfx::get(8, 6);
    CHECK(bar7 == (step >= 2) && bar9 == (step >= 2) && bar11 == (step >= 3), "step %u: bars %d %d %d", step, bar7, bar9,
          bar11);
    /* EFFECTS: the sparkle (firmware/docs/sound-effects-mockups, option A), its middle dark */
    bool sparkle = gfx::get(9, 2) && gfx::get(9, 3) && gfx::get(7, 4) && gfx::get(8, 4) && !gfx::get(9, 4) &&
                   gfx::get(10, 4) && gfx::get(11, 4) && gfx::get(9, 5) && gfx::get(9, 6) && !gfx::get(9, 7);
    CHECK(sparkle == (step == 1), "step %u: the sparkle is %d", step, sparkle);
    if (step == 1) {
      int lit = 0;
      for (int8_t y = 0; y < 10; y++)
        for (int8_t x = 6; x < 12; x++) lit += gfx::get(x, y) != 0;
      CHECK(lit == 8, "step 1: the sparkle alone right of the speaker (%d px)", lit);
    }
    CHECK(cross == (step == 0), "step %u: the cross is %d", step, cross);
    CHECK(gfx::get(2, 5) == BR_MAX && box(1).n > 10 && box(1, BR_MAX, 10, 11).n == 0, "step %u: the speaker, rows 10-11 empty", step);
  }
}

/* ------------------------------------------------------------------ *
 *  EFFECTS in the piezo                                               *
 * ------------------------------------------------------------------ */

static const uint32_t PA_ = PIN_BIT(PB14), PB_ = PIN_BIT(PB15);

struct Drive {
  int toggles;
  bool bHigh;      // the second end was ever high (an antiphase drive)
  uint64_t ticks;  // virtual ticks covered
};

/* Step the ISR until it stops (or maxMs of its time has gone), watching the pins. */
static Drive drive(uint32_t maxMs = 100000) {
  Drive d = {0, false, 0};
  uint32_t last = R32_PB_OUT & (PA_ | PB_);
  while (R8_TMR1_INTER_EN && d.ticks < (uint64_t)maxMs * 16000) {
    d.ticks += R32_TMR1_CNT_END;
    sound::timerStep();
    uint32_t o = R32_PB_OUT & (PA_ | PB_);
    if (o & PB_) d.bHigh = true;
    if (o != last) d.toggles++;
    last = o;
  }
  return d;
}

static const uint8_t TUNE[] PROGMEM = {TEMPO(50), NT(A6, 4), RS(2), NT(C7, 2), GAP(0), NT(E7, 4), TUNE_END};

KC_TEST(sound_effects_level) {
  boot();
  sound::setVolume(VOL_EFFECTS);

  /* music(): silent, but it keeps time exactly and ends on time */
  sound::music(TUNE);
  CHECK(sound::musicPlaying(), "the tune is on");
  uint64_t t = 0;
  uint32_t last = R32_PB_OUT & (PA_ | PB_);
  int toggles = 0;
  while (t < 300 * 16000) {
    t += R32_TMR1_CNT_END;
    sound::timerStep();
    uint32_t o = R32_PB_OUT & (PA_ | PB_);
    if (o != last) toggles++;
    last = o;
  }
  CHECK(toggles == 0, "music() at EFFECTS: the piezo never moves (%d toggles)", toggles);
  CHECK(sound::musicPlaying(), "but the tune goes on");
  Drive d = drive();
  CHECK(d.toggles == 0, "silent to the end");
  CHECK(!sound::musicPlaying() && !R8_TMR1_INTER_EN, "and the tune ends");
  CHECK(fabs((double)(t + d.ticks) / 16000.0 - 600) < 2, "after %.1f ms, want 600", (double)(t + d.ticks) / 16000.0);

  /* the same tune at LOW sounds, and lasts as long (the time is the same) */
  sound::setVolume(VOL_LOW);
  sound::music(TUNE);
  d = drive();
  CHECK(d.toggles > 100 && fabs((double)d.ticks / 16000.0 - 600) < 2, "LOW: %d toggles, %.1f ms", d.toggles,
        (double)d.ticks / 16000.0);

  sound::setVolume(VOL_EFFECTS);

  /* effects, tones, a held note: heard, LOW's shape */
  sound::tone(4000, 10);
  d = drive();
  CHECK(d.toggles >= 78 && d.toggles <= 81 && !d.bHigh, "tone(): %d toggles, one end", d.toggles);
  static const Sfx FX[] PROGMEM = {{2000, 3000, 20, SFX_TONE}, {0, 0, 0, 0}};
  sound::sfx(FX);
  d = drive();
  CHECK(d.toggles > 20 && !d.bHigh, "sfx(): heard (%d)", d.toggles);
  sound::hold(A6);
  Drive h = {0, false, 0};
  uint32_t lastH = R32_PB_OUT & (PA_ | PB_);
  for (int i = 0; i < 400; i++) {
    sound::timerStep();
    uint32_t o = R32_PB_OUT & (PA_ | PB_);
    if (o & PB_) h.bHigh = true;
    if (o != lastH) h.toggles++;
    lastH = o;
  }
  CHECK(h.toggles > 300 && !h.bHigh, "hold(): heard, one end (%d)", h.toggles);
  sound::release();
  sound::stop();

  /* a held tone over a silent tune, and the cues that are effects */
  sound::music(TUNE);
  sound::cue(sound::CUE_CLICK);
  d = drive(20);
  CHECK(d.toggles > 5, "an effect over the silent tune sounds (%d)", d.toggles);
  sound::stop();
  sound::cue(sound::CUE_LAUNCH);  // a tune cue: silent
  d = drive();
  CHECK(d.toggles == 0, "the launch tune is silent at EFFECTS (%d)", d.toggles);
  sound::cue(sound::CUE_OK);
  d = drive();
  CHECK(d.toggles > 20, "the OK cue sounds (%d)", d.toggles);

  /* a tune kept and restored by the pause is still silent at EFFECTS, and still as long */
  sound::music(TUNE);
  sound::keepMusic();
  sound::stop();
  sound::restoreMusic();
  sound::pauseMusic(false);
  d = drive();
  CHECK(d.toggles == 0 && fabs((double)d.ticks / 16000.0 - 600) < 2, "a restored tune: silent (%d), %.1f ms",
        d.toggles, (double)d.ticks / 16000.0);
  sound::setVolume(VOL_HIGH);
}

static void ringDraw(bool) { gfx::px(1, 1, BR_MAX); }
static uint8_t ringVolumeInside;
static void ringAfter(ring::Answer) { ringVolumeInside = sound::volume(); }

KC_TEST(ring_rings_at_high_from_effects) {
  boot();
  sound::setVolume(VOL_EFFECTS);
  script({{300, 360, BTN_LEFT}});
  ringVolumeInside = 0;
  ring::run(ringDraw, ringAfter);
  /* the answer was taken while it rang, then the old volume came back */
  CHECK(ring::lastAnswer == ring::PRESSED, "answered");
  CHECK(sound::volume() == VOL_EFFECTS, "EFFECTS is back after the ring (%u)", sound::volume());

  /* while it rings the beeps are HIGH's (antiphase): check inside the ring with a hook on the first poll after a beep */
  boot();
  sound::setVolume(VOL_EFFECTS);
  static bool sawHigh;
  static uint8_t volDuring;
  sawHigh = false;
  volDuring = 0;
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms == 150) {
      volDuring = sound::volume();
      for (int i = 0; i < 400 && !sawHigh; i++) {
        sound::timerStep();
        if (R32_PB_OUT & PB_) sawHigh = true;
      }
    }
    return ms >= 500 && ms < 560 ? BTN_LEFT : 0;
  };
  ring::run(ringDraw, nullptr);
  CHECK(volDuring == VOL_HIGH, "rings at HIGH (%u)", volDuring);
  CHECK(sawHigh, "the beep drives both ends");
  CHECK(sound::volume() == VOL_EFFECTS, "and EFFECTS comes back (%u)", sound::volume());
}

/* ------------------------------------------------------------------ *
 *  B tapped: the mute                                                 *
 * ------------------------------------------------------------------ */

KC_TEST(menu_b_tap_mutes_and_unmutes) {
  const uint8_t starts[3] = {VOL_LOW, VOL_HIGH, VOL_EFFECTS};
  for (uint8_t k = 0; k < 3; k++) {
    freshMenu();
    sound::setVolume(starts[k]);
    uint32_t writes = host::flashWrites;
    press(BTN_B, 100, 700);
    CHECK(sound::volume() == VOL_OFF, "start %u: a B tap mutes (%u)", starts[k], sound::volume());
    CHECK(host::sleeps == 0 && !menu::inToolsCarousel() && menu::card() == 0, "still on the card");
    press(BTN_B, 100, 700);
    CHECK(sound::volume() == starts[k], "a second tap is back to %u (%u)", starts[k], sound::volume());
    CHECK(host::flashWrites - writes <= 2, "a write a tap at most (%u)", host::flashWrites - writes);
  }

  /* the speaker is shown for half a second, then the card is back; no name text restarted */
  freshMenu();
  static bool picSeen, pic;
  picSeen = pic = false;
  input::passHook = [] {  // the mute waits half a second inside the tick: look at the screen meanwhile
    if (!picSeen && sound::volume() == VOL_OFF) {
      picSeen = true;
      pic = gfx::get(8, 3) == BR_MAX && gfx::get(11, 6) == BR_MAX && gfx::get(11, 11) == 0 && gfx::get(0, 11) == 0;
    }
  };
  tapFrom = host::nowMs() + 50;
  tapBtn = BTN_B;
  tapLen = 100;
  menuFor(tapFrom + 800);
  input::passHook = nullptr;
  CHECK(picSeen && pic, "the speaker with its cross, 12 x 12, no bar");
  CHECK(gfx::get(0, 11) == BR_MAX, "the card and its bar again");
  CHECK(!text::active(), "no name restarted (at once)");

  /* booted muted: the first tap goes to LOW */
  freshMenu();
  save::Settings s = save::settings();
  s.volume = VOL_OFF;
  save::setSettings(s);
  menu::begin();
  CHECK(sound::volume() == VOL_OFF, "booted muted");
  press(BTN_B, 100, 700);
  CHECK(sound::volume() == VOL_LOW, "a tap unmutes to LOW (%u)", sound::volume());

  /* a name scrolling stops and is not started again */
  freshMenu();
  while (!text::active() && host::nowMs() < 5000) menuFor(host::nowMs() + 5);
  CHECK(text::active(), "the name scrolls");
  press(BTN_B, 100, 700);
  CHECK(!text::active() && sound::volume() == VOL_OFF, "the tap stopped it and muted");
  menuFor(host::nowMs() + 3000);
  CHECK(!text::active(), "it is not restarted");

  /* the mute is written at once */
  freshMenu();
  uint32_t writes = host::flashWrites;
  press(BTN_B, 100, 700);
  CHECK(host::flashWrites > writes && save::settings().volume == VOL_OFF, "the mute is in the saves (%u)", save::settings().volume);

  /* and when the board sleeps */
  freshMenu();
  press(BTN_B, 100, 700);
  script({{host::nowMs() + 100, host::nowMs() + 2000, BTN_B}, {host::nowMs() + 8000, host::nowMs() + 8500, WAKE_BUTTONS}});
  menuFor(host::nowMs() + 6000);
  CHECK(host::sleeps >= 1 && save::settings().volume == VOL_OFF, "a muted board that sleeps keeps it (%u)", save::settings().volume);
  save::begin(engine::numGames());
  CHECK(save::settings().volume == VOL_OFF, "also from the flash");
}

KC_TEST(tools_b_taps_back_and_holds_off) {
  /* in the TOOLS carousel: a tap is back to its card, a hold shows the ring and switches off, as on the main one */
  freshMenu();
  press(BTN_LEFT, 60, 600);
  press(BTN_LEFT, 60, 600);
  press(BTN_A, 60, 900);
  CHECK(menu::inToolsCarousel(), "TOOLS is open");
  uint32_t t = host::nowMs();
  script({{t + 100, t + 900, BTN_B}, {t + 3000, t + 5000, BTN_B}, {t + 9000, t + 9500, WAKE_BUTTONS}});
  menuFor(t + 850);
  CHECK(menu::inToolsCarousel() && gfx::get(6, 0) == BR_MID, "the ring fills (%u)", gfx::get(6, 0));
  menuFor(t + 2500);
  CHECK(menu::inToolsCarousel() && host::sleeps == 0, "let go before 1.5 s: still in TOOLS, still on");
  menuFor(t + 11000);
  CHECK(host::sleeps == 1, "held 1.5 s: off (%u)", host::sleeps);
  CHECK(menu::inToolsCarousel(), "and the wake comes back to TOOLS");
  CHECK(sound::volume() == VOL_HIGH, "no mute (%u)", sound::volume());
  press(BTN_B, 100, 700);
  CHECK(!menu::inToolsCarousel() && sound::volume() == VOL_HIGH, "B tapped: back, no mute");
}

KC_TEST(menu_b_hold_switches_off_never_mutes) {
  freshMenu();
  uint32_t t = host::nowMs();
  script({{t + 100, t + 1700, BTN_B}, {t + 6000, t + 6500, WAKE_BUTTONS}});
  menuFor(t + 3000);
  CHECK(host::sleeps >= 1, "B held 1.5 s switches the board off");
  CHECK(sound::volume() == VOL_HIGH, "and does not mute (%u)", sound::volume());
  menuFor(t + 9000);
  CHECK(sound::volume() == VOL_HIGH, "nor does the release (%u)", sound::volume());

  /* a hold let go before 1.5 s but past the ring's start: no mute either */
  freshMenu();
  t = host::nowMs();
  script({{t + 100, t + 1100, BTN_B}});
  menuFor(t + 2500);
  CHECK(sound::volume() == VOL_HIGH && host::sleeps == 0, "a 1 s hold: no mute, no sleep (%u)", sound::volume());

  /* B + A is the exit, not a mute: B tapped with A down */
  freshMenu();
  t = host::nowMs();
  script({{t + 100, t + 250, BTN_B | BTN_A}});
  menuFor(t + 1500);
  CHECK(sound::volume() == VOL_HIGH, "B with A: no mute (%u)", sound::volume());
}

KC_TEST(menu_demo_press_only_ends_it) {
  boot();
  host::deadlineMs = 400000;
  scriptVbusFrom(0);
  script({{40000, 40100, BTN_B}});
  scriptVbusFrom(0);
  menu::enter();
  menuFor(39000);
  menuFor(40500);
  CHECK(sound::volume() == VOL_HIGH, "in the demo a B press only ends it (%u)", sound::volume());
}

/* ------------------------------------------------------------------ *
 *  The pause's Up / Down                                              *
 * ------------------------------------------------------------------ */

static uint32_t qFrames;
static void qReset() { qFrames = 0; }
static uint8_t qFrame() {
  qFrames++;
  gfx::clear();
  gfx::px((int8_t)(qFrames % 12), 5, BR_MAX);
  return GAME_ON;
}
static const GameDef QPROBE = {qReset, qFrame, "QPROBE", "SCORE ", NULL, NULL, NULL, NULL, 0};

static uint32_t qF1, qF2, qF3, qW1, qW2;
static uint8_t qVol[8];
static bool qPicLow, qPicBack, qPicOff, qPicClamp;

static bool at(int x, int y, uint8_t v) { return display::fb[x * MATRIX_H + y] == v; }

static uint8_t qScript(uint32_t ms) {
  if (ms >= 1000 && ms < 1400) return BTN_B | BTN_A;  // paused at 1.4 s
  if (ms == 1500) {
    qF1 = qFrames;
    qW1 = host::flashWrites;
    qVol[0] = sound::volume();
  }
  if (ms >= 2000 && ms < 2060) return BTN_DOWN;  // HIGH -> LOW
  if (ms == 2200) {
    qVol[1] = sound::volume();
    qPicLow = at(9, 4, BR_MAX) && at(11, 4, 0) && at(8, 8, 0) && at(2, 5, BR_MAX);
  }
  if (ms == 3200) qPicBack = at(8, 8, BR_MAX) && at(4, 3, BR_MAX) && at(6, 5, BR_OFF);  // the pause again after 1 s
  if (ms >= 3500 && ms < 3560) return BTN_DOWN;                                          // LOW -> EFFECTS
  if (ms == 3700) qVol[2] = sound::volume();
  if (ms >= 4000 && ms < 4060) return BTN_DOWN;  // EFFECTS -> OFF
  if (ms == 4200) {
    qVol[3] = sound::volume();
    qPicOff = at(8, 3, BR_MAX) && at(11, 6, BR_MAX);
  }
  if (ms >= 4500 && ms < 4560) return BTN_DOWN;  // stays OFF
  if (ms == 4700) {
    qVol[4] = sound::volume();
    qPicClamp = at(8, 3, BR_MAX);
  }
  if (ms == 5000) {
    qF2 = qFrames;
    qW2 = host::flashWrites;
  }
  if (ms >= 5100 && ms < 5160) return BTN_UP;  // OFF -> EFFECTS
  if (ms == 5400) qVol[5] = sound::volume();
  if (ms >= 5500 && ms < 5560) return BTN_UP;  // -> LOW
  if (ms >= 5900 && ms < 5960) return BTN_UP;  // -> HIGH
  if (ms >= 6300 && ms < 6360) return BTN_UP;  // stays HIGH
  if (ms == 6600) qVol[6] = sound::volume();
  if (ms >= 6700 && ms < 6760) return BTN_DOWN;  // -> LOW: what the round leaves behind
  if (ms == 7500) qF3 = qFrames;
  if (ms >= 8000 && ms < 9600) return BTN_B | BTN_A;  // held to the exit
  return 0;
}

KC_TEST(pause_up_down_steps_the_sound) {
  boot();
  host::deadlineMs = 40000;
  qF1 = qF2 = qF3 = qW1 = qW2 = 0;
  memset(qVol, 0xEE, sizeof(qVol));
  qPicLow = qPicBack = qPicOff = qPicClamp = false;
  host::buttonScript = qScript;
  engine::runRound(QPROBE, 0);
  CHECK(qVol[0] == VOL_HIGH, "starts at HIGH (%u)", qVol[0]);
  CHECK(qVol[1] == VOL_LOW, "Down: LOW (%u)", qVol[1]);
  CHECK(qPicLow, "the speaker with two bars is shown (12 x 12, the pause picture gone)");
  CHECK(qPicBack, "and after a second the pause picture is back");
  CHECK(qVol[2] == VOL_EFFECTS, "Down: EFFECTS (%u)", qVol[2]);
  CHECK(qVol[3] == VOL_OFF && qPicOff, "Down: OFF, with the cross (%u)", qVol[3]);
  CHECK(qVol[4] == VOL_OFF && qPicClamp, "Down at the end: stays OFF (%u)", qVol[4]);
  CHECK(qVol[5] == VOL_EFFECTS, "Up: EFFECTS (%u)", qVol[5]);
  CHECK(qVol[6] == VOL_HIGH, "Up past HIGH: stays HIGH (%u)", qVol[6]);
  CHECK(qF1 > 0 && qF2 == qF1 && qF3 == qF1, "the round stayed paused throughout (%u %u %u frames)", qF1, qF2, qF3);
  CHECK(qW2 > qW1, "each step is written in the pause (%u -> %u)", qW1, qW2);
  CHECK(save::settings().volume == VOL_LOW, "the last one is kept: LOW (%u)", save::settings().volume);
  CHECK(sound::volume() == VOL_LOW, "and the sound is at it (%u)", sound::volume());

  /* the menu can't write a stale volume back: its settings are written from sound::volume() */
  menu::enter();
  uint32_t t = host::nowMs();
  script({{t + 100, t + 160, BTN_LEFT}, {t + 500, t + 560, BTN_A}, {t + 900, t + 960, BTN_UP}, {t + 1300, t + 1360, BTN_B}});
  menuFor(t + 2500);
  CHECK(save::settings().volume == VOL_HIGH, "the settings card changed it to HIGH and that is what is kept (%u)",
        save::settings().volume);
  save::begin(engine::numGames());
  CHECK(save::settings().volume == VOL_HIGH, "after a reboot too");
}

static uint8_t pPlain;
static uint8_t qSleepScript(uint32_t ms) {
  if (ms >= 1000 && ms < 1400) return BTN_B | BTN_A;
  if (ms >= 2000 && ms < 2060) return BTN_DOWN;  // HIGH -> LOW
  if (ms >= 70000 && ms < 70500) return WAKE_BUTTONS;
  if (ms == 72000) pPlain = save::settings().volume;  // after the sleep: written before it
  if (ms >= 74000 && ms < 75600) return BTN_B | BTN_A;
  return 0;
}

KC_TEST(pause_sleep_writes_the_volume) {
  boot();
  host::deadlineMs = 150000;
  pPlain = 0xEE;
  host::buttonScript = qSleepScript;
  engine::runRound(QPROBE, 0);
  CHECK(host::sleeps == 1, "the pause slept");
  CHECK(pPlain == VOL_LOW, "the volume was written before the sleep (%u)", pPlain);
}

KC_TEST(pause_up_down_do_not_start_the_chord_window) {
  /* Up then B + A tapped one after the other (the exit's way in) still works: the Up isn't a resume's start */
  boot();
  host::deadlineMs = 40000;
  static uint32_t f1, f2;
  f1 = f2 = 0;
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms >= 1000 && ms < 1400) return BTN_B | BTN_A;
    if (ms >= 2000 && ms < 2060) return BTN_UP;
    if (ms == 2300) f1 = qFrames;
    if (ms == 3000) f2 = qFrames;
    if (ms >= 4000 && ms < 5600) return BTN_B | BTN_A;
    return 0;
  };
  engine::runRound(QPROBE, 0);
  CHECK(f1 > 0 && f1 == f2, "still paused after Up (%u %u)", f1, f2);
}
