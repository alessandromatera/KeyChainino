#include "engine.h"

#include "brand.h"

#include "display.h"
#include "gfx.h"
#include "hw.h"
#include "icons.h"
#include "input.h"
#include "power.h"
#include "save.h"
#include "sound.h"
#include "text.h"
#include "timers.h"
#include "usblink.h"
#include "kcapi.h"

/* The owner's game keeps its record with its id (kcapi.h); nothing of it in a build without the KC API. */
#if KC_API
static bool kcRecordSet(uint16_t s) { return kc::submitScore(s); }
static uint16_t kcRecord() { return kc::record(); }
#else
static bool kcRecordSet(uint16_t) { return false; }
static uint16_t kcRecord() { return 0; }
#endif

namespace engine {

KC_SHARED("score") uint16_t score;
KC_SHARED("onleave") void (*onLeave)();
KC_SHARED("keepawake") bool keepAwake;

/* With the KC API the pool sits at a fixed address, the start of the RAM (kcabi.h's KC_POOL_BASE;
   tools/boot_ld.py places the section): a game file is linked for it. */
#if KC_API && !defined(KC_HOST)
__attribute__((section(".bss.kc_pool")))
#endif
alignas(8) uint8_t pool[POOL_BYTES];
static const GameDef* poolOwner;  // whose variables are in the pool (null: zeros, or nobody's)

void claimPool(const GameDef& g) {
  if (poolOwner == &g) return;
  sound::forget(pool, sizeof(pool));  // an effect playing from the old game's pool stops first
  memset(pool, 0, sizeof(pool));
  poolOwner = &g;
}

void dropPool() { poolOwner = nullptr; }

void borrowPool() {
  sound::forget(pool, sizeof(pool));
  memset(pool, 0, sizeof(pool));
  poolOwner = nullptr;
}

bool loadState(uint16_t tag, void* buf, uint8_t len) { return save::loadState(tag, buf, len); }
void storeState(uint16_t tag, const void* buf, uint8_t len) { save::storeState(tag, buf, len); }
#if KC_RADIO
bool loadVersus(uint16_t tag, uint8_t& mine, uint8_t& theirs) { return save::versus(tag, mine, theirs); }
void storeVersus(uint16_t tag, uint8_t mine, uint8_t theirs) { save::setVersus(tag, mine, theirs); }
#endif
void clearState(uint16_t tag) { save::clearState(tag); }
uint8_t loadItem(uint8_t id, void* buf, uint8_t max) { return save::loadItem(id, buf, max); }
void storeItem(uint8_t id, const void* buf, uint8_t len) { save::storeItem(id, buf, len); }
uint16_t loadMark(uint8_t slot) { return save::hiScore(slot); }
void storeMark(uint8_t slot, uint16_t v) {
  if (v) save::submitScore(slot, v);
  else save::clearScore(slot);
}

#define VOLUME_SHOW_MS 1000  // the pause's speaker picture stays this long

void keepVolume() {
  save::Settings s = save::settings();
  s.volume = sound::volume();
  save::setSettings(s);  // writes only if the volume differs from the stored one
}

#define GAME_IDLE_MIN_MS 60000  // a round with no button down this long ends and the board sleeps (the SLEEP setting can only lengthen it)
#define PAUSE_CHORD_MS 120  // a press while paused waits this long for the other of B + A

/* The sleep times the menu offers (save::Settings::sleep indexes this). */
static const uint16_t SLEEP_S[] = {15, 30, 60, 120};

uint32_t idleSleepMs() {
  uint8_t i = save::settings().sleep;
  if (i >= sizeof(SLEEP_S) / sizeof(SLEEP_S[0])) i = 1;
  return SLEEP_S[i] * 1000UL;
}

void wait(uint16_t ms) {
  uint32_t t0 = millis();
  while (millis() - t0 < ms) input::poll();
}

int8_t slide(Slide& s, uint16_t firstMs, uint16_t everyMs) {
  bool pl = input::pressed(BTN_LEFT), pr = input::pressed(BTN_RIGHT);
  return slideFrom(s, pl, pr, input::held(BTN_LEFT), input::held(BTN_RIGHT), firstMs, everyMs);
}

int8_t slideFrom(Slide& s, bool pl, bool pr, bool hl, bool hr, uint16_t firstMs, uint16_t everyMs) {
  int8_t d = (int8_t)((hr ? 1 : 0) - (hl ? 1 : 0));
  if (pl != pr) d = pr ? 1 : -1;  // a new press (one quicker than a frame, or made over the other) goes
  else if (d == 0 && hl && hr) d = s.dir;  // both down: the newer
  if (d == 0) {
    s.dir = 0;
    return 0;
  }
  if (d != s.dir || pl || pr) {  // a step at once, then the first wait
    s.dir = d;
    s.going = false;
    s.ms = 0;
    return d;
  }
  s.ms = (uint16_t)(s.ms + FRAME_MS);
  uint16_t wait = s.going ? everyMs : firstMs;
  if (s.ms < wait) return 0;
  s.ms = (uint16_t)(s.ms - wait);
  s.going = true;
  return d;
}

void fadeTo(uint16_t f, uint16_t ms) {
  uint32_t t0 = millis();
  int32_t from = display::fade();
  for (;;) {
    uint32_t t = millis() - t0;
    if (t >= ms) break;
    display::setFade((uint16_t)(from + ((int32_t)f - from) * (int32_t)t / ms));
    display::flush();
    wait(10);
  }
  display::setFade(f);
  display::flush();
}

void showFaceP(const uint16_t* iconP, uint16_t holdMs) {
  gfx::clear();
  gfx::drawIconP(iconP);
  display::flush();
  wait(holdMs);
  gfx::clear();
  display::flush();
}

/* Pump a started text scroll to completion; any button skips it. */
static void scrollRun() {
  uint32_t last = millis();
  input::flush();
  while (text::active()) {
    input::poll();
    if (input::pressed(BTN_ALL) || input::exitHold()) break;
    if (millis() - last >= TEXT_STEP_MS) {
      last += TEXT_STEP_MS;
      text::step();
    }
  }
  text::stop();
  gfx::clear();
  display::flush();
}

void scrollP(const char* msgP) {
  gfx::clear();
  display::flush();
  text::startP(msgP);
  scrollRun();
}

void scrollNumP(const char* labelP, uint16_t n) {
  static char num[6];
  utoa(n, num, 10);
  gfx::clear();
  display::flush();
  text::startP2(labelP, num);
  scrollRun();
}

static void endRound(uint8_t idx, const GameDef& g, uint8_t result) {
  input::flush();
  /* The last picture blinks while the tune starts, then fades. */
#if KC_API
  if (g.flags & GF_KC) {
    kc::endTune(result == GAME_WIN);  // its own melody, or the KC's cue
  } else
#endif
  if (result == GAME_WIN) {
    if (g.win) sound::music(g.win);
    else sound::cue(sound::CUE_WIN);
  } else {
    if (g.lose) sound::music(g.lose);
    else sound::cue(sound::CUE_LOSE);
  }
  for (uint8_t i = 0; i < 4; i++) {
    gfx::invert();
    display::flush();
    wait(110);
  }
  fadeTo(0, 300);
  gfx::clear();
  display::flush();
  display::setFade(256);
  showFaceP(result == GAME_WIN ? KeyChaininoFace : KeyChaininoSadFace, 700);
  if (result == GAME_WIN) scrollP(PSTR("YOU WIN"));
  if (g.flags & GF_SCORELESS) return;
  scrollNumP(g.scoreLabel, score);
  /* Always follow the score with the record: RECORD! when this round just
     set it (the record is the score on screen), otherwise the standing
     best to beat. */
#if KC_API
  const bool kcGame = (g.flags & GF_KC) != 0;  // its record is kept with its id (kcapi.h), not in a slot
#else
  const bool kcGame = false;
#endif
  if (kcGame ? kcRecordSet(score) : save::submitScore(saveSlot(idx), score)) {
    sound::cue(sound::CUE_RECORD);
    scrollP(PSTR("RECORD!"));
  } else {
    scrollNumP(PSTR("BEST "), kcGame ? kcRecord() : save::hiScore(saveSlot(idx)));
  }
}

/* The exit (B + A held). While it's held a ring round the screen's edge fills
   clockwise from the top's middle, a bright head on a dimmer trail: 44
   steps, so it runs smoothly (the bar along the top it replaced had 12).
   Full, it closes in like an iris, square by square to the middle: the
   menu's launch (circles opening from the middle) the other way round. */
#define EDGE_N (2 * (MATRIX_W - 1) + 2 * (MATRIX_H - 1))  // 44 pixels round the edge
#define IRIS_STEP_MS 32                                    // 6 squares: about 0.2 s, the exit's sweep

/* The edge's k-th pixel, clockwise from the top's middle. */
static void edgeAt(uint8_t k, int8_t& x, int8_t& y) {
  const uint8_t w = MATRIX_W - 1, h = MATRIX_H - 1;
  k = (uint8_t)((k + MATRIX_W / 2) % EDGE_N);
  if (k < w) {
    x = (int8_t)k, y = 0;  // the top, left to right
  } else if (k < w + h) {
    x = (int8_t)w, y = (int8_t)(k - w);  // the right side, down
  } else if (k < 2 * w + h) {
    x = (int8_t)(w - (k - w - h)), y = (int8_t)h;  // the bottom, right to left
  } else {
    x = 0, y = (int8_t)(h - (k - 2 * w - h));  // the left side, up
  }
}

void drawExitRing(uint8_t progress, bool track) {
  int8_t x, y;
  if (track)
    for (uint8_t k = 0; k < EDGE_N; k++) {
      edgeAt(k, x, y);
      gfx::px(x, y, BR_OFF);  // a dark frame: the way still to go
    }
  uint8_t n = (uint8_t)((progress * EDGE_N + 254) / 255);
  for (uint8_t k = 0; k < n; k++) {
    edgeAt(k, x, y);
    gfx::px(x, y, k + 2 >= n ? BR_MAX : BR_MID);
  }
}

void exitIris() {
  uint8_t pic[MATRIX_W * MATRIX_H];
  memcpy(pic, display::fb, sizeof(pic));
  for (int8_t k = 0; k < MATRIX_W / 2; k++) {
    int8_t hi = (int8_t)(MATRIX_W - 1 - k);
    for (int8_t x = 0; x < MATRIX_W; x++)
      for (int8_t y = 0; y < MATRIX_H; y++)
        display::fb[x * MATRIX_H + y] = (x < k || x > hi || y < k || y > hi) ? BR_OFF : pic[x * MATRIX_H + y];
    gfx::rect(k, k, (int8_t)(MATRIX_W - 2 * k), (int8_t)(MATRIX_H - 2 * k), BR_MAX);
    display::flush();
    wait(IRIS_STEP_MS);
  }
  gfx::clear();
  display::flush();
}

/* While B + A is held: the frozen picture, dimmed, inside the ring. */
static void drawExitBar(const uint8_t* frozen, uint8_t progress) {
  memcpy(display::fb, frozen, MATRIX_W * MATRIX_H);
  gfx::dim(3);
  drawExitRing(progress, true);
  display::flush();
}

/* Paused: the frozen picture, dimmed, with a pause mark (two bars) on a
   dark patch in the middle. */
static void drawPaused(const uint8_t* frozen) {
  memcpy(display::fb, frozen, MATRIX_W * MATRIX_H);
  gfx::dim(3);
  gfx::fillRect(3, 2, 7, 8, BR_OFF);
  gfx::fillRect(4, 3, 2, 6, BR_MAX);
  gfx::fillRect(7, 3, 2, 6, BR_MAX);
  display::flush();
}

/* The card, whatever kind: meanwhile the USB link answers "err busy"
   (usblink.h). */
void runGame(uint8_t idx) {
  usblink::setPlaying(true);
#if KC_API
  selectGame(idx);
#endif
#if KC_RADIO
  const GameDef& g = game(idx);
  if (g.flags & GF_TWO) runTwo(g);  // engine_two.cpp
  else runRound(g, idx);
#else
  runRound(game(idx), idx);
#endif
  usblink::setPlaying(false);
}

void runRound(const GameDef& g, uint8_t idx) {
  score = 0;
  randomSeed(micros() ^ ((uint32_t)idx << 24));  // human timing = decent entropy
  input::flush();

  gfx::clear();
  onLeave = nullptr;
  keepAwake = false;
  claimPool(g);
  g.reset();
  if (g.intro) sound::music(g.intro);

  static uint8_t frozen[MATRIX_W * MATRIX_H];
  bool isFrozen = false;
  uint16_t fadeIn = 0;
  display::setFade(0);
  display::flush();

  uint32_t idleMs = idleSleepMs();
  if (g.flags & GF_PATIENT) idleMs *= 4;
  if (idleMs < GAME_IDLE_MIN_MS) idleMs = GAME_IDLE_MIN_MS;  // a round may need a moment's thought

  /* B + A held: the picture freezes (isFrozen, kept in `frozen`) and the
     ring fills to the exit. Let go before it's full and the round is PAUSED:
     the picture stays, dimmed, the music stands still, and a press
     resumes. A pause never ends the round by itself: left alone it
     sleeps (on a cell) and wakes back into the pause. A game left alone
     on a cell pauses by itself, so it does the same; a tool sleeps and
     wakes to the menu. */
  bool paused = false;
  bool pending = false;  // a press while paused, waiting out the chord window
  bool chord = false;    // and B + A were both down in it
  uint32_t pressAt = 0;
  bool barShown = false;  // the exit's ring is on the screen over a pause
  uint32_t volumeAt = 0;  // the pause's speaker picture is on the screen, since then
  bool volumeShown = false;

  uint32_t last = millis();
  for (;;) {
    input::poll();
    usblink::poll();  // a command from the page meanwhile: "err busy" (usblink.h)

    /* The alarm or a timer came due (timers.h): it rings
       over the frozen game, which then carries on where it was (the ring
       puts the picture and the tune back). */
    if (timers::due()) {
      timers::service();
      last = millis();  // no catch-up burst of frames
      continue;
    }
    uint32_t now = millis();

    if (input::exitHold()) {  // back to the menu, no ceremony
      if (onLeave) onLeave();
      sound::stop();  // also ends the music's pause
      sound::cue(sound::CUE_EXIT);
      display::setFade(256);
      exitIris();
      return;
    }
    if (input::exitFrozen()) {
      if (!isFrozen) {  // (already frozen when this follows a pause)
        memcpy(frozen, display::fb, sizeof(frozen));
        isFrozen = true;
        sound::pauseMusic(true);
      }
      drawExitBar(frozen, input::exitProgress());
      last = now;
      barShown = true;
      pending = volumeShown = false;  // the presses of this chord are not a resume
      input::pressed(BTN_ALL);
      continue;
    }
    if (isFrozen && !paused) {  // let go before the bar was full: pause
      paused = true;
      pending = barShown = false;
      input::pressed(BTN_ALL);  // what is still down isn't a press
      drawPaused(frozen);
    }
    if (paused) {
      if (barShown) {  // B + A pressed again and let go: back to the pause picture
        barShown = volumeShown = false;
        drawPaused(frozen);
      }
      /* Up / Down in the pause: the sound one step louder / quieter (the steps OFF, EFFECTS, LOW, HIGH, no
         wrap), the speaker shown for a second, a click so it is heard. They don't resume, and don't start
         the chord window. */
      if (!pending) {
        bool up = input::pressed(BTN_UP), down = input::pressed(BTN_DOWN);
        if (up != down) {  // (both at once: nothing)
          int8_t step = (int8_t)sound::stepOf(sound::volume()) + (up ? 1 : -1);
          step = (int8_t)constrain(step, 0, VOL_STEPS - 1);
          sound::setVolume(sound::volumeOfStep((uint8_t)step));
          keepVolume();
          sound::cue(sound::CUE_CLICK);
          gfx::clear();
          icons::drawSound((uint8_t)step);
          display::flush();
          volumeShown = true;
          volumeAt = now;
        }
      }
      if (volumeShown && now - volumeAt >= VOLUME_SHOW_MS) {
        volumeShown = false;
        drawPaused(frozen);
      }
      /* Any single press resumes, but not at once: B + A pressed one
         after the other is the exit, and its first press must not resume. */
      if (input::pressed(BTN_ALL) && !pending) {
        pending = true;
        chord = false;
        pressAt = now;
      }
      if (pending && (input::buttons() & EXIT_BUTTONS) == EXIT_BUTTONS) chord = true;
      if (pending && now - pressAt >= PAUSE_CHORD_MS) {
        pending = false;
        if (!chord) {
          paused = isFrozen = volumeShown = false;
          memcpy(display::fb, frozen, sizeof(frozen));
          display::flush();
          sound::pauseMusic(false);
          input::flush();  // the press that resumed must not reach the game
          last = now;      // the frame clock starts again from here: no catch-up burst
        }
      }
    }

    /* Read the clock again: what ran since `now` (the resume's flush, a
       redraw) may have set the activity later than it, and now - activity
       would wrap to "idle for 49 days": a resume that slept at once. */
    uint32_t quietMs = millis() - input::lastActivity();
    if (paused && (quietMs >= idleMs || power::leftAloneSinceWake())) {
      /* A pause waits as long as it takes. On USB it just stays; on a
         cell the board sleeps to save it, and the wake (Left + A) comes
         straight back to the pause. */
      if (!hw::vbus()) {
        if (onLeave) onLeave();  // the progress is safe if the cell comes out meanwhile
        sound::keepMusic();
        display::setFade(256);
        brand::sleep();  // goodbye, sleep, and hello after the wake
        sound::restoreMusic();
        pending = barShown = volumeShown = false;
        drawPaused(frozen);
      }
      continue;
    }
    if (quietMs >= idleMs && !keepAwake) {
      if (!hw::vbus() && !(g.flags & GF_TOOL)) {  // a game on a cell: paused, and the lines above put it to sleep
        memcpy(frozen, display::fb, sizeof(frozen));
        paused = isFrozen = true;
        sound::pauseMusic(true);
        display::setFade(256);
        drawPaused(frozen);
        continue;
      }
      if (onLeave) onLeave();
      sound::stop();
      display::setFade(256);
      if (hw::vbus()) {  // no battery to save: back to the menu
        gfx::clear();
        display::flush();
      } else {
        brand::sleep();  // goodbye, sleep, and hello after the Left + A wake...
      }
      return;  // ...and the menu
    }

    if (!paused && now - last >= FRAME_MS) {
      last += FRAME_MS;
      /* after a blocking effect (or any hiccup) skip the lost frames
         instead of bursting to catch up */
      if (now - last > 4 * FRAME_MS) last = now;

      uint8_t r = g.frame();
      if (fadeIn < 256) {
        fadeIn = (uint16_t)(fadeIn + 32);
        display::setFade(fadeIn);
      }
      display::flush();
      if (r != GAME_ON) {
        display::setFade(256);
        endRound(idx, g, r);
        return;
      }
    }
  }
}

}  // namespace engine
