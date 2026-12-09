/*
 * test_game_draw.cpp — DRAW and the picture format (src/picture.*): the
 * packing, the gallery, the editor (cursor, paint, drag, brushes, the
 * blinking cursor, done, the exit gesture that must not touch the picture),
 * emptying a slot, and the slideshow. Driven through the real input code;
 * the exit and the sleep through the engine's own round.
 */
#include <vector>

#include "picture.h"
#include "tests.h"

namespace draw {
uint8_t testMode();  // 0 gallery, 1 editor, 2 slideshow
uint8_t testSlot();
uint8_t testCx();
uint8_t testCy();
uint8_t testBrush();
uint8_t testNum();
uint8_t testShowSlot();
uint8_t testShowCol();
const uint8_t* testPic();
void testClear();
void testSetLastSlot(uint8_t s);
}  // namespace draw

enum { D_GALLERY, D_EDIT, D_SHOW };

static const GameDef& dg() { return gameNamed("DRAW"); }

/* start() without its boot(): the slots the test stored stay. */
static uint8_t thumbNow(uint32_t) { return thumb; }
static void startKeep() {
  thumb = 0;
  host::buttonScript = thumbNow;
  engine::score = 0;
  randomSeed(1);
  input::flush();
  gfx::clear();
  engine::onLeave = nullptr;
  engine::keepAwake = false;
  engine::claimPool(dg());
  dg().reset();
}

static void hold(uint8_t mask, uint32_t ms) {
  thumb = mask;
  run(dg(), ms);
  thumb = 0;
}

static void pressBtn(uint8_t b, uint32_t holdMs = 60, uint32_t afterMs = 40) { tap(dg(), b, holdMs, afterMs); }

/* A picture's bytes from a list of (x, y, level). */
struct Px {
  int x, y, v;
};
static void makePic(uint8_t* pic, std::initializer_list<Px> l) {
  memset(pic, 0, PICTURE_BYTES);
  for (const Px& p : l) {
    int i = p.y * 12 + p.x;
    if (i & 1) pic[i >> 1] = (uint8_t)((pic[i >> 1] & 0x0F) | (p.v << 4));
    else pic[i >> 1] = (uint8_t)((pic[i >> 1] & 0xF0) | p.v);
  }
}

static void putPic(int slot, std::initializer_list<Px> l) {
  uint8_t pic[PICTURE_BYTES];
  makePic(pic, l);
  save::storeItem(ITEM_PICTURE(slot), pic, PICTURE_BYTES);
}

static bool slotIs(int slot, const uint8_t* want) {
  uint8_t b[ITEM_MAX];
  return save::loadItem(ITEM_PICTURE(slot), b, sizeof(b)) == PICTURE_BYTES && memcmp(b, want, PICTURE_BYTES) == 0;
}
static bool slotEmpty(int slot) {
  uint8_t b[ITEM_MAX];
  return save::loadItem(ITEM_PICTURE(slot), b, sizeof(b)) == 0;
}

/* Boot, store the pictures given by the test, open the card. */
static void dOpen(uint32_t seed = 1) {
  draw::testClear();
  engine::keepAwake = false;
  start(dg(), seed);
  run(dg(), 3 * FRAME_MS);
}

static void dEdit() {
  pressBtn(BTN_A);
  CHECK(draw::testMode() == D_EDIT, "A opens the editor");
}

static int lit(uint8_t minV = 1, uint8_t maxV = BR_MAX) {
  int n = 0;
  for (int i = 0; i < 144; i++) n += display::fb[i] >= minV && display::fb[i] <= maxV;
  return n;
}
static int maxLevel() {
  int m = 0;
  for (int i = 0; i < 144; i++) m = display::fb[i] > m ? display::fb[i] : m;
  return m;
}
static uint8_t lightOf(uint8_t l) { return l == 0 ? 0 : l <= BR_LOW ? 1 : l == BR_MID ? 2 : l < BR_MAX ? 3 : 4; }

/* ---------------------------------------------------------------- *
 *  The picture format                                               *
 * ---------------------------------------------------------------- */

