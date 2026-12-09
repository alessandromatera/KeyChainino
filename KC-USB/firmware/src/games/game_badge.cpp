/*
 * BADGE — a name typed on the board, then scrolled until a press. A card
 * with no score (the text is the owner's thing: engine::loadItem /
 * storeItem, save.h, ITEM_BADGE: 1..32 bytes of printable ASCII, and 0x7F
 * for the font's heart). Opens straight into SHOW if a text is stored,
 * else into the EDITOR.
 *
 *  SHOW      The text scrolls right to left through the scroller (the
 *            font, rows 2..8) at BR_HIGH, at the scroller's pace (50 ms a
 *            column), a short gap between passes, for as long as it is
 *            left: engine::keepAwake is set, the board never sleeps in it.
 *            No sound. Any press stops it and
 *            opens the EDITOR; that press does nothing there.
 *  EDITOR    The letter wheel, on the stored text with the cursor on its
 *            last character (an empty one opens on a single 'A'). The
 *            character at the cursor is big and centred at BR_HIGH, a
 *            sliver of the one before and after at the edges (BR_LOW), a
 *            space a steady dim bar on row 9; on row 10 the position: a
 *            pixel for each character at BR_LOW (scaled when the text is
 *            longer than the 12 columns), the cursor's at BR_HIGH.
 *            Up / Down   roll the character through the wheel, repeating
 *                        when held; Up = next (A, B ...). The wheel: A-Z,
 *                        space, 0-9, a-z, then ! ? . , ' - + & : / @ # * ( ) =
 *                        and the heart; it wraps both ways.
 *            Left / Right  move the cursor (Left at 0 stays); Right past
 *                        the last character adds one, up to 32 (then a low
 *                        buzz), starting at 'a' after a lowercase letter,
 *                        '0' after a digit, else 'A'.
 *            B (tap)     delete the character at the cursor, the rest
 *                        closes up. The only one: the text is empty, a
 *                        blinking underscore, and Up / Down start a new
 *                        one at 'A'.
 *            A (tap)     done: trailing spaces trimmed, stored, shown. An
 *                        empty text empties the slot, a low buzz, and stays.
 *            B + A, or the board sleeping, store the text too if it was
 *            changed (engine::onLeave: only saves). B + A is the way out,
 *            so it must not touch the text: B and A act on their release,
 *            and neither if the other came down while it was.
 *
 * Buttons that must be lifted first (the one that opened the editor) are
 * kept in P.ign, not flushed: input::flush() would mute them for the
 * engine's exit gesture too (see game_draw.cpp).
 *
 * Levels: the scroller BR_HIGH (the text module's level argument), the big
 * character BR_HIGH, the slivers and the length BR_LOW, the cursor mark
 * BR_HIGH. Nothing at BR_MAX.
 *
 * Sound: a tick for each wheel step, a blip for a cursor move, a lower blip
 * for a delete, a chime for done, a low buzz for no room / nothing to keep.
 *
 * No score. RAM: the Pool only.
 */
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "save.h"
#include "sound.h"
#include "text.h"

namespace badge {

#define GAP_FRAMES 15     // between two passes of the scroll
#define BLINK_HALF 12     // the empty text's underscore: 2 Hz
#define LEN_MAX BADGE_MAX

enum Mode : uint8_t { M_SHOW, M_EDIT };

/* ---- sound ---- */
const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(60), GAP(8), NT(G6, 1), NT(B6, 1), NT(D7, 1), NT(G6, 1), NT(D7, 2), NT(G7, 4), TUNE_END};

