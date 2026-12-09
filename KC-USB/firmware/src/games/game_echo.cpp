/*
 * ECHO — a memory game on six pads, one per button. The pads sit on the
 * screen the way the buttons sit on the board: the D-pad's four in a cross
 * on the left, B and A on the right (B a little lower than A). Each pad has
 * its own note of a pentatonic scale. The game plays a sequence (the pad
 * lights and sounds); repeat it with the buttons. Every round adds a step
 * and the playback gets faster. A wrong press (or five idle seconds) ends
 * the round. Score = rounds completed; 32 steps win.
 *
 * Levels: the pads rest at BR_LOW while the game plays and at BR_MID
 * while it is your turn (so you can tell whose turn it is); a lit pad is
 * BR_MAX; at the end the pad you should have pressed flashes and the one
 * you pressed shows at BR_HIGH.
 */
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace echo {

#define ECHO_MAX 32
#define PADS 6
#define SHOW_BASE_MS 400  // a pad stays lit this long in round 1...
#define SHOW_MIN_MS 150   // ...down to this
#define SHOW_STEP_MS 10   // quicker by this much per step of the sequence
#define FIRST_GAP_MS 500  // dark beat before the first pad of a playback
#define INPUT_TIMEOUT_MS 5000
#define FEEDBACK_MS 160   // a pressed pad stays lit this long
#define OK_MS 650         // pause after a round before the next playback
#define FAIL_MS 1100

/* ---- sound ---- */
const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(65), NT(C6, 2), NT(D6, 2), NT(E6, 2), NT(G6, 2), NT(A6, 2), NT(C7, 3), RS(1),
    NT(A6, 2), NT(G6, 2), NT(E6, 2), NT(G6, 2), NT(C7, 6), TUNE_END};
const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(90), NT(A6, 2), NT(G6, 2), NT(E6, 2), NT(D6, 3), NT(C6, 3), NT(A5, 8), TUNE_END};
const uint8_t TUNE_WIN[] PROGMEM = {
    TEMPO(60), NT(C6, 2), NT(E6, 2), NT(G6, 2), NT(A6, 2), NT(C7, 2), NT(E7, 2), NT(G7, 4),
    RS(1), NT(E7, 2), NT(G7, 2), NT(A7, 2), NT(C8, 12), TUNE_END};