KC_TEST(draw_picture_pack_and_unpack) {
  uint8_t p[PICTURE_BYTES];
  picture::clear(p);
  CHECK(picture::blank(p), "a cleared picture is blank");
  picture::set(p, 0, 0, 5);
  picture::set(p, 1, 0, 3);
  CHECK(p[0] == 0x35, "pixel 0 in the low nibble, pixel 1 in the high (%02x)", p[0]);
  picture::set(p, 11, 11, 7);
  CHECK(p[71] == 0x70, "the last pixel in the high nibble of the last byte (%02x)", p[71]);
  picture::set(p, 0, 1, 2);  // index 12: byte 6 low
  CHECK(p[6] == 0x02, "row by row: (0,1) is index 12 (%02x)", p[6]);
  CHECK(!picture::blank(p), "lit pixels: not blank");

  /* every pixel round-trips, and neighbours are left alone */
  for (int round = 0; round < 8; round++) {
    uint8_t q[PICTURE_BYTES];
    picture::clear(q);
    for (int y = 0; y < 12; y++) {
      for (int x = 0; x < 12; x++) picture::set(q, (uint8_t)x, (uint8_t)y, (uint8_t)((x + 2 * y + round) & 7));
    }
    bool ok = true;
    for (int y = 0; y < 12; y++) {
      for (int x = 0; x < 12; x++) ok = ok && picture::get(q, (uint8_t)x, (uint8_t)y) == ((x + 2 * y + round) & 7);
    }
    CHECK(ok, "round trip %d", round);
  }
  CHECK(picture::get(p, 12, 0) == 0 && picture::get(p, 0, 12) == 0, "outside reads 0");
  picture::set(p, 12, 3, 7);
  CHECK(p[0] == 0x35, "outside writes nothing");

  /* 8..15 reads as BR_MAX; a lit nibble is not blank */
  uint8_t r[PICTURE_BYTES] = {};
  for (int v = 8; v < 16; v++) {
    r[0] = (uint8_t)v;
    CHECK(picture::get(r, 0, 0) == BR_MAX, "nibble %d reads BR_MAX", v);
    CHECK(picture::get(r, 1, 0) == 0, "the other nibble is 0");
    CHECK(!picture::blank(r), "nibble %d is lit", v);
  }
  r[0] = 0;
  r[1] = 0xB0;  // index 3 (x 3, y 0): high nibble of byte 1
  CHECK(picture::get(r, 3, 0) == BR_MAX, "a high nibble of 11 reads BR_MAX");

  /* draw: whole, shifted, clipped */
  uint8_t d[PICTURE_BYTES];
  makePic(d, {{0, 0, 7}, {5, 6, 3}, {11, 11, 5}});
  gfx::fillAll(1);
  picture::draw(d);
  CHECK(gfx::get(0, 0) == 7 && gfx::get(5, 6) == 3 && gfx::get(11, 11) == 5, "draw puts the pixels");
  CHECK(gfx::get(1, 1) == 0, "...and writes the dark ones too");
  gfx::clear();
  picture::draw(d, 3);
  CHECK(gfx::get(3, 0) == 7 && gfx::get(8, 6) == 3 && lit() == 2, "shifted right 3: the right edge is clipped (%d lit)", lit());
  gfx::clear();
  picture::draw(d, -5);
  CHECK(gfx::get(0, 6) == 3 && gfx::get(6, 11) == 5 && lit() == 2, "shifted left 5");
  gfx::fillAll(2);
  picture::draw(d, 12);
  picture::draw(d, -12);
  CHECK(lit(2, 2) == 144, "all the way off: nothing written");
}

/* ---------------------------------------------------------------- *
 *  The card and the gallery                                         *
 * ---------------------------------------------------------------- */

KC_TEST(draw_registry_and_card) {
  const GameDef& g = dg();
  CHECK(strcmp(g.name, "DRAW") == 0, "its name");
  CHECK((g.flags & GF_SCORELESS) && (g.flags & GF_PATIENT) && !(g.flags & GF_TWO), "scoreless and patient");
  CHECK(g.twoId == 0 && g.intro != NULL, "an intro jingle");
  CHECK(gameIndex("DRAW") == gameIndex("MUSIC") + 1, "DRAW follows MUSIC");
  CHECK(gameIndex("BADGE") == gameIndex("DRAW") + 1, "BADGE follows DRAW");
  int n = 0;
  for (int y = 0; y < 12; y++) n += __builtin_popcount(g.icon[y]);
  CHECK(n > 10 && g.icon[11] == 0, "an icon (%d pixels), row 11 empty", n);
}

KC_TEST(draw_gallery_opens_on_slot_one_with_its_number) {
  dOpen();
  CHECK(draw::testMode() == D_GALLERY && draw::testSlot() == 0, "opens on slot 1");
  /* the number: BR_HIGH digits only */
  CHECK(lit(BR_HIGH, BR_HIGH) > 3 && lit(BR_HIGH, BR_HIGH) == lit(), "the number 1 at BR_HIGH only (%d of %d)", lit(BR_HIGH, BR_HIGH), lit());
  Box b = box(BR_HIGH, BR_HIGH);
  CHECK(b.w() == 3 && b.h() == 5 && b.x0 >= 4 && b.x1 <= 7, "a 3x5 digit near the middle (%d x %d at %d)", b.w(), b.h(), b.x0);
  run(dg(), 700);
  /* empty: the placeholder, BR_LOW or below */
  CHECK(lit() > 8 && maxLevel() <= BR_LOW, "an empty slot: a placeholder at BR_LOW or below (%d lit, max %d)", lit(), maxLevel());
  CHECK(lit() < 40, "...a frame and a cross, not a drawing (%d lit)", lit());
}

KC_TEST(draw_gallery_shows_the_picture_as_drawn) {
  boot();
  putPic(0, {{2, 3, 7}, {3, 3, 5}, {4, 3, 4}, {5, 3, 3}, {6, 3, 2}, {7, 3, 1}, {11, 11, 6}});
  draw::testClear();
  startKeep();
  run(dg(), 700);
  CHECK(gfx::get(2, 3) == 7 && gfx::get(3, 3) == 5 && gfx::get(4, 3) == 4 && gfx::get(5, 3) == 3 && gfx::get(6, 3) == 2 &&
            gfx::get(7, 3) == 1 && gfx::get(11, 11) == 6 && lit() == 7,
        "every level as stored, nothing else (%d lit)", lit());
}

