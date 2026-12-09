#include "menu.h"

#include "battery.h"
#include "brand.h"

#include "display.h"
#include "engine.h"
#include "gfx.h"
#include "hw.h"
#include "icons.h"
#include "input.h"
#include "keep.h"
#include "power.h"
#include "save.h"
#include "sound.h"
#include "text.h"
#include "timers.h"
#include "version.h"
#include "kcapi.h"

/* A game's icon and name: with the KC API the owner's slot has its own (engine.h); without it the
   GameDef's, read as before, so the stock image stays the same bytes. */
#if KC_API
#define ICON_ROWS uint16_t rows[MATRIX_H]
#define GAME_ICON(g) engine::gameIcon(g, rows)
#define GAME_NAME(g) engine::gameName(g)
#else
#define ICON_ROWS
#define GAME_ICON(g) engine::game(g).icon
#define GAME_NAME(g) engine::game(g).name
#endif

namespace menu {

#define NAME_SETTLE_MS 700   // pause on a game this long -> its name scrolls
#define SLIDE_STEPS 6        // 2 px a step
#define SLIDE_STEP_MS 18
#define CLEAR_HOLD_MS 2000   // A held this long on SCORES clears them
#define OFF_HOLD_MS 1500     // B held this long on a card switches the board off
#define OFF_RING_MS 400      // ...and from here the exit's ring fills round the edge, so the hold is seen
#define ENTER_FADE_MS 120    // the menu comes up out of the dark
#define RUN_SLOW_STEPS 3     // a held Left/Right: this many cards as ever (300, 120, 120 ms)...
#define FAST_STEP_MS 80      // ...then one every 80 ms, with a quick slide: 30 cards in about 2.5 s
#define FAST_SLIDE_STEPS 3   // 4 px a step
#define FAST_SLIDE_STEP_MS 12
#define MUTE_SHOW_MS 500     // the speaker's picture after a B tap
#define DEMO_HOLD_MS 1500    // the demo shows the icon again this long after the name has gone by
/* The cell. On the cell a
   menu nobody has touched for DIM_AFTER_MS fades to DIM_FADE over
   DIM_RAMP_MS; a touch brings it back at once. No current cap (the
   levels are the brightness control). The
   levels are the original ones: cards, names, values and the bar's thumb
   at BR_MAX (CARD_LEVEL). */
#define CARD_LEVEL BR_MAX
#define DIM_AFTER_MS 5000
#define DIM_FADE 128
#define DIM_RAMP_MS 400

enum Screen : uint8_t { GAMES, TOOLS, SETTINGS };
/* (A game is taken out of the library from the page over the USB link, never from the gear.) */
enum Item : uint8_t { IT_SOUND, IT_SLEEP, IT_SCORES, IT_VERSION, N_ITEMS };

static Screen screen;
static uint8_t selected;      // the main carousel's card under the cursor (a test reads it)
static uint8_t toolSel;       // the TOOLS carousel's
static bool inTools;          // the TOOLS carousel is the screen to come back to (after a tool's round, a sleep)

/* The main carousel: the games' table without its tools, in its order
   (registry.cpp), then the TOOLS card and the gear. */
#define CARD_TOOLS 0xFE
#define CARD_GEAR 0xFF
#define MAX_CARDS 48
static uint8_t mainCards[MAX_CARDS];
static uint8_t nMain;
static uint8_t item;
/* The settings carousel (as the TOOLS one: Left/Right between its cards): setItems[] in order, setSel the card
   under the cursor, item what it is. */
static uint8_t setItems[N_ITEMS];
static uint8_t nSet;
static uint8_t setSel;
static void buildItems() {
  nSet = 0;
  for (uint8_t it = 0; it < N_ITEMS; it++) {
    setItems[nSet++] = it;
  }
}
static save::Settings cfg;    // the settings being edited
static uint32_t settledAt, textAt;
static bool nameDone;
static uint8_t runBtn, runLen;  // the Left/Right being held and how many cards it has run through
static uint32_t stepAt;         // when the next fast step is due
static bool demo;               // on USB, left alone: the carousel turns by itself
static uint32_t textEndAt;      // when the last text finished scrolling
static uint8_t offRing;         // the off hold's ring on screen: its pixels + 1 (0: not shown)
static bool fading;             // the menu is coming up out of the dark (enter())
static uint32_t fadeAt;
static uint16_t bHeldMs;        // how long the B being held has been down (the tap that mutes is a short one)
static bool bWithA;             // A was down meanwhile
static bool dimmed;             // left alone on the cell: fading to, or at, DIM_FADE
static uint32_t dimAt;          // when that fade began

/* A slide's offsets: fast off the mark, settling into place (the same
   times as the even 2 px steps they replace). */
static const uint8_t EASE[SLIDE_STEPS] = {3, 6, 8, 10, 11, 12};
static const uint8_t EASE_FAST[FAST_SLIDE_STEPS] = {5, 9, 12};
static char valueText[40];  // " MIN 2.31V RESETS 255 F14 R7FFFF" at most

static const char LBL_SOUND[] PROGMEM = "SOUND ";
static const char LBL_SLEEP[] PROGMEM = "SLEEP ";
static const char LBL_SCORES[] PROGMEM = "HOLD A TO CLEAR SCORES";
static const char LBL_VERSION[] PROGMEM = "VERSION " KC_VERSION;
static const char* const SOUND_NAMES[VOL_STEPS] = {"OFF", "EFFECTS", "LOW", "HIGH"};  // by step (sound::stepOf)

/* The sound setting lives in sound:: (the pause in a round steps it too); cfg.volume is only a copy made when
   the record is written, so the menu can never write back a stale one. */
static void commitSettings() {
  cfg.volume = sound::volume();
  save::setSettings(cfg);
}

static uint8_t mutedStep;  // the step the B tap muted from (0: none since the power-up)

/* The main card holding game g (the TOOLS card for a tool), or 0. */
static uint8_t cardOf(uint8_t g) {
  bool tool = g < engine::numGames() && (engine::game(g).flags & GF_TOOL);
  for (uint8_t c = 0; c < nMain; c++)
    if (mainCards[c] == (tool ? CARD_TOOLS : g)) return c;
  return 0;
}

#if KC_API
/* The cards, built at start (begin()). Only the KC API build: the stock
   image's code stays as it was. */
static void buildCards() {
  nMain = 0;
  for (uint8_t g = 0; g < engine::numGames() && nMain < MAX_CARDS - 2; g++)
    if (!(engine::game(g).flags & GF_TOOL)) mainCards[nMain++] = g;
  if (engine::numTools()) mainCards[nMain++] = CARD_TOOLS;
  mainCards[nMain++] = CARD_GEAR;
}
#endif

void begin() {
#if KC_API
  buildCards();
#else
  nMain = 0;
  for (uint8_t g = 0; g < engine::numGames() && nMain < MAX_CARDS - 2; g++)
    if (!(engine::game(g).flags & GF_TOOL)) mainCards[nMain++] = g;
  if (engine::numTools()) mainCards[nMain++] = CARD_TOOLS;
  mainCards[nMain++] = CARD_GEAR;
#endif
  uint8_t last = engine::gameOfSlot(save::lastGame());  // stored as the game's record slot
  selected = cardOf(last);
  toolSel = 0;
  for (uint8_t i = 0; i < engine::numTools(); i++)
    if (engine::toolGame(i) == last) toolSel = i;
  inTools = false;
  cfg = save::settings();
  if (cfg.volume > VOL_EFFECTS) cfg.volume = VOL_HIGH;  // 0..3 are the stored volumes; anything else is not ours
  if (cfg.sleep > 3) cfg.sleep = 1;
  sound::setVolume(cfg.volume);
  mutedStep = 0;
}

/* ------------------------------------------------------------------ *
 *  Drawing                                                            *
 * ------------------------------------------------------------------ */

/* The carousel's cards: the games and the TOOLS card, then the settings
   (the gear). */
static uint8_t numCards() { return nMain; }
static bool isGear(uint8_t card) { return mainCards[card] == CARD_GEAR; }
static bool isTools(uint8_t card) { return mainCards[card] == CARD_TOOLS; }

static void drawGame(uint8_t card, int8_t ox, int8_t oy) {
  uint8_t e = mainCards[card];
  ICON_ROWS;
  gfx::drawIconP(e == CARD_GEAR ? ICON_SET_GEAR : (e == CARD_TOOLS ? ICON_TOOLS : GAME_ICON(e)), CARD_LEVEL, ox, oy);
}

static void drawTool(uint8_t i, int8_t ox, int8_t oy) {
  ICON_ROWS;
  gfx::drawIconP(GAME_ICON(engine::toolGame(i)), CARD_LEVEL, ox, oy);
}

/* Row 11, the main carousel's bar: a dim line, the bright two pixels at this card's place (no groups). */
static void drawBar(int8_t oy) {
  uint8_t n = numCards();
  int8_t at = n > 1 ? (int8_t)((selected * (MATRIX_W - 2) + (n - 1) / 2) / (n - 1)) : 0;
  gfx::hline(0, (int8_t)(MATRIX_W - 1), (int8_t)(11 + oy), BR_LOW);
  gfx::hline(at, (int8_t)(at + 1), (int8_t)(11 + oy), CARD_LEVEL);
}

/* Row 11 of the TOOLS carousel: a dotted track (inside the TOOLS card), the bright thumb at the tool's place. */
static void drawToolBar(int8_t oy) {
  uint8_t n = engine::numTools();
  int8_t at = n > 1 ? (int8_t)((toolSel * (MATRIX_W - 2) + (n - 1) / 2) / (n - 1)) : 0;
  for (int8_t x = 0; x < MATRIX_W; x += 2) gfx::px(x, (int8_t)(11 + oy), BR_LOW);
  gfx::hline(at, (int8_t)(at + 1), (int8_t)(11 + oy), CARD_LEVEL);
}

/* k of n segments lit, across rows 10-11. */
static void drawSegments(uint8_t k, uint8_t n, int8_t ox, int8_t oy) {
  int8_t w = (int8_t)((MATRIX_W + 1) / n - 1);
  for (uint8_t i = 0; i < n; i++) {
    int8_t x = (int8_t)(ox + i * (w + 1));
    gfx::fillRect(x, (int8_t)(10 + oy), w, 2, i < k ? CARD_LEVEL : BR_LOW);
  }
}

/* A settings item at ox, oy (the carousel slides it sideways; the hold bar of SCORES and GAMES at holdMs). */
static void drawItem(uint8_t it, int8_t ox, int8_t oy, uint16_t holdMs) {
  switch (it) {
    case IT_SOUND: {
      uint8_t step = sound::stepOf(sound::volume());
      icons::drawSound(step, oy, ox);  // the speaker, a bar a step (the cross for OFF)
      drawSegments(step, 3, ox, oy);   // EFFECTS 1, LOW 2, HIGH 3
      break;
    }
    case IT_SLEEP:
      gfx::drawIconP(ICON_SET_SLEEP, CARD_LEVEL, ox, oy);
      drawSegments((uint8_t)(cfg.sleep + 1), 4, ox, oy);
      break;
    case IT_SCORES: {
      gfx::drawIconP(ICON_SET_SCORES, CARD_LEVEL, ox, oy);
      int8_t n = (int8_t)((uint32_t)holdMs * MATRIX_W / CLEAR_HOLD_MS);
      gfx::fillRect(ox, (int8_t)(10 + oy), MATRIX_W, 2, BR_LOW);
      if (n) gfx::fillRect(ox, (int8_t)(10 + oy), n, 2, BR_MAX);
      break;
    }
    case IT_VERSION:  // "1.0" in the 3x5 digits, rows 3-7; the text says it too
      static_assert(KC_VERSION_MAJOR < 10 && KC_VERSION_MINOR < 10, "the card's picture fits one digit each side");
      gfx::digit((int8_t)(2 + ox), (int8_t)(3 + oy), KC_VERSION_MAJOR, CARD_LEVEL);
      gfx::px((int8_t)(6 + ox), (int8_t)(7 + oy), CARD_LEVEL);
      gfx::digit((int8_t)(8 + ox), (int8_t)(3 + oy), KC_VERSION_MINOR, CARD_LEVEL);
      break;
  }
}

static void redraw() {
  text::stop();
  gfx::clear();
  if (screen == GAMES) {
    drawGame(selected, 0, 0);
    drawBar(0);
  } else if (screen == TOOLS) {
    drawTool(toolSel, 0, 0);
    drawToolBar(0);
  } else {
    drawItem(item, 0, 0, 0);
  }
  display::flush();
}

static void settle() {
  settledAt = millis();
  nameDone = false;
}

/* Sideways: the old card leaves, the new one comes in from dir's side
   (steps 6 = 2 px a step, 18 ms each; 3 = the quick slide of a long hold);
   in the main carousel, the TOOLS one or the settings'. */
static void slideGames(uint8_t from, int8_t dir, uint8_t steps) {
  bool tools = screen == TOOLS, sets = screen == SETTINGS;
  uint8_t to = tools ? toolSel : (sets ? setSel : selected);
  for (int8_t k = 1; k <= steps; k++) {
    int8_t o = (int8_t)(steps == SLIDE_STEPS ? EASE[k - 1] : EASE_FAST[k - 1]);
    gfx::clear();
    if (sets) {
      drawItem(setItems[from], (int8_t)(-dir * o), 0, 0);
      drawItem(setItems[to], (int8_t)(dir * (MATRIX_W - o)), 0, 0);
    } else if (tools) {
      drawTool(from, (int8_t)(-dir * o), 0);
      drawTool(to, (int8_t)(dir * (MATRIX_W - o)), 0);
      drawToolBar(0);
    } else {
      drawGame(from, (int8_t)(-dir * o), 0);
      drawGame(to, (int8_t)(dir * (MATRIX_W - o)), 0);
      drawBar(0);
    }
    display::flush();
    engine::wait(steps == SLIDE_STEPS ? SLIDE_STEP_MS : FAST_SLIDE_STEP_MS);
  }
}

/* Into the TOOLS carousel (dir 1: it comes up from below the TOOLS card)
   or back out of it (-1). */
static void slideTools(int8_t dir) {
  for (int8_t k = 1; k <= SLIDE_STEPS; k++) {
    int8_t o = (int8_t)EASE[k - 1];
    gfx::clear();
    int8_t mainY = (int8_t)(dir > 0 ? -o : -(MATRIX_H - o));
    int8_t toolY = (int8_t)(dir > 0 ? MATRIX_H - o : o);
    drawGame(selected, 0, mainY);
    drawBar(mainY);
    drawTool(toolSel, 0, toolY);
    drawToolBar(toolY);
    display::flush();
    engine::wait(SLIDE_STEP_MS);
  }
}

/* Into the settings carousel (dir 1: it comes up from below the gear card) or back out of it (-1), as the
   TOOLS carousel does. */
static void slideSettings(int8_t dir) {
  for (int8_t k = 1; k <= SLIDE_STEPS; k++) {
    int8_t o = (int8_t)EASE[k - 1];
    gfx::clear();
    int8_t mainY = (int8_t)(dir > 0 ? -o : -(MATRIX_H - o));
    int8_t setY = (int8_t)(dir > 0 ? MATRIX_H - o : o);
    drawGame(selected, 0, mainY);
    drawBar(mainY);
    drawItem(item, 0, setY, 0);
    display::flush();
    engine::wait(SLIDE_STEP_MS);
  }
}

static void launchAnimation() {
  for (uint8_t r = 1; r < 10; r += 2) {
    gfx::dim(4);
    gfx::circle(5, 5, (int8_t)r, BR_MAX);
    if (r > 1) gfx::circle(5, 5, (int8_t)(r - 1), BR_MID);
    display::flush();
    engine::wait(35);
  }
  engine::fadeTo(0, 120);
  gfx::clear();
  display::flush();
  display::setFade(256);
}

void enter() {
  input::flush();  // swallow buttons held from the wake gesture or a game's exit
  display::setFade(256);
  screen = inTools ? TOOLS : GAMES;
  demo = false;
  runLen = 0;
  offRing = 0;
  dimmed = false;
  display::setFade(0);  // tick() brings it up over ENTER_FADE_MS, the buttons live meanwhile
  fadeAt = millis();
  fading = true;
  redraw();
  settle();
}

/* ------------------------------------------------------------------ *
 *  The two screens                                                    *
 * ------------------------------------------------------------------ */

/* What stays under a scrolling text: the carousel's position bar, a
   setting's value (rows 10-11). The text has rows 2-8. */
static void drawFooter() {
  if (screen == GAMES) {
    drawBar(0);
  } else if (screen == TOOLS) {
    drawToolBar(0);
  } else if (item == IT_SOUND || item == IT_SLEEP || item == IT_SCORES) {
    drawItem(item, 0, 0, 0);
    gfx::fillRect(0, 0, MATRIX_W, 10, BR_OFF);
  }
}

static void startText(const char* labelP, const char* ram) {
  gfx::clear();
  drawFooter();
  display::flush();
  text::startP2(labelP, ram);
  text::level(CARD_LEVEL);
  text::bandOnly();  // the footer stays put
  textAt = millis();
}

static const char LBL_SETTINGS[] PROGMEM = "SETTINGS";
static const char LBL_TOOLS[] PROGMEM = "TOOLS";

static const char* cardName(uint8_t card) {
  uint8_t e = mainCards[card];
  return e == CARD_GEAR ? LBL_SETTINGS : (e == CARD_TOOLS ? LBL_TOOLS : GAME_NAME(e));
}

/* The name of what is under the cursor, on this screen. */
static const char* shownName() {
  return screen == TOOLS ? GAME_NAME(engine::toolGame(toolSel)) : cardName(selected);
}

static const char SPACE_BEST[] = "  BEST ";

/* Scroll the name of what is under the cursor. A game with a record says it after the name ("BRICKS  BEST
   1240"); the TOOLS card, the gear and the tools say their
   names only. */
static void startName() {
  uint16_t best = 0;
  if (screen == GAMES && !isGear(selected) && !isTools(selected))
    best = save::hiScore(engine::saveSlot(mainCards[selected]));
  if (best) {
    strcpy(valueText, SPACE_BEST);
    utoa(best, valueText + sizeof(SPACE_BEST) - 1, 10);
    startText(shownName(), valueText);
  } else {
    startText(shownName(), NULL);
  }
}

static void openSettings() {
  text::stop();
  engine::keepVolume();
  sound::cue(sound::CUE_CLICK);
  screen = SETTINGS;
  buildItems();
  setSel = 0;
  item = setItems[0];
  runLen = 0;
  slideSettings(1);
  redraw();
  settle();
}

/* One card on, sound and slide included, in the carousel on screen. The
   demo moves silently. */
static uint8_t& cursor() { return screen == TOOLS ? toolSel : (screen == SETTINGS ? setSel : selected); }
static uint8_t cardsHere() { return screen == TOOLS ? engine::numTools() : (screen == SETTINGS ? nSet : numCards()); }

static void goTo(uint8_t to, int8_t dir, bool fast, bool quiet) {
  uint8_t& at = cursor();
  uint8_t from = at;
  at = to;
  if (screen == SETTINGS) item = setItems[setSel];
  text::stop();
  if (!quiet) sound::cue(sound::CUE_CLICK);
  slideGames(from, dir, fast ? FAST_SLIDE_STEPS : SLIDE_STEPS);
  redraw();
  settle();
}

static void stepCard(int8_t dir, bool fast, bool quiet) {
  uint8_t at = cursor();
  uint8_t n = cardsHere();
  goTo((uint8_t)((at + (dir > 0 ? 1 : n - 1)) % n), dir, fast, quiet);
}

/* The menu hands the screen over (a round, the goodbye, a ring): no
   dimming left behind. */
static void handOver() {
  display::setFade(256);
  dimmed = fading = false;
}

static void goToSleep() {
  text::stop();
  handOver();
  engine::keepVolume();  // a mute made here is kept
  brand::sleep();  // goodbye, sleep, hello after the Left + A wake
  enter();
}

/* Left/Right: a press or a repeat steps once, as ever. A hold that has run
   through RUN_SLOW_STEPS cards then steps on a clock of its own, faster,
   with the quick slide. */
static void tickCarousel() {
  bool left = input::repeated(BTN_LEFT), right = input::repeated(BTN_RIGHT);
  uint8_t btn = right ? BTN_RIGHT : (left ? BTN_LEFT : 0);
  if (runLen && !input::held(runBtn)) runLen = 0;  // let go
  bool fast = runLen >= RUN_SLOW_STEPS;
  if (fast && btn == runBtn) btn = 0;  // the input's slow repeat has handed over to our clock
  if (fast && !btn && (int32_t)(millis() - stepAt) >= 0) btn = runBtn;
  if (!btn) return;
  if (btn != runBtn || !runLen) {  // a new press, or the other way
    runBtn = btn;
    runLen = 0;
    fast = false;
  }
  /* A hold stops at the carousel's ends (the first card, the last): only a
     new press goes round. So a long hold is the way to either end. */
  if (runLen) {
    uint8_t at = cursor();
    uint8_t n = cardsHere();
    if (btn == BTN_RIGHT ? at == n - 1 : at == 0) return;
  }
  uint32_t t0 = millis();
  stepCard(btn == BTN_RIGHT ? 1 : -1, fast, false);
  if (runLen < 255) runLen++;
  stepAt = t0 + FAST_STEP_MS;
}

static void openTools() {
  text::stop();
  sound::cue(sound::CUE_CLICK);
  screen = TOOLS;
  inTools = true;
  runLen = 0;
  slideTools(1);
  redraw();
  settle();
}

static void leaveTools() {
  text::stop();
  sound::cue(sound::CUE_BACK);
  screen = GAMES;
  inTools = false;
  runLen = 0;
  slideTools(-1);
  redraw();
  settle();
  input::flush();  // a B still held for 'back' mustn't go on to switch the board off
}

static int8_t launch(uint8_t game) {
  text::stop();
  engine::keepVolume();  // a mute made in the carousel is kept
  sound::cue(sound::CUE_CLICK);
  save::setLastGame(engine::saveSlot(game));
  launchAnimation();
  return (int8_t)game;
}

/* B held on a card: after OFF_RING_MS the card dims and the exit's ring
   fills round the edge (engine::drawExitRing, as leaving a game); full, at
   OFF_HOLD_MS, the board switches off. Let go before and the card is back.
   True while the hold has the screen. */
static bool tickOffHold() {
  uint16_t h = input::held(BTN_A) ? 0 : input::heldMs(BTN_B);  // B + A is the exit's, not ours
  if (h >= OFF_HOLD_MS) {
    goToSleep();
    return true;
  }
  if (h >= OFF_RING_MS) {
    uint8_t p = (uint8_t)((uint32_t)(h - OFF_RING_MS) * 255 / (OFF_HOLD_MS - OFF_RING_MS));
    uint8_t n = (uint8_t)(p / 6 + 1);  // redrawn about 43 times on the way, not at every pass
    if (n != offRing) {
      text::stop();
      gfx::clear();
      if (screen == TOOLS) drawTool(toolSel, 0, 0);
      else drawGame(selected, 0, 0);
      gfx::dim(3);
      engine::drawExitRing(p, true);
      display::flush();
      offRing = n;
    }
    return true;
  }
  if (offRing) {  // let go in time: the card again, without its name starting over
    offRing = 0;
    redraw();
    settle();
    nameDone = true;
  }
  return false;
}

/* B tapped on the main carousel: the sound off, and back to the step it
   was. The speaker for half a second; a name scrolling stops and is not started again. */
static void toggleMute() {
  uint8_t step = sound::stepOf(sound::volume());
  bool unmute = step == 0;
  if (unmute) {
    step = mutedStep ? mutedStep : sound::stepOf(VOL_LOW);  // booted muted: LOW
  } else {
    mutedStep = step;
    step = 0;
  }
  sound::setVolume(sound::volumeOfStep(step));
  if (unmute) sound::cue(sound::CUE_OK);  // heard at the new volume
  bool nameSeen = nameDone || text::active();
  text::stop();
  gfx::clear();
  icons::drawSound(step);
  display::flush();
  engine::wait(MUTE_SHOW_MS);
  redraw();
  settle();
  nameDone = nameSeen;
}

static int8_t tickGames() {
  /* A B tap = pressed and let go inside OFF_RING_MS, with A never down meanwhile (B + A is the exit). The
     hold is read first, while B is still down: a longer one is the switch-off's, never a mute. */
  bool muteTap = input::released(BTN_B);
  if (input::held(BTN_B)) {
    uint16_t h = input::heldMs(BTN_B);
    if (h > bHeldMs) bHeldMs = h;
    if (input::held(BTN_A)) bWithA = true;
  }
  if (muteTap) {
    muteTap = bHeldMs < OFF_RING_MS && !bWithA;
    bHeldMs = 0;
    bWithA = false;
  } else if (!input::held(BTN_B)) {
    bHeldMs = 0;
    bWithA = false;
  }
  if (tickOffHold()) return -1;
  tickCarousel();
  if (input::pressed(BTN_A)) {
    if (isGear(selected)) {
      openSettings();
      return -1;
    }
    if (isTools(selected)) {
      openTools();
      return -1;
    }
    return launch(mainCards[selected]);
  }
  if (muteTap) toggleMute();
  if (!nameDone && !text::active() && millis() - settledAt >= NAME_SETTLE_MS) {
    startName();
    nameDone = true;
  }
  return -1;
}

/* The TOOLS carousel: Left/Right as the main one, A runs the tool, B goes
   back to the TOOLS card, B held switches the board off. Up and Down do
   nothing here, as on the main carousel. */
static int8_t tickTools() {
  tickCarousel();
  if (input::heldMs(BTN_B) >= OFF_HOLD_MS && !input::held(BTN_A)) {
    goToSleep();
    return -1;
  }
  if (input::pressed(BTN_A)) return launch(engine::toolGame(toolSel));
  if (input::pressed(BTN_B)) {
    leaveTools();
    return -1;
  }
  if (!nameDone && !text::active() && millis() - settledAt >= NAME_SETTLE_MS) {
    startName();
    nameDone = true;
  }
  return -1;
}

/* The demo (on USB, left alone): each card's icon, its name scrolling,
   the icon again, then the next card. */
static void tickDemo() {
  uint32_t now = millis();
  if (!nameDone && !text::active() && now - settledAt >= NAME_SETTLE_MS) {
    startName();
    nameDone = true;
  } else if (nameDone && !text::active() &&
             now - (settledAt > textEndAt ? settledAt : textEndAt) >= DEMO_HOLD_MS) {
    stepCard(1, false, true);
  }
}

/* Events this screen didn't use mustn't fire on the next one. */
static void dropLeftovers() {
  input::pressed(BTN_ALL);
  input::repeated(BTN_ALL);
  input::released(BTN_ALL);
}

static void leaveSettings() {
  commitSettings();
  sound::cue(sound::CUE_BACK);
  screen = GAMES;
  runLen = 0;
  slideSettings(-1);
  redraw();
  settle();
  input::flush();  // a B still held for 'back' mustn't go on to switch the board off
}

/* VERSION's text: the version, then what the board has to report: the
   cell's lowest reading since the wake (battery::watch()), and the
   watchdog's resets with the reason of the last (keep.h). */
static void versionText() {
  char* s = valueText;
  *s = 0;
  if (battery::lowestMv()) {
    strcpy(s, " MIN ");
    battery::voltsText(s + 5, battery::lowestMv());
    s += strlen(s);
  }
  uint8_t resets = save::watchdogResets();
  if (resets) {  // the board hung and the watchdog restarted it
    strcpy(s, " RESETS ");
    utoa(resets, s + 8, 10);
    /* and why the last one: "H 1A2B4" hung at that address of the image,
       "F5 1A2B4" exception 5 there; an R before an address in RAM. Look it
       up in the image's build/kcusb.lst. */
    uint32_t why = save::watchdogWhy();
    if (why) {
      s += strlen(s);
      *s++ = ' ';
      if (keep::whyCause(why) == keep::WHY_HANG) {
        *s++ = 'H';
      } else {
        *s++ = 'F';
        utoa(keep::whyCause(why), s, 10);
        s += strlen(s);
      }
      *s++ = ' ';
      if (keep::whyInRam(why)) *s++ = 'R';
      utoa(keep::whyAddress(why), s, 16);
      for (; *s; s++)
        if (*s >= 'a') *s = (char)(*s - 32);  // the font's capitals
    }
  }
  startText(LBL_VERSION, valueText);
}

static void settingText() {
  static const char* const SLEEPS[] = {"15S", "30S", "60S", "2MIN"};
  switch (item) {
    case IT_SOUND: startText(LBL_SOUND, SOUND_NAMES[sound::stepOf(sound::volume())]); break;
    case IT_SLEEP: startText(LBL_SLEEP, SLEEPS[cfg.sleep]); break;
    case IT_VERSION: versionText(); break;
    default: startText(LBL_SCORES, NULL); break;
  }
}

/* The settings carousel, as the TOOLS one: Left/Right between the items (tickCarousel), B goes back to the gear.
   Up and Down change the item's value (the sound, the sleep time); A held on SCORES clears them. */
static void tickSettings() {
  if (input::pressed(BTN_B)) {
    text::stop();
    leaveSettings();
    return;
  }
  tickCarousel();
  int8_t d = input::repeated(BTN_UP) ? 1 : (input::repeated(BTN_DOWN) ? -1 : 0);
  if (d && item != IT_SCORES && item != IT_VERSION) {
    save::Settings was = cfg;
    uint8_t wasVolume = sound::volume();
    switch (item) {
      case IT_SOUND:  // the steps OFF, EFFECTS, LOW, HIGH: no wrap
        sound::setVolume(sound::volumeOfStep((uint8_t)constrain((int8_t)sound::stepOf(sound::volume()) + d, 0, VOL_STEPS - 1)));
        break;
      case IT_SLEEP: cfg.sleep = (uint8_t)constrain(cfg.sleep + d, 0, 3); break;
    }
    sound::cue(memcmp(&was, &cfg, sizeof(cfg)) || wasVolume != sound::volume() ? sound::CUE_OK : sound::CUE_CLICK);
    redraw();
    settle();
  }
  if (item == IT_SCORES) {
    uint16_t h = input::heldMs(BTN_A);
    static uint16_t shown;
    if (h || shown) {
      if (text::active()) text::stop();
      if (h >= CLEAR_HOLD_MS) {
#if KC_API
        save::clearScores();
        kc::clearRecords();  // the library's games keep their own (kcapi.h)
        sound::cue(sound::CUE_OK);
        engine::scrollP(PSTR("CLEARED"));
#else
        save::clearScores();
        sound::cue(sound::CUE_OK);
        engine::scrollP(PSTR("CLEARED"));
#endif
        input::flush();
        h = 0;
      }
      gfx::clear();
      drawItem(item, 0, 0, h);
      display::flush();
      shown = h;
      settle();
      nameDone = true;
    }
  }
  if (!nameDone && !text::active() && millis() - settledAt >= NAME_SETTLE_MS) {
    settingText();
    nameDone = true;
  }
}

uint8_t card() { return selected; }
uint8_t cards() { return numCards(); }
bool inToolsCarousel() { return screen == TOOLS; }
uint8_t tool() { return toolSel; }

int8_t tick() {
  /* The alarm or a timer came due (timers.h): it rings over
     the menu, which then comes back as it was. */
  if (timers::due()) {
    text::stop();
    handOver();  // a ring is never dimmed (the menu dims again after it)
    timers::service();
    redraw();
    settle();
  }

  if (fading) {  // a step every 8 ms; whatever else draws meanwhile is drawn at the fade so far
    uint32_t t = millis() - fadeAt;
    uint16_t f = t >= ENTER_FADE_MS ? 256 : (uint16_t)((t / 8) * 8 * 256 / ENTER_FADE_MS);
    if (f != display::fade()) {
      display::setFade(f);
      display::flush();
    }
    fading = f < 256;
  }

  /* Left alone on the cell: the picture fades to DIM_FADE; a touch (any
     press, release or held button: input::lastActivity()) brings it back at
     once, before the screens below draw what the press asked for. Not on
     USB: nothing to save there, and the demo is the shop window. */
  bool alone = !hw::vbus() && !fading && millis() - input::lastActivity() >= DIM_AFTER_MS;
  if (alone && !dimmed) {
    dimmed = true;
    dimAt = millis();
  }
  if (dimmed && !alone && !fading) {
    dimmed = false;
    display::setFade(256);
    display::flush();
  } else if (dimmed && display::fade() > DIM_FADE) {  // a step every 8 ms, as the fade-in
    uint32_t t = millis() - dimAt;
    uint16_t f = t >= DIM_RAMP_MS ? DIM_FADE : (uint16_t)(256 - (t / 8) * 8 * (256 - DIM_FADE) / DIM_RAMP_MS);
    if (f != display::fade()) {
      display::setFade(f);
      display::flush();
    }
  }

  int8_t launch = -1;
  if (demo) {
    if (input::pressed(BTN_ALL)) {  // any press ends the demo, and does nothing else
      demo = false;
      input::flush();
      redraw();
      nameDone = true;
    } else if (!hw::vbus()) {
      demo = false;  // unplugged: the battery's rules, at once (below)
    } else {
      tickDemo();
    }
  } else if (screen == GAMES) {
    launch = tickGames();
  } else if (screen == TOOLS) {
    launch = tickTools();
  } else {
    tickSettings();
  }
  dropLeftovers();
  if (launch >= 0) {
    handOver();
    return launch;
  }

  if (text::active() && millis() - textAt >= TEXT_STEP_MS) {
    textAt += TEXT_STEP_MS;
    if (!text::step()) {  // the text is gone: the picture comes back
      textEndAt = millis();
      redraw();
    }
  }

  input::exitHold();  // B + A means nothing here: discard

  /* The sleep time, from the last touch. After a wake nobody followed up
     (no press at all since Left + A): WAKE_QUIET_MS, power.h. */
  uint32_t sleepMs = engine::idleSleepMs();
  if (millis() - input::lastActivity() >= sleepMs || power::leftAloneSinceWake()) {
    if (screen == SETTINGS) {
      commitSettings();
      screen = GAMES;
    }
    if (hw::vbus() && screen == TOOLS) {  // the demo turns the main carousel
      screen = GAMES;
      inTools = false;
    }
    if (hw::vbus()) {  // nothing to save on USB: a demo instead of sleep
      if (!demo) {
        demo = true;
        redraw();
        settle();
      }
    } else {
      goToSleep();
    }
  }
  return -1;
}

}  // namespace menu