static const Sfx FX_OK[] PROGMEM = {{1568, 1568, 45, SFX_TONE}, {2093, 2093, 70, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_WRONG[] PROGMEM = {{300, 200, 140, SFX_TONE}, {250, 150, 200, SFX_NOISE}, {0, 0, 0, 0}};

/* The pads, by index: 0 Up, 1 Right, 2 Down, 3 Left, 4 B, 5 A. Top-left of
   each 2x2 pad; its button; its note (C D E G A C: a pentatonic scale, low
   to high from Left across the cross to B and A). */
static const uint8_t PAD_X[PADS] PROGMEM = {2, 4, 2, 0, 7, 10};
static const uint8_t PAD_Y[PADS] PROGMEM = {1, 4, 7, 4, 6, 4};
static const uint8_t PAD_BTN[PADS] PROGMEM = {BTN_UP, BTN_RIGHT, BTN_DOWN, BTN_LEFT, BTN_B, BTN_A};
static const uint16_t PAD_HZ[PADS] PROGMEM = {1319, 1568, 1175, 1047, 1760, 2093};

enum Phase : uint8_t { P_GAP, P_SHOW, P_AWAIT, P_OK, P_FAIL };

/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  Sfx fxPad[2];  // the note of a pad, built when played
  uint8_t seq[ECHO_MAX];
  uint8_t level;  // the sequence's length
  uint8_t step;   // position in the playback or in your repeat
  Phase phase;
  uint16_t acc;
  int8_t litPad;     // the pad you pressed, lit for litMs
  uint16_t litMs;
  int8_t wrongPad;   // the wrong press (-1: none, you timed out)
};
GAME_POOL(Pool);

static uint16_t showMs() {
  int16_t ms = SHOW_BASE_MS - SHOW_STEP_MS * (int16_t)P.level;
  return ms < SHOW_MIN_MS ? SHOW_MIN_MS : (uint16_t)ms;
}

static void playPad(uint8_t p, uint8_t ms) {
  uint16_t hz = pgm_read_word(&PAD_HZ[p]);
  P.fxPad[0] = {hz, hz, ms, SFX_TONE};
  P.fxPad[1] = {0, 0, 0, 0};
  sound::sfx(P.fxPad);
}

static void extend() {
  P.seq[P.level++] = (uint8_t)random(PADS);
  P.step = 0;
  P.phase = P_GAP;
  P.acc = 0;
}

void reset() {
  engine::score = 0;
  P.level = 0;
  P.litPad = -1;
  P.litMs = 0;
  P.wrongPad = -1;
  extend();
}

static void draw() {
  gfx::clear();
  uint8_t base = P.phase == P_AWAIT ? BR_MID : BR_LOW;
  bool blink = (P.acc / 120) & 1;
  for (uint8_t p = 0; p < PADS; p++) {
    uint8_t v = base;
    if (P.phase == P_SHOW && p == P.seq[P.step]) v = BR_MAX;
    if (P.litMs && p == P.litPad) v = BR_MAX;
    if (P.phase == P_FAIL) {
      if (p == P.seq[P.step]) v = blink ? BR_MAX : BR_LOW;
      else if ((int8_t)p == P.wrongPad) v = BR_HIGH;
    }
    gfx::fillRect(pgm_read_byte(&PAD_X[p]), pgm_read_byte(&PAD_Y[p]), 2, 2, v);
  }
}

uint8_t frame() {
  P.acc += FRAME_MS;
  if (P.litMs) P.litMs = P.litMs > FRAME_MS ? P.litMs - FRAME_MS : 0;

  switch (P.phase) {
    case P_GAP:
      input::pressed(BTN_ALL);  // taps during the playback don't count
      if (P.acc >= (P.step == 0 ? FIRST_GAP_MS : showMs() / 2)) {
        playPad(P.seq[P.step], 160);
        P.phase = P_SHOW;
        P.acc = 0;
      }
      break;

    case P_SHOW:
      input::pressed(BTN_ALL);
      if (P.acc >= showMs()) {
        P.step++;
        P.acc = 0;
        if (P.step >= P.level) {  // your turn
          P.step = 0;
          P.phase = P_AWAIT;
        } else {
          P.phase = P_GAP;
        }
      }
      break;

    case P_AWAIT: {
      int8_t pressedPad = -1;
      for (uint8_t p = 0; p < PADS && pressedPad < 0; p++) {
        if (input::pressed(pgm_read_byte(&PAD_BTN[p]))) pressedPad = (int8_t)p;
      }
      if (pressedPad >= 0) {
        P.acc = 0;
        if (pressedPad == (int8_t)P.seq[P.step]) {
          P.litPad = pressedPad;
          P.litMs = FEEDBACK_MS;
          playPad((uint8_t)pressedPad, 120);
          P.step++;
          if (P.step >= P.level) {  // the whole sequence: round done
            engine::score = P.level;
            P.phase = P_OK;
          }
        } else {
          P.wrongPad = pressedPad;
          sound::sfx(FX_WRONG);
          P.phase = P_FAIL;
        }
      } else if (P.acc >= INPUT_TIMEOUT_MS) {
        P.wrongPad = -1;
        sound::sfx(FX_WRONG);
        P.phase = P_FAIL;
      }
      break;
    }

    case P_OK:
      input::pressed(BTN_ALL);
      if (P.acc >= 200 && P.acc < 200 + FRAME_MS) sound::sfx(FX_OK);
      if (P.acc >= OK_MS) {
        if (P.level >= ECHO_MAX) return GAME_WIN;
        extend();
      }
      break;

    case P_FAIL:
      input::pressed(BTN_ALL);
      if (P.acc >= FAIL_MS) return GAME_LOSE;
      break;
  }

  draw();
  return GAME_ON;
}

}  // namespace echo

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "ECHO";
static const char LABEL[] PROGMEM = "SCORE ";
/* Echo: the six pads, the cross on the left and B, A on the right */
static const uint16_t ICON[12] PROGMEM = {
  0x000, 0x00C, 0x00C, 0x000, 0xC33, 0xC33,
  0x180, 0x18C, 0x00C, 0x000, 0x000, 0x000
};

extern const GameDef GAME_ECHO = {echo::reset, echo::frame, NAME, LABEL, ICON,
                                  echo::TUNE_INTRO, echo::TUNE_LOSE, echo::TUNE_WIN, 0};