KC_TEST(draw_gallery_wraps_and_shows_the_number_on_a_change) {
  boot();
  putPic(0, {{1, 1, 4}});
  putPic(7, {{10, 10, 4}});
  draw::testClear();
  startKeep();
  run(dg(), 700);
  CHECK(draw::testSlot() == 0 && gfx::get(1, 1) == BR_MID, "slot 1's picture");
  pressBtn(BTN_LEFT);
  CHECK(draw::testSlot() == 7, "Left from 1 wraps to 8");
  CHECK(draw::testNum() > 0 && lit(BR_HIGH, BR_HIGH) > 8, "its number 8 shows at once (%d)", lit(BR_HIGH, BR_HIGH));
  CHECK(gfx::get(10, 10) == 0, "...instead of the picture");
  run(dg(), 600);
  CHECK(gfx::get(10, 10) == BR_MID && lit(BR_HIGH) == 0, "then the picture");
  pressBtn(BTN_RIGHT);
  CHECK(draw::testSlot() == 0, "Right from 8 wraps to 1");
  for (int i = 0; i < 8; i++) pressBtn(BTN_RIGHT);
  CHECK(draw::testSlot() == 0, "eight Rights round again");
  for (int i = 0; i < 3; i++) pressBtn(BTN_RIGHT);
  CHECK(draw::testSlot() == 3, "three more: slot 4");
  run(dg(), 700);
  CHECK(lit() > 8 && maxLevel() <= BR_LOW, "an empty one shows the placeholder");
  /* the number is the slot's, 1..8, for every slot */
  for (int s = 0; s < 8; s++) {
    draw::testSetLastSlot((uint8_t)s);
    startKeep();
    run(dg(), FRAME_MS);
    int n1 = lit(BR_HIGH, BR_HIGH);
    CHECK(n1 >= 4 && n1 <= 14, "slot %d: a digit (%d pixels)", s + 1, n1);
  }
}

KC_TEST(draw_gallery_remembers_the_last_slot) {
  dOpen();
  for (int i = 0; i < 4; i++) pressBtn(BTN_RIGHT);
  CHECK(draw::testSlot() == 4, "slot 5");
  /* the card is started again with no other card between: the same slot */
  engine::onLeave = nullptr;
  engine::claimPool(dg());
  dg().reset();
  CHECK(draw::testSlot() == 4, "the card opens on the last slot used");
  /* and after another card has been played (the pool zeroed) */
  engine::dropPool();
  memset(engine::pool, 0xA5, POOL_BYTES);
  engine::claimPool(dg());
  dg().reset();
  CHECK(draw::testSlot() == 4, "even after the pool was taken by another card");
}

KC_TEST(draw_gallery_a_with_b_does_nothing) {
  /* B + A is the exit gesture: neither order may edit or start a slideshow */
  boot();
  putPic(0, {{3, 3, 7}});
  draw::testClear();
  startKeep();
  run(dg(), 700);
  thumb = BTN_B;
  run(dg(), 100);
  thumb = BTN_B | BTN_A;
  run(dg(), 150);
  thumb = 0;
  run(dg(), 100);
  CHECK(draw::testMode() == D_GALLERY, "B then A: still the gallery (mode %d)", draw::testMode());
  thumb = BTN_A;
  run(dg(), 100);
  CHECK(draw::testMode() == D_EDIT, "(A alone edits)");
  /* A first, then B, in the editor: no brush change, no slideshow */
  thumb = 0;
  run(dg(), 100);
  dOpen();
  thumb = BTN_A;
  run(dg(), 100);  // opens the editor
  thumb = BTN_A | BTN_B;
  run(dg(), 100);
  thumb = 0;
  run(dg(), 100);
  CHECK(draw::testBrush() == 0, "A then B: the brush didn't change");
}

KC_TEST(draw_gallery_empty_a_slot_holding_down) {
  boot();
  putPic(0, {{3, 3, 7}, {4, 4, 3}});
  putPic(1, {{6, 6, 5}});
  draw::testClear();
  startKeep();
  sound::setVolume(VOL_HIGH);
  run(dg(), 700);
  uint8_t before[PICTURE_BYTES];
  makePic(before, {{3, 3, 7}, {4, 4, 3}});
  /* let go early: nothing */
  hold(BTN_DOWN, 1500);
  CHECK(slotIs(0, before), "Down for 1.5 s: still there");
  run(dg(), 200);
  CHECK(gfx::get(3, 3) == 7, "...and still showing");
  /* the bar along row 11 while it is held */
  thumb = BTN_DOWN;
  run(dg(), 1000);
  int bar = 0;
  for (int x = 0; x < 12; x++) bar += gfx::get((int8_t)x, 11) == BR_HIGH;
  CHECK(bar >= 5 && bar <= 7, "half way: about half the bar on row 11 (%d)", bar);
  int off = 0;
  for (int x = 0; x < 12; x++) off += gfx::get((int8_t)x, 11) == 0;
  CHECK(gfx::get(11, 11) == 0, "...the right end still dark (%d dark)", off);
  run(dg(), 1100);
  thumb = 0;
  CHECK(slotEmpty(0), "Down for 2 s: the slot is emptied");
  CHECK(!slotEmpty(1), "the next slot is untouched");
  CHECK(lit() > 8 && maxLevel() <= BR_LOW, "it shows the placeholder");
  CHECK(sound::busy(), "a sweep sounds");
  /* held on: no second emptying (the neighbour is not touched) and a lift is needed */
  run(dg(), 100);
  /* an empty slot: Down does nothing */
  uint32_t w = host::flashWrites;
  hold(BTN_DOWN, 2500);
  CHECK(host::flashWrites == w, "Down on an empty slot writes nothing");
  CHECK(lit(BR_HIGH) == 0, "...and shows no bar");
  /* Down held while changing slot starts over there */
  pressBtn(BTN_RIGHT);
  run(dg(), 700);
  thumb = BTN_DOWN;
  run(dg(), 1500);
  pressBtn(BTN_LEFT);  // Down still held: now on slot 1, must not carry the 1.5 s
  run(dg(), 1000);
  thumb = 0;
  CHECK(slotEmpty(0), "slot 1 stays empty");
  uint8_t s2[PICTURE_BYTES];
  makePic(s2, {{6, 6, 5}});
  CHECK(slotIs(1, s2), "slot 2 survived: Down held across a slot change doesn't carry over");
}

