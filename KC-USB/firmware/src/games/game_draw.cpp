/*
 * DRAW — a 12 x 12 pixel editor with 8 saved pictures and a slideshow. A
 * card with no score (the owner's things go in the DataFlash items:
 * engine::loadItem / storeItem, save.h, ITEM_PICTURE(0..7), the format in
 * picture.h). Opens on the GALLERY on the last slot used (slot 1 at first).
 *
 *  GALLERY   One picture at a time, full screen, as drawn. When the slot
 *            changes (and when the card opens) its number 1..8 shows for
 *            0.6 s in the 3x5 digits. An empty slot is a dotted frame with
 *            a small cross, all at BR_LOW: never a drawing.
 *            Left / Right  the previous / next slot (wraps; repeats).
 *            A             edit this slot (an empty one starts all off).
 *            B (tap)       the SLIDESHOW of the pictures that aren't empty,
 *                          from this one; with none, a low buzz.
 *            Down (2 s)    empty this slot: a bar fills along row 11 while
 *                          it is held, a sweep sounds when it is done; let
 *                          go early and nothing happens.
 *  EDITOR    The picture with a cursor that blinks (~4 Hz) between the
 *            pixel's own light and the brush; where those are one light
 *            (or the brush is OFF over an off pixel) it blinks against a
 *            contrasting one, so it never disappears. A brush change shows
 *            the brush solid at the cursor for 0.4 s (not the eraser: off
 *            would hide the cursor).
 *            D-pad     the cursor, a pixel a press, repeating when held;
 *                      it stops at the edges.
 *            A         paints the brush; held while the cursor moves it
 *                      paints every pixel it passes. On a pixel that
 *                      already has the brush's light, A clears it instead,
 *                      and held it clears that light (only) on the way.
 *            B (tap)   the next brush: MAX, HIGH, MID, LOW, OFF (the
 *                      eraser), round again. The four lights and off: never
 *                      BRIGHT, which looks like HIGH (the DIM brush went
 *                      with the 1-unit light, 2026-11-21: a stored
 *                      picture's DIM pixels show BR_LOW's light).
 *            B (0.8 s) done: the picture is stored (all off = the slot is
 *                      emptied) and the gallery shows it, with a chime.
 *            B + A, or the board sleeping, store it too (engine::onLeave)
 *            and change nothing else. B + A is the way out, so it must
 *            not touch the picture: B acts on its release and only if A
 *            wasn't down meanwhile; A doesn't paint while B is down; and a
 *            paint made by A in the 150 ms before B came down is undone.
 *  SLIDESHOW Each picture 3 s, the next sliding in from the right a column
 *            a frame. engine::keepAwake is set while it runs: the board
 *            never sleeps in it. Any press ends it, back to the gallery on
 *            the picture showing, and that press does nothing there.
 *
 * Buttons that must be lifted before they count again (the A that opened
 * the editor, the press that ended the slideshow) are kept in P.ign, not by
 * input::flush(): a flush mutes the button for the engine's exit gesture
 * too, and B + A must work at any moment.
 *
 * Levels: the gallery shows the picture as drawn (no current cap: a busy
 * BR_MAX picture draws more, up to about 34 mA); the number BR_HIGH; the empty
 * mark BR_LOW; the Down bar BR_HIGH.
 *
 * Sound: soft and short. A tick when painting, a blip on a brush change,
 * a chime on done, a sweep on empty, a low buzz for nothing to show.
 * Nothing while the cursor moves, nothing during the slideshow.
 *
 * No score. RAM: the Pool (the picture, the slide, the undo ring); the last
 * slot used is the one plain static, kept across the other cards like
 * MUSIC's mode.
 */
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "picture.h"
#include "save.h"
#include "sound.h"

namespace draw {

#define N_SLOTS ITEM_PICTURES
#define NUM_FRAMES 30       // the slot's number: 0.6 s
#define EMPTY_MS 2000       // Down held this long empties the slot
#define DONE_MS 800         // B held this long: done
#define BLINK_HALF 6        // frames per phase of the cursor's blink (~4 Hz)
#define SOLID_FRAMES 20     // the brush shown solid after a change: 0.4 s
#define UNDO_FRAMES 8       // a paint this young (160 ms) is undone when B comes down over A
#define UNDO_N 16
#define SHOW_FRAMES 150     // a picture of the slideshow: 3 s
#define BRUSHES 5

enum Mode : uint8_t { M_GALLERY, M_EDIT, M_SHOW };

/* ---- sound ---- */
const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(60), GAP(8), NT(C7, 1), NT(E7, 1), NT(G7, 1), NT(E7, 1), NT(A7, 2), NT(G7, 1), NT(C8, 3), TUNE_END};