static const Sfx FX_DONE[] PROGMEM = {{2200, 2200, 45, SFX_TONE}, {0, 0, 10, 0}, {2900, 2900, 45, SFX_TONE},
                                      {0, 0, 10, 0},              {3500, 3500, 90, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_BUZZ[] PROGMEM = {{800, 400, 150, SFX_NOISE}, {0, 0, 0, 0}};

/* The letter wheel (in one string: an object this small would sit in RAM
   as a table; a string this long is flash). */
static const char WHEEL[] PROGMEM = "ABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789abcdefghijklmnopqrstuvwxyz!?.,'-+&:/@#*()=\x7f";
#define WHEEL_N (sizeof(WHEEL) - 1)

struct Pool {
  uint8_t mode;
  char text[LEN_MAX + 1];  // NUL-ended: the scroller reads it
  uint8_t len, cur;
  bool dirty;              // the text was changed in the editor
  uint8_t ign;             // buttons that must be lifted before they count
  bool aStart, aTouched, bStart, bTouched;
  uint8_t acc, gap, blink;
};
GAME_POOL(Pool);

/* ---- icons ---- */

const uint16_t ICON[12] PROGMEM = {
  0x0F0, 0x108, 0x7FE, 0x402, 0x5FA, 0x402,
  0x47A, 0x402, 0x4AA, 0x7FE, 0x000, 0x000
};

/* ---- the buttons, as this frame saw them (as in game_draw.cpp) ---- */

struct In {
  uint8_t pr, rel, rep;
  uint8_t phys;
};

static In readIn() {
  In in = {};
  uint8_t ign = P.ign;
  in.phys = input::buttons();
  for (uint8_t i = 0; i < 6; i++) {
    uint8_t b = (uint8_t)(1 << i);
    if (input::pressed(b)) in.pr |= b;
    if (input::released(b)) in.rel |= b;
    if (input::repeated(b)) in.rep |= b;
  }
  in.pr &= (uint8_t)~ign;
  in.rel &= (uint8_t)~ign;
  in.rep &= (uint8_t)~ign;
  P.ign &= in.phys;
  return in;
}

/* ---- the text ---- */

/* The length without trailing spaces. */
static uint8_t trimmedLen() {
  uint8_t n = P.len;
  while (n && P.text[n - 1] == ' ') n--;
  return n;
}

static void saveText() {
  uint8_t n = trimmedLen();
  engine::storeItem(ITEM_BADGE, n ? P.text : nullptr, n);
}

/* The card's way out (engine::onLeave): only saves. */
static void leave() {
  if (P.mode == M_EDIT && P.dirty) saveText();
}

static void startShow() {
  P.mode = M_SHOW;
  P.text[P.len] = 0;
  P.acc = P.gap = 0;
  engine::keepAwake = true;
  gfx::clear();
  text::startR(P.text, BR_HIGH);
  P.ign = (uint8_t)(P.ign | input::buttons());
}

static void startEdit() {
  P.mode = M_EDIT;
  text::stop();
  engine::keepAwake = false;
  if (P.len == 0) {
    P.text[0] = 'A';
    P.len = 1;
  }
  P.cur = (uint8_t)(P.len - 1);
  P.dirty = false;
  P.blink = 0;
  P.bStart = P.bTouched = P.aStart = P.aTouched = false;
  P.ign = (uint8_t)(P.ign | input::buttons());  // the press that stopped the scroll must be lifted first
}

void reset() {
  memset(&P, 0, sizeof(P));
  engine::onLeave = leave;
  uint8_t n = engine::loadItem(ITEM_BADGE, P.text, LEN_MAX);
  if (n > LEN_MAX) n = LEN_MAX;
  for (uint8_t i = 0; i < n; i++) {  // only what the font draws
    uint8_t c = (uint8_t)P.text[i];
    if (c < 0x20 || c > 0x7F) P.text[i] = '?';
  }
  P.len = n;
  P.text[n] = 0;
  if (n) startShow();
  else startEdit();
}

/* ---- SHOW ---- */

static void show() {
  In in = readIn();
  if (in.pr) {  // any press ends it, and does nothing more
    startEdit();
    return;
  }
  if (P.gap) {
    if (--P.gap == 0) {
      gfx::clear();
      text::startR(P.text, BR_HIGH);
      P.acc = 0;
    }
    return;
  }
  P.acc = (uint8_t)(P.acc + FRAME_MS);
  while (P.acc >= TEXT_STEP_MS) {
    P.acc = (uint8_t)(P.acc - TEXT_STEP_MS);
    if (!text::step()) {  // it has gone: a breath, and again
      P.gap = GAP_FRAMES;
      gfx::clear();
      break;
    }
  }
}

/* ---- the wheel ---- */

static uint8_t wheelIndex(char c) {
  for (uint8_t i = 0; i < WHEEL_N; i++) {
    if ((char)pgm_read_byte(&WHEEL[i]) == c) return i;
  }
  return 255;
}

static char wheelAt(uint8_t i) { return (char)pgm_read_byte(&WHEEL[i]); }

static void roll(int8_t dir) {
  if (P.len == 0) {  // an empty text: a new character, at 'A'
    P.text[0] = 'A';
    P.len = 1;
    P.cur = 0;
  } else {
    uint8_t i = wheelIndex(P.text[P.cur]);
    if (i == 255) i = dir > 0 ? (uint8_t)(WHEEL_N - 1) : 0;  // not on the wheel: next is A, previous the heart
    P.text[P.cur] = wheelAt((uint8_t)((i + WHEEL_N + dir) % WHEEL_N));
  }
  P.text[P.len] = 0;
  P.dirty = true;
  sound::tone(3200, 6);
}

static char startLetter(char before) {
  if (before >= 'a' && before <= 'z') return 'a';
  if (before >= '0' && before <= '9') return '0';
  return 'A';
}

static void moveRight() {
  if (P.len == 0) return;
  if (P.cur + 1 < P.len) {
    P.cur++;
    sound::tone(2400, 20);
  } else if (P.len < LEN_MAX) {
    P.text[P.len] = startLetter(P.text[P.len - 1]);
    P.len++;
    P.text[P.len] = 0;
    P.cur++;
    P.dirty = true;
    sound::tone(2400, 20);
  } else {
    sound::sfx(FX_BUZZ);
  }
}

static void moveLeft() {
  if (P.len == 0 || P.cur == 0) return;
  P.cur--;
  sound::tone(2400, 20);
}

static void del() {
  if (P.len == 0) return;
  memmove(P.text + P.cur, P.text + P.cur + 1, (size_t)(P.len - P.cur - 1));
  P.len--;
  P.text[P.len] = 0;
  if (P.cur >= P.len) P.cur = P.len ? (uint8_t)(P.len - 1) : 0;
  P.dirty = true;
  sound::tone(1500, 30);
}

static void done() {
  uint8_t n = trimmedLen();
  if (n == 0) {  // nothing to keep: the slot is emptied, and stays here
    P.len = 0;
    P.text[0] = 0;
    P.cur = 0;
    engine::storeItem(ITEM_BADGE, nullptr, 0);
    P.dirty = false;
    sound::sfx(FX_BUZZ);
    return;
  }
  P.len = n;
  P.text[n] = 0;
  saveText();
  sound::sfx(FX_DONE);
  startShow();
}

/* x of the character i of n on row 10: one a column, or spread over the 12 when there are more. */
static int8_t barX(uint8_t i, uint8_t n) {
  if (n <= MATRIX_W) return (int8_t)(i + (MATRIX_W - n) / 2);
  return (int8_t)((uint16_t)i * (MATRIX_W - 1) / (n - 1));
}

static void edit() {
  In in = readIn();
  if (in.pr & BTN_B) {
    P.bStart = true;
    P.bTouched = (in.phys & BTN_A) != 0;
  }
  if (in.pr & BTN_A) {
    P.aStart = true;
    P.aTouched = (in.phys & BTN_B) != 0;
  }
  if (P.bStart && ((in.phys | in.pr) & BTN_A)) P.bTouched = true;  // B + A: nothing of either
  if (P.aStart && ((in.phys | in.pr) & BTN_B)) P.aTouched = true;

  bool doneNow = false, delNow = false;
  if (in.rel & BTN_A) {
    doneNow = P.aStart && !P.aTouched;
    P.aStart = false;
  }
  if (in.rel & BTN_B) {
    delNow = P.bStart && !P.bTouched;
    P.bStart = false;
  }
  if (!(in.phys & BTN_A) && !(in.rel & BTN_A)) P.aStart = false;
  if (!(in.phys & BTN_B) && !(in.rel & BTN_B)) P.bStart = false;

  if (doneNow) {
    done();
    if (P.mode == M_SHOW) return;
  } else if (delNow) {
    del();
  }

  if (in.rep & BTN_UP) roll(1);
  if (in.rep & BTN_DOWN) roll(-1);
  if (in.rep & BTN_RIGHT) moveRight();
  if (in.rep & BTN_LEFT) moveLeft();

  gfx::clear();
  if (P.len == 0) {  // empty: a blinking underscore
    P.blink = (uint8_t)((P.blink + 1) % (2 * BLINK_HALF));
    if (P.blink < BLINK_HALF) gfx::hline(4, 7, 8, BR_HIGH);
    return;
  }
  char c = P.text[P.cur];
  text::drawChar(c, BR_HIGH);
  if (c == ' ') gfx::hline(3, 8, 9, BR_LOW);  // a space: a steady dim bar
  if (P.cur > 0) {
    char p = P.text[P.cur - 1];
    uint8_t w = text::charWidth(p);
    if (w) text::drawCharAt(p, (int8_t)(2 - w), BR_LOW);
  }
  if (P.cur + 1 < P.len) text::drawCharAt(P.text[P.cur + 1], 10, BR_LOW);
  for (uint8_t i = 0; i < P.len; i++) gfx::px(barX(i, P.len), 10, BR_LOW);
  gfx::px(barX(P.cur, P.len), 10, BR_HIGH);
}

uint8_t frame() {
  if (P.mode == M_SHOW) show();
  else edit();
  return GAME_ON;
}

/* For the tests. */
uint8_t testMode() { return P.mode; }
uint8_t testLen() { return P.len; }
uint8_t testCur() { return P.cur; }
const char* testText() { return P.text; }
bool testDirty() { return P.dirty; }

}  // namespace badge

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "BADGE";
static const char LABEL[] PROGMEM = "SCORE ";

extern const GameDef GAME_BADGE = {badge::reset, badge::frame, NAME, LABEL, badge::ICON,
                                   badge::TUNE_INTRO, NULL, NULL, GF_SCORELESS | GF_PATIENT | GF_TOOL, 0};