/* ---------------------------------------------------------------- *
 *  The editor                                                       *
 * ---------------------------------------------------------------- */

KC_TEST(draw_editor_cursor_moves_and_stops_at_the_edges) {
  dOpen();
  dEdit();
  CHECK(draw::testCx() == 5 && draw::testCy() == 5, "the cursor starts in the middle");
  pressBtn(BTN_LEFT);
  CHECK(draw::testCx() == 4, "Left: one pixel");
  pressBtn(BTN_UP);
  CHECK(draw::testCy() == 4, "Up: one pixel");
  pressBtn(BTN_RIGHT);
  pressBtn(BTN_RIGHT);
  CHECK(draw::testCx() == 6, "Right twice");
  pressBtn(BTN_DOWN);
  CHECK(draw::testCy() == 5, "Down");
  for (int i = 0; i < 8; i++) pressBtn(BTN_LEFT);
  CHECK(draw::testCx() == 0, "stops at the left edge (no wrap)");
  for (int i = 0; i < 8; i++) pressBtn(BTN_UP);
  CHECK(draw::testCy() == 0, "stops at the top");
  for (int i = 0; i < 14; i++) pressBtn(BTN_RIGHT);
  CHECK(draw::testCx() == 11, "stops at the right edge");
  for (int i = 0; i < 14; i++) pressBtn(BTN_DOWN);
  CHECK(draw::testCy() == 11, "stops at the bottom");
  /* a hold repeats: 1 at the press, then one at 300 ms and every 120 */
  hold(BTN_LEFT, 1000);
  int x = draw::testCx();
  CHECK(x <= 11 - 5 && x >= 11 - 8, "held Left for 1 s: %d pixels (%d)", 11 - x, x);
  hold(BTN_LEFT, 3000);
  CHECK(draw::testCx() == 0, "held to the edge, and stays");
  hold(BTN_UP | BTN_LEFT, 100);
  CHECK(draw::testCx() == 0 && draw::testCy() < 11, "a diagonal moves both (Left is at the edge)");
}

KC_TEST(draw_editor_paint_and_drag) {
  dOpen();
  dEdit();
  pressBtn(BTN_A);
  CHECK(picture::get(draw::testPic(), 5, 5) == BR_MAX, "A paints the brush (MAX at first) at the cursor");
  pressBtn(BTN_RIGHT);
  CHECK(picture::get(draw::testPic(), 6, 5) == 0, "moving paints nothing");
  /* A held while Right is held: every pixel the cursor passes */
  thumb = BTN_A | BTN_RIGHT;
  run(dg(), 800);
  thumb = 0;
  int cx = draw::testCx();
  CHECK(cx >= 9, "the cursor moved on (%d)", cx);
  bool ok = true;
  for (int x = 6; x <= cx; x++) ok = ok && picture::get(draw::testPic(), (uint8_t)x, 5) == BR_MAX;
  CHECK(ok, "a continuous line of paint 6..%d", cx);
  for (int x = cx + 1; x < 12; x++) ok = ok && picture::get(draw::testPic(), (uint8_t)x, 5) == 0;
  CHECK(ok, "nothing past the cursor");
  CHECK(picture::get(draw::testPic(), 4, 5) == 0, "nothing before");
  /* a held A with the cursor still: one paint (no change after) */
  pressBtn(BTN_LEFT);
  CHECK(picture::get(draw::testPic(), (uint8_t)draw::testCx(), 5) == BR_MAX, "(sanity)");
  /* the screen shows the picture */
  run(dg(), 40);
  CHECK(lit() >= 5, "the picture on the screen");
  /* the LOW brush over a painted pixel replaces it */
  pressBtn(BTN_B);
  pressBtn(BTN_B);
  pressBtn(BTN_B);
  CHECK(draw::testBrush() == 3, "brush LOW after three taps");
  pressBtn(BTN_A);
  CHECK(picture::get(draw::testPic(), (uint8_t)draw::testCx(), 5) == BR_LOW, "painted over");
}

/* A on a pixel of the brush's light clears it; held, that stroke clears the brush's light only. */
KC_TEST(draw_editor_a_on_the_brush_light_clears) {
  dOpen();
  dEdit();
  pressBtn(BTN_A);
  CHECK(picture::get(draw::testPic(), 5, 5) == BR_MAX, "A paints MAX");
  pressBtn(BTN_A);
  CHECK(picture::get(draw::testPic(), 5, 5) == BR_OFF, "A again on it clears it");
  pressBtn(BTN_A);
  CHECK(picture::get(draw::testPic(), 5, 5) == BR_MAX, "...and paints it again");
  /* a row: MAX at 5 and 6, HIGH at 7, MAX at 8; then a MAX stroke from 5 clears 5, 6 and 8, leaves 7 */
  pressBtn(BTN_RIGHT);
  pressBtn(BTN_A);
  pressBtn(BTN_RIGHT);
  pressBtn(BTN_B);  // HIGH
  pressBtn(BTN_A);
  for (int k = 0; k < 4; k++) pressBtn(BTN_B);  // round to MAX
  CHECK(draw::testBrush() == 0, "back to MAX (%d)", draw::testBrush());
  pressBtn(BTN_RIGHT);
  pressBtn(BTN_A);
  CHECK(picture::get(draw::testPic(), 7, 5) == BR_HIGH && picture::get(draw::testPic(), 8, 5) == BR_MAX, "(the row)");
  pressBtn(BTN_LEFT);
  pressBtn(BTN_LEFT);
  pressBtn(BTN_LEFT);
  CHECK(draw::testCx() == 5, "(at 5: %d)", draw::testCx());
  thumb = BTN_A;
  run(dg(), 60);
  thumb = BTN_A | BTN_RIGHT;
  run(dg(), 800);
  thumb = 0;
  run(dg(), 40);
  CHECK(draw::testCx() >= 8, "the stroke reached 8 (%d)", draw::testCx());
  CHECK(picture::get(draw::testPic(), 5, 5) == BR_OFF && picture::get(draw::testPic(), 6, 5) == BR_OFF &&
            picture::get(draw::testPic(), 8, 5) == BR_OFF,
        "a stroke begun on MAX clears MAX on the way");
  CHECK(picture::get(draw::testPic(), 7, 5) == BR_HIGH, "...and leaves the HIGH pixel");
  CHECK(picture::get(draw::testPic(), 9, 5) == BR_OFF, "...and paints nothing on the off ones");
}