static const Sfx FX_DONE[] PROGMEM = {{2200, 2200, 45, SFX_TONE}, {0, 0, 10, 0}, {2900, 2900, 45, SFX_TONE},
                                      {0, 0, 10, 0},              {3500, 3500, 90, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_EMPTY[] PROGMEM = {{3400, 700, 220, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_BUZZ[] PROGMEM = {{800, 400, 150, SFX_NOISE}, {0, 0, 0, 0}};

/* ---- the state ----
   The last slot used stays a plain static, outside the game pool: it is
   kept across the other cards (and through sleep), which the pool isn't. */
static uint8_t lastSlot;

struct Undo {
  uint16_t f;       // the frame it was painted in
  uint8_t idx;      // the pixel (y * 12 + x), 255 = unused
  uint8_t prev;     // its level before
};

struct Pool {
  uint8_t mode, slot;
  uint8_t pic[PICTURE_BYTES];  // the gallery's picture; in the editor the one being edited
  bool has;                    // the slot is not empty (gallery)
  uint8_t num;                 // frames of the slot number still to show
  uint8_t ign;                 // buttons that must be lifted before they count
  bool bStart, bTouched;       // B is down and began here / A was down meanwhile (not a tap)
  uint8_t cx, cy, brush, solid, blink;
  bool clearing;               // this A stroke clears the brush's light
  uint16_t frameNo;
  Undo undo[UNDO_N];
  uint8_t nxt[PICTURE_BYTES];  // the slideshow: the picture sliding in
  uint8_t shSlot, nxtSlot, shAge, shCol, have;  // the slot showing, the next one, frames, slide column (0 = still), slots in use
};
GAME_POOL(Pool);

/* ---- icons ---- */

const uint16_t ICON[12] PROGMEM = {
  0x000, 0x600, 0xF00, 0x780, 0x3C0, 0x1E0,
  0x0F0, 0x078, 0x03C, 0x01C, 0x002, 0x000
};

/* ---- the buttons, as this frame saw them ---- */

struct In {
  uint8_t pr, rel, rep;  // pressed, released, repeated this frame (ignored buttons left out)
  uint8_t h;             // held, ignored ones left out
  uint8_t phys;          // down, ignored ones included: for the exit gesture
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
  in.h = (uint8_t)(in.phys & ~ign);
  P.ign &= in.phys;  // lifted: counts again
  return in;
}

/* ---- the slots ---- */

static void loadSlot(uint8_t slot, uint8_t* pic, bool* has) {
  uint8_t n = engine::loadItem(ITEM_PICTURE(slot), pic, PICTURE_BYTES);
  if (n != PICTURE_BYTES) picture::clear(pic);
  *has = n == PICTURE_BYTES && !picture::blank(pic);
  if (!*has) picture::clear(pic);
}

/* The gallery on this slot; the buttons down now must be lifted first. */
static void enterGallery(uint8_t slot, bool showNum) {
  P.mode = M_GALLERY;
  P.slot = lastSlot = slot;
  loadSlot(slot, P.pic, &P.has);
  P.num = showNum ? NUM_FRAMES : 0;
  P.ign = (uint8_t)(P.ign | input::buttons());
  P.bStart = P.bTouched = false;
}

/* Store the picture being edited; all off empties the slot. */
static void savePicture() {
  if (picture::blank(P.pic)) engine::storeItem(ITEM_PICTURE(P.slot), nullptr, 0);
  else engine::storeItem(ITEM_PICTURE(P.slot), P.pic, PICTURE_BYTES);
}

/* The card's way out (engine::onLeave): only saves, never changes the mode. */
static void leave() {
  if (P.mode == M_EDIT) savePicture();
}

void reset() {
  memset(&P, 0, sizeof(P));
  engine::onLeave = leave;
  if (lastSlot >= N_SLOTS) lastSlot = 0;
  enterGallery(lastSlot, true);
}

/* ---- the gallery ---- */

static void drawEmpty() {
  for (int8_t i = 0; i < MATRIX_W; i += 2) {  // a dotted frame
    gfx::px(i, 0, BR_LOW);
    gfx::px(i, 11, BR_LOW);
    gfx::px(0, i, BR_LOW);
    gfx::px(11, i, BR_LOW);
  }
  gfx::px(5, 4, BR_LOW);  // and a small +
  gfx::px(5, 5, BR_LOW);
  gfx::px(5, 6, BR_LOW);
  gfx::px(4, 5, BR_LOW);
  gfx::px(6, 5, BR_LOW);
}

static void startEdit() {
  P.mode = M_EDIT;
  P.cx = P.cy = 5;
  P.brush = 0;
  P.clearing = false;
  P.solid = 0;
  P.blink = 0;
  P.frameNo = 0;
  for (uint8_t i = 0; i < UNDO_N; i++) P.undo[i].idx = 255;
  P.ign = (uint8_t)(P.ign | input::buttons());  // the A that chose this must be lifted first
  P.bStart = P.bTouched = false;
}

static void startShow() {
  uint8_t have = 0, junk[PICTURE_BYTES];
  for (uint8_t s = 0; s < N_SLOTS; s++) {
    bool h;
    loadSlot(s, junk, &h);
    if (h) have |= (uint8_t)(1 << s);
  }
  if (!have) {
    sound::sfx(FX_BUZZ);
    return;
  }
  P.have = have;
  uint8_t s = P.slot;
  while (!(have & (1 << s))) s = (uint8_t)((s + 1) % N_SLOTS);
  P.mode = M_SHOW;
  P.shSlot = s;
  bool h;
  loadSlot(s, P.pic, &h);
  P.shAge = P.shCol = 0;
  engine::keepAwake = true;
  gfx::clear();
  picture::draw(P.pic);
}

static void gallery() {
  In in = readIn();
  /* B: a tap starts the slideshow, unless A was down meanwhile. */
  if (in.pr & BTN_B) {
    P.bStart = true;
    P.bTouched = false;
  }
  if (P.bStart && ((in.phys | in.pr) & BTN_A)) P.bTouched = true;
  if (!(in.phys & BTN_B) && !(in.rel & BTN_B)) P.bStart = false;

  if ((in.pr & BTN_A) && !P.bStart && !(in.phys & BTN_B)) {  // B + A is the exit: A beside a B does nothing
    startEdit();
    return;
  }
  if (in.rel & BTN_B) {
    bool tap = P.bStart && !P.bTouched;
    P.bStart = false;
    if (tap) {
      startShow();
      if (P.mode == M_SHOW) return;
    }
  }

  int8_t d = (in.rep & BTN_RIGHT) ? 1 : (in.rep & BTN_LEFT) ? -1 : 0;
  if (d) {
    enterGallery((uint8_t)((P.slot + N_SLOTS + d) % N_SLOTS), true);
    P.ign = (uint8_t)(P.ign | (in.phys & BTN_DOWN));  // a Down held meanwhile starts over, after a lift
    sound::cue(sound::CUE_CLICK);
    in.h &= (uint8_t)~BTN_DOWN;
  }

  uint16_t downMs = 0;
  if (P.has && (in.h & BTN_DOWN)) {
    downMs = input::heldMs(BTN_DOWN);
    if (downMs >= EMPTY_MS) {
      engine::storeItem(ITEM_PICTURE(P.slot), nullptr, 0);
      sound::sfx(FX_EMPTY);
      P.has = false;
      picture::clear(P.pic);
      P.ign = (uint8_t)(P.ign | BTN_DOWN);
      downMs = 0;
    }
  }

  gfx::clear();
  if (P.num) {
    P.num--;
    gfx::number(6, 3, (uint16_t)(P.slot + 1), BR_HIGH);
  } else if (P.has) {
    picture::draw(P.pic);
  } else {
    drawEmpty();
  }
  if (downMs * MATRIX_W / EMPTY_MS) gfx::hline(0, (int8_t)(downMs * MATRIX_W / EMPTY_MS - 1), 11, BR_HIGH);
}

/* ---- the editor ---- */

static uint8_t brushLevel(uint8_t i) {  // in code: a table this small would sit in RAM
  switch (i) {
    case 0: return BR_MAX;
    case 1: return BR_HIGH;
    case 2: return BR_MID;
    case 3: return BR_LOW;
    default: return BR_OFF;
  }
}

/* The light a level looks like, 0 (off) to 4 (BR_MAX): levels 1 to 3 are
   BR_LOW's, BRIGHT is HIGH's (board.h, GAMES.md). */
static uint8_t lightOf(uint8_t l) { return l == 0 ? 0 : l <= BR_LOW ? 1 : l == BR_MID ? 2 : l < BR_MAX ? 3 : 4; }

/* The brush at the cursor, or BR_OFF in a stroke that clears (P.clearing:
   it began on a pixel of the brush's light), which touches that light only. */
static void paint() {
  uint8_t v = brushLevel(P.brush), now = picture::get(P.pic, P.cx, P.cy);
  if (P.clearing) {
    if (lightOf(now) != lightOf(v)) return;
    v = BR_OFF;
  }
  if (now == v) return;
  /* a free slot, or the oldest (8 frames of paints fit: at most 2 a frame) */
  uint8_t best = 0;
  uint16_t bestAge = 0;
  for (uint8_t i = 0; i < UNDO_N; i++) {
    if (P.undo[i].idx == 255) {
      best = i;
      bestAge = 0xFFFF;
      break;
    }
    uint16_t age = (uint16_t)(P.frameNo - P.undo[i].f);
    if (age >= bestAge) {
      bestAge = age;
      best = i;
    }
  }
  Undo& w = P.undo[best];
  w.f = P.frameNo;
  w.idx = (uint8_t)(P.cy * MATRIX_W + P.cx);
  w.prev = picture::get(P.pic, P.cx, P.cy);
  picture::set(P.pic, P.cx, P.cy, v);
  sound::tone(3600, 6);
}

/* B came down over A: what A painted in the last UNDO_FRAMES goes back,
   newest first. */
static void undoRecent() {
  for (;;) {
    int8_t k = -1;
    uint16_t newest = 0xFFFF;
    for (uint8_t i = 0; i < UNDO_N; i++) {
      if (P.undo[i].idx == 255) continue;
      uint16_t age = (uint16_t)(P.frameNo - P.undo[i].f);
      if (age > UNDO_FRAMES) continue;
      if (age < newest) {
        newest = age;
        k = (int8_t)i;
      }
    }
    if (k < 0) return;
    Undo& u = P.undo[k];
    picture::set(P.pic, (uint8_t)(u.idx % MATRIX_W), (uint8_t)(u.idx / MATRIX_W), u.prev);
    u.idx = 255;
  }
}

static void nextBrush() {
  P.brush = (uint8_t)((P.brush + 1) % BRUSHES);
  P.solid = brushLevel(P.brush) ? SOLID_FRAMES : 0;
  P.blink = 0;
  sound::tone((uint16_t)(1800 + 300 * P.brush), 25);
}

static void edit() {
  In in = readIn();
  P.frameNo++;
  for (uint8_t i = 0; i < UNDO_N; i++) {  // forget what is too old to undo
    if (P.undo[i].idx != 255 && (uint16_t)(P.frameNo - P.undo[i].f) > UNDO_FRAMES) P.undo[i].idx = 255;
  }
  bool bDown = in.phys & BTN_B;

  if (in.pr & BTN_B) {
    P.bStart = true;
    P.bTouched = false;
    if (in.phys & BTN_A) undoRecent();  // A first, then B: the exit gesture, A's paint was not meant
  }
  if (P.bStart && ((in.phys | in.pr) & BTN_A)) P.bTouched = true;

  if (P.bStart && !P.bTouched && (in.h & BTN_B) && input::heldMs(BTN_B) >= DONE_MS) {  // done
    savePicture();
    sound::sfx(FX_DONE);
    enterGallery(P.slot, false);
    gfx::clear();
    if (P.has) picture::draw(P.pic);
    else drawEmpty();
    return;
  }
  if (in.rel & BTN_B) {
    if (P.bStart && !P.bTouched) nextBrush();
    P.bStart = false;
  }
  if (!bDown && !(in.rel & BTN_B)) P.bStart = false;

  bool paints = !P.bStart && !bDown;  // B is a modifier while down: A paints nothing then
  if (paints && (in.pr & BTN_A)) {
    uint8_t br = brushLevel(P.brush);
    P.clearing = br && lightOf(picture::get(P.pic, P.cx, P.cy)) == lightOf(br);
    paint();
  }

  int8_t dx = (int8_t)(((in.rep & BTN_RIGHT) ? 1 : 0) - ((in.rep & BTN_LEFT) ? 1 : 0));
  int8_t dy = (int8_t)(((in.rep & BTN_DOWN) ? 1 : 0) - ((in.rep & BTN_UP) ? 1 : 0));
  int8_t nx = (int8_t)(P.cx + dx), ny = (int8_t)(P.cy + dy);
  if (nx < 0) nx = 0;
  if (nx >= MATRIX_W) nx = MATRIX_W - 1;
  if (ny < 0) ny = 0;
  if (ny >= MATRIX_H) ny = MATRIX_H - 1;
  if (nx != P.cx || ny != P.cy) {
    P.cx = (uint8_t)nx;
    P.cy = (uint8_t)ny;
    P.blink = BLINK_HALF;  // show the brush at once
    if (paints && (in.h & BTN_A)) paint();
  }

  gfx::clear();
  picture::draw(P.pic);
  uint8_t under = picture::get(P.pic, P.cx, P.cy), br = brushLevel(P.brush), v;
  if (P.solid) {
    P.solid--;
    v = br;
  } else {
    bool first = P.blink < BLINK_HALF;
    P.blink = (uint8_t)((P.blink + 1) % (2 * BLINK_HALF));
    uint8_t other = br;
    if (lightOf(under) == lightOf(br)) other = lightOf(under) >= 3 ? BR_LOW : BR_HIGH;
    v = first ? under : other;
  }
  gfx::px((int8_t)P.cx, (int8_t)P.cy, v);
}

/* ---- the slideshow ---- */

static void show() {
  In in = readIn();
  if (in.pr) {  // any press ends it, and does nothing more
    engine::keepAwake = false;
    enterGallery(P.shSlot, false);
    return;
  }
  P.shAge++;
  bool more = (P.have & (P.have - 1)) != 0;  // two or more pictures
  if (!P.shCol) {
    if (more && P.shAge >= SHOW_FRAMES) {
      uint8_t s = P.shSlot;
      do s = (uint8_t)((s + 1) % N_SLOTS);
      while (!(P.have & (1 << s)));
      P.nxtSlot = s;
      bool h;
      loadSlot(s, P.nxt, &h);
      P.shCol = 1;
    }
  } else if (++P.shCol > MATRIX_W) {  // arrived
    memcpy(P.pic, P.nxt, PICTURE_BYTES);
    P.shSlot = P.nxtSlot;
    P.shCol = 0;
    P.shAge = 0;
  }
  gfx::clear();
  if (P.shCol) {
    picture::draw(P.pic, (int8_t)(-P.shCol));
    picture::draw(P.nxt, (int8_t)(MATRIX_W - P.shCol));
  } else {
    picture::draw(P.pic);
  }
}

uint8_t frame() {
  switch (P.mode) {
    case M_GALLERY: gallery(); break;
    case M_EDIT: edit(); break;
    default: show(); break;
  }
  return GAME_ON;
}

/* For the tests. */
uint8_t testMode() { return P.mode; }
uint8_t testSlot() { return P.slot; }
uint8_t testCx() { return P.cx; }
uint8_t testCy() { return P.cy; }
uint8_t testBrush() { return P.brush; }
uint8_t testNum() { return P.num; }
uint8_t testShowSlot() { return P.shSlot; }
uint8_t testShowCol() { return P.shCol; }
const uint8_t* testPic() { return P.pic; }
void testClear() { lastSlot = 0; }  // a card as it is when the cell goes in
void testSetLastSlot(uint8_t s) { lastSlot = s; }

}  // namespace draw

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "DRAW";
static const char LABEL[] PROGMEM = "SCORE ";

extern const GameDef GAME_DRAW = {draw::reset, draw::frame, NAME, LABEL, draw::ICON,
                                  draw::TUNE_INTRO, NULL, NULL, GF_SCORELESS | GF_PATIENT | GF_TOOL, 0};