KC_TEST(draw_editor_brush_order_and_levels) {
  dOpen();
  dEdit();
  static const uint8_t order[5] = {BR_MAX, BR_HIGH, BR_MID, BR_LOW, BR_OFF};
  /* paint each brush on its own pixel, to the right; OFF over a MAX pixel */
  pressBtn(BTN_LEFT);
  pressBtn(BTN_LEFT);
  pressBtn(BTN_LEFT);
  for (int k = 0; k < 5; k++) {
    CHECK(draw::testBrush() == k, "brush %d is next in the order", k);
    if (k == 4) {
      pressBtn(BTN_LEFT);  // OFF: erase the first pixel
      pressBtn(BTN_LEFT);
    }
    pressBtn(BTN_A);
    int x = draw::testCx();
    CHECK(picture::get(draw::testPic(), (uint8_t)x, 5) == order[k], "brush %d paints level %d (got %d)", k, order[k],
          picture::get(draw::testPic(), (uint8_t)x, 5));
    if (k < 4) pressBtn(BTN_RIGHT);
    pressBtn(BTN_B);
  }
  CHECK(draw::testBrush() == 0, "after OFF the order starts again at MAX");
  pressBtn(BTN_B);
  CHECK(draw::testBrush() == 1, "...HIGH");
  /* never the unnamed levels 1 and 2 (BR_LOW's light) or BRIGHT */
  bool never = true;
  for (int i = 0; i < 18; i++) {
    pressBtn(BTN_B);
    pressBtn(BTN_A);
    for (int x = 0; x < 12; x++) {
      uint8_t v = picture::get(draw::testPic(), (uint8_t)x, 5);
      never = never && v != 1 && v != 2 && v != BR_BRIGHT;
    }
  }
  CHECK(never, "no pixel was ever painted at level 1, 2 or BRIGHT");
}

KC_TEST(draw_editor_cursor_is_always_visible) {
  /* For every level the pixel under the cursor can have and every brush:
     over one blink period the cursor pixel shows at least two different lights. */
  for (int under = 0; under < 8; under++) {
    for (int brush = 0; brush < 5; brush++) {
      boot();
      uint8_t pic[PICTURE_BYTES];
      memset(pic, 0, sizeof(pic));
      for (int i = 0; i < 144; i++) picture::set(pic, (uint8_t)(i % 12), (uint8_t)(i / 12), (uint8_t)under);
      save::storeItem(ITEM_PICTURE(0), pic, PICTURE_BYTES);
      if (under == 0) save::storeItem(ITEM_PICTURE(0), nullptr, 0);
      draw::testClear();
      startKeep();
      run(dg(), 700);
      pressBtn(BTN_A);
      for (int k = 0; k < brush; k++) pressBtn(BTN_B);
      run(dg(), 600);  // the brush's solid moment is over
      bool seen[6] = {};
      int distinct = 0;
      for (int f = 0; f < 26; f++) {
        run(dg(), FRAME_MS);
        uint8_t l = lightOf(gfx::get((int8_t)draw::testCx(), (int8_t)draw::testCy()));
        if (!seen[l]) distinct++;
        seen[l] = true;
      }
      CHECK(distinct >= 2, "pixel level %d, brush %d: the cursor blinks between two lights (%d)", under, brush, distinct);
    }
  }
}

KC_TEST(draw_editor_brush_change_shows_the_brush_solid) {
  dOpen();
  dEdit();
  run(dg(), 400);
  pressBtn(BTN_B);  // HIGH
  CHECK(draw::testBrush() == 1, "HIGH");
  int same = 0;
  for (int f = 0; f < 15; f++) {
    run(dg(), FRAME_MS);
    same += gfx::get(5, 5) == BR_HIGH;
  }
  CHECK(same >= 14, "the brush is solid at the cursor right after a change (%d of 15)", same);
  /* afterwards it blinks */
  run(dg(), 300);
  bool seenOff = false;
  for (int f = 0; f < 26; f++) {
    run(dg(), FRAME_MS);
    seenOff = seenOff || gfx::get(5, 5) != BR_HIGH;
  }
  CHECK(seenOff, "...then it blinks");
}

KC_TEST(draw_editor_done_stores_exactly_the_picture) {
  dOpen();
  sound::setVolume(VOL_HIGH);
  dEdit();
  /* four pixels: (5,5) MAX, (6,5) MID, (5,6) LOW, and (0,0) LOW */
  pressBtn(BTN_A);
  pressBtn(BTN_B);
  pressBtn(BTN_B);  // MID
  pressBtn(BTN_RIGHT);
  pressBtn(BTN_A);
  pressBtn(BTN_B);  // LOW
  pressBtn(BTN_LEFT);
  pressBtn(BTN_DOWN);
  pressBtn(BTN_A);
  pressBtn(BTN_B);  // OFF
  pressBtn(BTN_B);  // MAX
  pressBtn(BTN_B);  // HIGH
  pressBtn(BTN_B);  // MID
  pressBtn(BTN_B);  // LOW
  for (int i = 0; i < 6; i++) pressBtn(BTN_UP);
  for (int i = 0; i < 6; i++) pressBtn(BTN_LEFT);
  pressBtn(BTN_A);
  CHECK(slotEmpty(0), "nothing stored before done");
  uint8_t want[PICTURE_BYTES];
  makePic(want, {{5, 5, 7}, {6, 5, 4}, {5, 6, 3}, {0, 0, 3}});
  CHECK(memcmp(draw::testPic(), want, PICTURE_BYTES) == 0, "the working picture is what was drawn");
  /* a tap of B alone is a brush change, not a done */
  pressBtn(BTN_B, 500, 100);
  CHECK(draw::testMode() == D_EDIT && slotEmpty(0), "B held 0.5 s: not yet");
  thumb = BTN_B;
  run(dg(), 900);
  thumb = 0;
  CHECK(draw::testMode() == D_GALLERY, "B held 0.8 s: back to the gallery");
  CHECK(draw::testSlot() == 0, "...on this slot");
  CHECK(slotIs(0, want), "exactly the 72 bytes are stored");
  CHECK(sound::busy(), "a chime");
  run(dg(), 100);
  CHECK(gfx::get(5, 5) == 7 && gfx::get(6, 5) == 4 && gfx::get(5, 6) == 3 && gfx::get(0, 0) == 3 && lit() == 4, "the gallery shows it");
  CHECK(draw::testMode() == D_GALLERY, "and stays there: the B still held was not an action");
  /* edit again, change nothing, done: the same bytes are not rewritten */
  uint32_t w = host::flashWrites;
  dEdit();
  hold(BTN_B, 1000);
  CHECK(draw::testMode() == D_GALLERY && host::flashWrites == w, "an unchanged picture isn't written again");
}

KC_TEST(draw_editor_all_off_empties_the_slot) {
  boot();
  putPic(2, {{4, 4, 7}});
  draw::testClear();
  startKeep();
  draw::testSetLastSlot(2);
  startKeep();
  run(dg(), 700);
  CHECK(draw::testSlot() == 2, "on slot 3");
  dEdit();
  pressBtn(BTN_LEFT);
  pressBtn(BTN_LEFT);  // cursor (3,5): move to the lit pixel (4,4)
  pressBtn(BTN_RIGHT);
  pressBtn(BTN_UP);
  CHECK(draw::testCx() == 4 && draw::testCy() == 4, "on the lit pixel");
  for (int i = 0; i < 4; i++) pressBtn(BTN_B);  // OFF
  CHECK(draw::testBrush() == 4, "the eraser");
  pressBtn(BTN_A);
  hold(BTN_B, 1000);
  CHECK(draw::testMode() == D_GALLERY, "done");
  CHECK(slotEmpty(2), "an all-off picture empties the slot");
  run(dg(), 700);
  CHECK(maxLevel() <= BR_LOW && lit() > 8, "the gallery shows it empty");
  /* editing an empty slot starts all off; done with nothing drawn leaves it empty */
  uint32_t w = host::flashWrites;
  dEdit();
  CHECK(picture::blank(draw::testPic()), "an empty slot starts all off");
  hold(BTN_B, 1000);
  CHECK(slotEmpty(2) && host::flashWrites == w, "and nothing is written");
}

KC_TEST(draw_editor_exit_gesture_keeps_the_picture) {
  /* B and A together, in both orders, with A's paint and without: the
     picture ends as it was drawn before. Direct (the engine's freeze isn't
     in this driver): what the card does with the buttons down. */
  for (int order = 0; order < 4; order++) {
    dOpen();
    dEdit();
    pressBtn(BTN_A);  // (5,5) MAX: drawn before
    pressBtn(BTN_RIGHT);
    uint8_t before[PICTURE_BYTES];
    memcpy(before, draw::testPic(), PICTURE_BYTES);
    int brush = draw::testBrush();
    if (order == 0) {  // A, then B 60 ms later: A paints (6,5), the B undoes it
      thumb = BTN_A;
      run(dg(), 60);
      thumb = BTN_A | BTN_B;
      run(dg(), 1200);
    } else if (order == 1) {  // B, then A: A paints nothing
      thumb = BTN_B;
      run(dg(), 60);
      thumb = BTN_A | BTN_B;
      run(dg(), 1200);
    } else if (order == 2) {  // together
      thumb = BTN_A | BTN_B;
      run(dg(), 1200);
    } else {  // A with the cursor moving, B comes down 100 ms into it
      thumb = BTN_A | BTN_RIGHT;
      run(dg(), 40);
      thumb = BTN_A | BTN_B;
      run(dg(), 1200);
    }
    thumb = 0;
    run(dg(), 100);
    CHECK(draw::testBrush() == brush, "order %d: the brush didn't change", order);
    CHECK(draw::testMode() == D_EDIT, "order %d: still in the editor, nothing done (%d)", order, draw::testMode());
    if (order == 3) {  // the drag painted one more pixel before the B: undone with it
      CHECK(picture::get(draw::testPic(), 6, 5) == 0 || memcmp(draw::testPic(), before, PICTURE_BYTES) == 0, "order 3");
    }
    CHECK(memcmp(draw::testPic(), before, PICTURE_BYTES) == 0, "order %d: the picture is as it was before the gesture", order);
    /* onLeave stores what is there */
    CHECK(engine::onLeave != nullptr, "onLeave is set");
    engine::onLeave();
    CHECK(slotIs(0, before), "order %d: onLeave stored the picture", order);
    CHECK(draw::testMode() == D_EDIT, "onLeave never changes the mode");
  }
  /* an A painted well before B stays: it was meant */
  dOpen();
  dEdit();
  thumb = BTN_A;
  run(dg(), 60);
  thumb = 0;
  run(dg(), 40);
  pressBtn(BTN_RIGHT);  // a fresh pixel: A again on (5, 5) would clear it
  thumb = BTN_A;
  run(dg(), 400);
  thumb = BTN_A | BTN_B;
  run(dg(), 100);
  thumb = 0;
  run(dg(), 100);
  CHECK(picture::get(draw::testPic(), 6, 5) == BR_MAX, "a paint 400 ms before B stays");
}

KC_TEST(draw_editor_b_tap_with_a_meanwhile_is_not_a_brush) {
  dOpen();
  dEdit();
  pressBtn(BTN_RIGHT);
  /* B down, A tapped inside it, B up: no brush change */
  thumb = BTN_B;
  run(dg(), 200);
  thumb = BTN_B | BTN_A;
  run(dg(), 60);
  thumb = BTN_B;
  run(dg(), 100);
  thumb = 0;
  run(dg(), 100);
  CHECK(draw::testBrush() == 0, "B with an A inside it: no new brush");
  CHECK(picture::blank(draw::testPic()), "...and A, with B down, painted nothing");
  pressBtn(BTN_B);
  CHECK(draw::testBrush() == 1, "a plain B tap does");
}

/* The engine's own round: the exit (with the freeze, 1.2 s) and the sleep. */
static const char* dName() { return "DRAW"; }

KC_TEST(draw_engine_exit_stores_the_picture) {
  for (int order = 0; order < 2; order++) {
    boot();
    static int ord;
    ord = order;
    host::buttonScript = [](uint32_t ms) -> uint8_t {
      uint8_t b = 0;
      if (ms >= 500 && ms < 560) b |= BTN_A;   // the editor
      if (ms >= 800 && ms < 860) b |= BTN_RIGHT;
      if (ms >= 1000 && ms < 1060) b |= BTN_A;  // paint (6,5)
      if (ms >= 1300 && ms < 1360) b |= BTN_RIGHT;
      if (ord == 0) {  // A, then B 60 ms later, held to the exit
        if (ms >= 1700 && ms < 3500) b |= BTN_A;
        if (ms >= 1760 && ms < 3500) b |= BTN_B;
      } else {         // B, then A
        if (ms >= 1700 && ms < 3500) b |= BTN_B;
        if (ms >= 1760 && ms < 3500) b |= BTN_A;
      }
      return b;
    };
    host::deadlineMs = 20000;
    engine::runRound(gameNamed(dName()), 40);
    uint8_t want[PICTURE_BYTES];
    makePic(want, {{6, 5, 7}});
    CHECK(slotIs(0, want), "order %d: the exit stored the picture as drawn before it", order);
    CHECK(host::nowMs() < 6000, "left at %u ms", host::nowMs());
  }
}

KC_TEST(draw_engine_sleep_stores_the_picture) {
  boot();
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms >= 500 && ms < 560) return BTN_A;
    if (ms >= 800 && ms < 860) return BTN_A;  // paint (5,5)
    if (ms >= 400000 && ms < 400500) return BTN_LEFT | BTN_A;  // the wake
    return 0;
  };
  host::deadlineMs = 500000;
  engine::runRound(gameNamed(dName()), 40);
  CHECK(host::sleeps >= 1, "it slept (%u)", host::sleeps);
  uint8_t want[PICTURE_BYTES];
  makePic(want, {{5, 5, 7}});
  CHECK(slotIs(0, want), "the picture was stored before the sleep");
}

/* ---------------------------------------------------------------- *
 *  The slideshow                                                    *
 * ---------------------------------------------------------------- */

static void showSetup() {
  boot();
  putPic(0, {{0, 0, 7}});
  putPic(2, {{2, 2, 7}});
  putPic(5, {{5, 5, 7}});
  draw::testClear();
  startKeep();
  sound::setVolume(VOL_HIGH);
  run(dg(), 700);
}

KC_TEST(draw_slideshow_shows_only_pictures_and_slides) {
  showSetup();
  /* from slot 4 (empty): starts at the next picture, slot 6 */
  for (int i = 0; i < 3; i++) pressBtn(BTN_RIGHT);
  pressBtn(BTN_RIGHT);
  CHECK(draw::testSlot() == 4, "slot 5, empty");
  run(dg(), 700);
  sound::stop();
  pressBtn(BTN_B);
  CHECK(draw::testMode() == D_SHOW && engine::keepAwake, "B starts the slideshow, awake");
  CHECK(draw::testShowSlot() == 5, "from the next picture (%d)", draw::testShowSlot());
  CHECK(gfx::get(5, 5) == 7 && lit() == 1, "it shows slot 6's picture (%d, %d lit)", gfx::get(5, 5), lit());
  /* 3 s later it slides in the next, a column a frame */
  run(dg(), 2800);
  CHECK(draw::testShowCol() == 0 && gfx::get(5, 5) == 7, "still the first at 2.9 s");
  run(dg(), 200);
  CHECK(draw::testShowCol() > 0, "sliding at 3 s");
  int c0 = draw::testShowCol();
  run(dg(), FRAME_MS);
  CHECK(draw::testShowCol() == c0 + 1, "a column a frame");
  /* mid-slide: the old one has moved left and the new one (slot 1, the wrap) is coming in from the right */
  run(dg(), FRAME_MS * 3);
  int k = draw::testShowCol();
  CHECK(gfx::get((int8_t)(5 - k), 5) == 7 && gfx::get((int8_t)(12 - k), 0) == 7, "both on screen: the old at x %d, the new at x %d (col %d)", 5 - k, 12 - k, k);
  run(dg(), 500);
  CHECK(draw::testShowCol() == 0 && draw::testShowSlot() == 0 && gfx::get(0, 0) == 7 && lit() == 1, "slot 1 arrived");
  /* the order: 1, 3, 6, then round; never an empty slot */
  std::vector<int> seen;
  int last = -1;
  for (int f = 0; f < 150 * 8; f++) {
    run(dg(), FRAME_MS);
    if (draw::testShowCol() == 0 && draw::testShowSlot() != last) {
      last = draw::testShowSlot();
      seen.push_back(last);
    }
  }
  bool ok = seen.size() >= 6;
  for (size_t i = 0; i < seen.size() && ok; i++) ok = seen[i] == 0 || seen[i] == 2 || seen[i] == 5;
  CHECK(ok, "only the non-empty slots (%zu changes)", seen.size());
  ok = true;
  static const int order[3] = {0, 2, 5};
  for (size_t i = 0; i + 1 < seen.size(); i++) {
    int a = -1;
    for (int j = 0; j < 3; j++) a = order[j] == seen[i] ? j : a;
    ok = ok && seen[i + 1] == order[(a + 1) % 3];
  }
  CHECK(ok, "in order, round again");
  CHECK(!sound::busy(), "nothing sounds during the slideshow");
}

KC_TEST(draw_slideshow_press_ends_it_and_does_nothing_more) {
  const uint8_t buttons[6] = {BTN_A, BTN_B, BTN_LEFT, BTN_RIGHT, BTN_UP, BTN_DOWN};
  for (int bi = 0; bi < 6; bi++) {
    showSetup();
    pressBtn(BTN_B);
    CHECK(draw::testMode() == D_SHOW, "show %d", bi);
    run(dg(), 4000);  // into the second picture
    int slot = draw::testShowSlot();
    thumb = buttons[bi];
    run(dg(), 40);
    CHECK(draw::testMode() == D_GALLERY, "button %d ends it: the gallery", bi);
    CHECK(!engine::keepAwake, "keepAwake off again");
    CHECK(draw::testSlot() == slot, "on the picture that was showing (%d vs %d)", draw::testSlot(), slot);
    run(dg(), 600);  // still held
    CHECK(draw::testMode() == D_GALLERY && draw::testSlot() == slot, "button %d held on: no action in the gallery (mode %d slot %d)", bi, draw::testMode(), draw::testSlot());
    thumb = 0;
    run(dg(), 300);
    CHECK(draw::testMode() == D_GALLERY && draw::testSlot() == slot, "button %d let go: nothing", bi);
    uint8_t cur[PICTURE_BYTES];
    uint8_t n = save::loadItem(ITEM_PICTURE(slot), cur, PICTURE_BYTES);
    CHECK(n == PICTURE_BYTES && gfx::get((int8_t)(slot == 0 ? 0 : slot == 2 ? 2 : 5), (int8_t)(slot == 0 ? 0 : slot == 2 ? 2 : 5)) == 7, "...showing the picture");
  }
  /* a quick tap, down and up between two frames, is still a press */
  showSetup();
  pressBtn(BTN_B);
  run(dg(), 300);
  thumb = BTN_RIGHT;
  run(dg(), 20);
  thumb = 0;
  run(dg(), 100);
  CHECK(draw::testMode() == D_GALLERY, "a one-frame press ends it too");
}

KC_TEST(draw_slideshow_with_nothing_buzzes) {
  boot();
  draw::testClear();
  startKeep();
  sound::setVolume(VOL_HIGH);
  run(dg(), 700);
  sound::stop();
  pressBtn(BTN_B);
  CHECK(draw::testMode() == D_GALLERY && !engine::keepAwake, "no picture: no slideshow");
  CHECK(sound::busy(), "a short low buzz");
  /* one picture: it just stays, no slide */
  boot();
  putPic(3, {{4, 4, 5}});
  draw::testClear();
  startKeep();
  run(dg(), 700);
  for (int i = 0; i < 3; i++) pressBtn(BTN_RIGHT);
  run(dg(), 700);
  pressBtn(BTN_B);
  CHECK(draw::testMode() == D_SHOW, "one picture: shows");
  run(dg(), 20000);
  CHECK(draw::testShowCol() == 0 && gfx::get(4, 4) == 5 && lit() == 1, "...and stays, never sliding");
}

KC_TEST(draw_slideshow_never_sleeps) {
  boot();
  putPic(0, {{0, 0, 7}});
  putPic(1, {{1, 1, 7}});
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms >= 1000 && ms < 1060) return BTN_B;                    // the slideshow
    if (ms >= 700000 && ms < 702500) return BTN_A | BTN_B;        // the exit, well past 10 minutes
    return 0;
  };
  host::deadlineMs = 800000;
  engine::runRound(gameNamed(dName()), 40);
  CHECK(host::sleeps == 0, "slept %u times in the slideshow", host::sleeps);
  CHECK(host::nowMs() >= 700000, "it ran to the exit at %u ms", host::nowMs());
}
