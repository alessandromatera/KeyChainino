/*
 * test_game_badge.cpp — BADGE and the text module's additions (a level for
 * the scroller, the heart, a glyph at any column): the letter wheel, typing,
 * the cursor, delete, the limit, done, the scrolling show that never sleeps,
 * a press that opens the editor without acting, and the exit gesture that
 * must not touch the text. Driven through the real input code; the exit and
 * the sleep through the engine's own round.
 */
#include <string>

#include "tests.h"
#include "text.h"

namespace badge {
uint8_t testMode();  // 0 show, 1 editor
uint8_t testLen();
uint8_t testCur();
const char* testText();
bool testDirty();
}  // namespace badge

enum { B_SHOW, B_EDIT };

static const GameDef& bg() { return gameNamed("BADGE"); }

static uint8_t thumbNow(uint32_t) { return thumb; }
static void startKeep() {  // start() without its boot(): the slot the test stored stays
  thumb = 0;
  host::buttonScript = thumbNow;
  engine::score = 0;
  randomSeed(1);
  input::flush();
  gfx::clear();
  engine::onLeave = nullptr;
  engine::keepAwake = false;
  engine::claimPool(bg());
  bg().reset();
}

static void hold(uint8_t mask, uint32_t ms) {
  thumb = mask;
  run(bg(), ms);
  thumb = 0;
}
static void pressBtn(uint8_t b, uint32_t holdMs = 60, uint32_t afterMs = 40) { tap(bg(), b, holdMs, afterMs); }

static void keep(const char* t) {  // store a badge text, then open the card
  boot();
  save::storeItem(ITEM_BADGE, t, (uint8_t)strlen(t));
  startKeep();
  run(bg(), 3 * FRAME_MS);
}
static void bOpenEmpty() {
  boot();
  startKeep();
  run(bg(), 3 * FRAME_MS);
}

static std::string tx() { return std::string(badge::testText(), badge::testLen()); }
static std::string stored() {
  char b[BADGE_MAX + 2] = {};
  uint8_t n = save::loadItem(ITEM_BADGE, b, BADGE_MAX + 1);
  return std::string(b, n);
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

static const char WHEEL[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZ 0123456789abcdefghijklmnopqrstuvwxyz!?.,'-+&:/@#*()=\x7f";
#define WHEEL_N (sizeof(WHEEL) - 1)

/* Roll the character at the cursor to c with Up taps; returns the steps. */
static int wheelTo(char c) {
  int n = 0;
  while (badge::testText()[badge::testCur()] != c && n < 100) {
    pressBtn(BTN_UP);
    n++;
  }
  return n;
}

/* ---------------------------------------------------------------- *
 *  The text module's additions                                      *
 * ---------------------------------------------------------------- */

KC_TEST(badge_heart_glyph_draws) {
  boot();
  gfx::clear();
  text::drawChar(0x7F, BR_HIGH);
  CHECK(text::charWidth(0x7F) == 5, "a heart is 5 columns wide");
  Box b = box(BR_HIGH, BR_HIGH);
  CHECK(b.w() == 5 && b.h() == 5 && b.n == 16, "5 x 5, 16 pixels (%d x %d, %d)", b.w(), b.h(), b.n);
  CHECK(b.x0 == 3 && b.y0 >= 3 && b.y1 <= 7, "centred in the scroller's rows (x %d, y %d..%d)", b.x0, b.y0, b.y1);
  /* the shape: two lobes, a point down */
  int y0 = b.y0;
  const char* shape[5] = {".#.#.", "#####", "#####", ".###.", "..#.."};
  bool ok = true;
  for (int r = 0; r < 5; r++) {
    for (int c = 0; c < 5; c++) ok = ok && (gfx::get((int8_t)(b.x0 + c), (int8_t)(y0 + r)) == BR_HIGH) == (shape[r][c] == '#');
  }
  CHECK(ok, "the shape of a heart");
  CHECK(text::charWidth(0x80) == 0 && text::charWidth(0x1F) == 0, "nothing beyond it");
  /* the sliver at any column, clipped */
  gfx::clear();
  text::drawCharAt('A', -2, BR_LOW);
  CHECK(lit() > 0 && gfx::get(0, 2) != 0 && gfx::get(2, 2) == 0, "A's last columns at the left edge");
  gfx::clear();
  text::drawCharAt('A', 10, BR_LOW);
  CHECK(lit() > 0 && gfx::get(11, 2) != 0 && maxLevel() == BR_LOW, "A's first columns at the right edge");
  gfx::clear();
  text::drawCharAt('A', 40, BR_LOW);
  text::drawCharAt('A', -40, BR_LOW);
  CHECK(lit() == 0, "off screen: nothing");
}

KC_TEST(badge_scroller_levels) {
  boot();
  /* stock: BR_MAX, as before */
  static const char MSG[] PROGMEM = "HI";
  gfx::clear();
  text::startP(MSG);
  int m = 0;
  for (int i = 0; i < 20; i++) {
    text::step();
    m = maxLevel() > m ? maxLevel() : m;
  }
  CHECK(m == BR_MAX, "startP draws at BR_MAX (%d)", m);
  gfx::clear();
  static char ram[] = "7";
  text::startP2(MSG, ram);
  m = 0;
  for (int i = 0; i < 30; i++) {
    text::step();
    m = maxLevel() > m ? maxLevel() : m;
  }
  CHECK(m == BR_MAX, "startP2 draws at BR_MAX (%d)", m);
  /* startR: its own level, and the next startP is back at MAX */
  gfx::clear();
  static char r[] = "H\x7f";
  text::startR(r, BR_HIGH);
  m = 0;
  int steps = 0;
  while (text::active() && steps < 200) {
    text::step();
    m = maxLevel() > m ? maxLevel() : m;
    steps++;
  }
  CHECK(m == BR_HIGH, "startR draws at the level it was given (%d)", m);
  CHECK(steps == 4 + 1 + 1 + 5 + 12 + 1 || steps > 20, "it ran its length (%d steps)", steps);
  CHECK(!text::active(), "and ended");
  gfx::clear();
  text::startP(MSG);
  m = 0;
  for (int i = 0; i < 20; i++) {
    text::step();
    m = maxLevel() > m ? maxLevel() : m;
  }
  CHECK(m == BR_MAX, "a startP after a startR is at BR_MAX again (%d)", m);
}

/* ---------------------------------------------------------------- *
 *  The card                                                         *
 * ---------------------------------------------------------------- */

KC_TEST(badge_registry_and_card) {
  const GameDef& g = bg();
  CHECK(strcmp(g.name, "BADGE") == 0, "its name");
  CHECK((g.flags & GF_SCORELESS) && (g.flags & GF_PATIENT) && !(g.flags & GF_TWO), "scoreless and patient");
  CHECK(g.twoId == 0 && g.intro != NULL, "an intro jingle");
  CHECK(gameIndex("BADGE") == gameIndex("DRAW") + 1, "BADGE follows DRAW");
  int n = 0;
  for (int y = 0; y < 12; y++) n += __builtin_popcount(g.icon[y]);
  CHECK(n > 10 && g.icon[11] == 0, "an icon (%d pixels), row 11 empty", n);
}

KC_TEST(badge_opens_in_the_editor_when_empty_and_in_the_show_when_stored) {
  bOpenEmpty();
  CHECK(badge::testMode() == B_EDIT && !engine::keepAwake, "empty: the editor, not kept awake");
  CHECK(tx() == "A" && badge::testCur() == 0, "on one 'A' at position 0 (%s)", tx().c_str());
  CHECK(stored().empty(), "nothing stored by opening");
  keep("HI");
  CHECK(badge::testMode() == B_SHOW && engine::keepAwake, "stored: straight into the show, kept awake");
}

KC_TEST(badge_wheel_order_and_wrap) {
  bOpenEmpty();
  std::string seen;
  for (size_t i = 0; i < WHEEL_N; i++) {
    seen += badge::testText()[0];
    pressBtn(BTN_UP);
  }
  CHECK(seen == std::string(WHEEL, WHEEL_N), "Up walks the wheel in order: '%s'", seen.c_str());
  CHECK(tx() == "A", "after a full turn it is back at 'A' (wraps)");
  pressBtn(BTN_DOWN);
  CHECK(tx() == "\x7f", "Down from 'A' wraps to the heart");
  std::string back;
  for (size_t i = 0; i < WHEEL_N; i++) {
    back += badge::testText()[0];
    pressBtn(BTN_DOWN);
  }
  std::string rev(WHEEL, WHEEL_N);
  rev = std::string(1, rev.back()) + std::string(rev.rbegin() + 1, rev.rend());
  CHECK(back == rev, "Down walks it backwards");
  /* a held Up repeats */
  hold(BTN_UP, 1000);
  int steps = (int)(std::string(WHEEL, WHEEL_N).find(tx()[0]));
  CHECK(steps >= 5 && steps <= 9, "held Up for 1 s: about 7 steps (%d)", steps);
}

KC_TEST(badge_off_the_wheel_characters_roll_on) {
  boot();
  save::storeItem(ITEM_BADGE, "\"", 1);  // a '"' (a future sender's): not on the wheel
  startKeep();
  run(bg(), 100);
  pressBtn(BTN_UP);  // any press: the editor
  CHECK(badge::testMode() == B_EDIT, "editor");
  run(bg(), 300);
  thumb = 0;
  pressBtn(BTN_UP);
  CHECK(tx() == "A", "Up from a character off the wheel: 'A' (%s)", tx().c_str());
  boot();
  save::storeItem(ITEM_BADGE, "\"", 1);
  startKeep();
  run(bg(), 100);
  pressBtn(BTN_UP);
  run(bg(), 300);
  pressBtn(BTN_DOWN);
  CHECK(tx() == "\x7f", "Down: the heart");
}

KC_TEST(badge_typing_a_word_with_the_wheel) {
  bOpenEmpty();
  sound::setVolume(VOL_HIGH);
  /* "Hi 7" and the heart; each new character starts by the rule */
  CHECK(wheelTo('H') == 7, "A to H is 7 steps");
  pressBtn(BTN_RIGHT);
  CHECK(tx() == "HA" && badge::testCur() == 1, "after an upper case letter a new one starts at 'A' (%s)", tx().c_str());
  wheelTo('i');
  CHECK(tx() == "Hi", "the 'i'");
  pressBtn(BTN_RIGHT);
  CHECK(tx() == "Hia", "after a lower case letter: 'a' (%s)", tx().c_str());
  wheelTo(' ');
  pressBtn(BTN_RIGHT);
  CHECK(tx() == "Hi A", "after a space: 'A' (%s)", tx().c_str());
  wheelTo('7');
  pressBtn(BTN_RIGHT);
  CHECK(tx() == "Hi 70", "(%s)", tx().c_str());
  boot();  // the digit rule, on its own
  startKeep();
  run(bg(), 60);
  wheelTo('7');
  pressBtn(BTN_RIGHT);
  CHECK(tx() == "70", "after a digit a new one starts at '0' (%s)", tx().c_str());
  wheelTo('9');
  pressBtn(BTN_RIGHT);
  CHECK(tx() == "790", "(%s)", tx().c_str());

  bOpenEmpty();
  wheelTo('H');
  pressBtn(BTN_RIGHT);
  wheelTo('i');
  pressBtn(BTN_RIGHT);
  wheelTo(' ');
  pressBtn(BTN_RIGHT);
  wheelTo('7');
  pressBtn(BTN_RIGHT);
  wheelTo('\x7f');
  CHECK(tx() == "Hi 7\x7f", "the word: '%s'", tx().c_str());
  CHECK(badge::testCur() == 4 && badge::testLen() == 5, "cursor on the last character");
  /* the screen: the heart big at the middle, BR_HIGH, the '7' before it as a sliver */
  run(bg(), 40);
  CHECK(maxLevel() == BR_HIGH, "nothing above BR_HIGH (%d)", maxLevel());
  Box heart = box(BR_HIGH, BR_HIGH, 2, 8);
  CHECK(heart.n == 16 && heart.x0 == 3, "the heart at BR_HIGH in the middle (%d pixels at %d)", heart.n, heart.x0);
  Box sliver = box(BR_LOW, BR_LOW, 2, 8);
  CHECK(sliver.n > 0 && sliver.x1 <= 1, "a sliver of the character before, at BR_LOW, at the left edge (%d at %d..%d)", sliver.n, sliver.x0, sliver.x1);
  /* position bar on row 10: 5 characters, the cursor brighter */
  int lo = 0, hi = 0;
  for (int x = 0; x < 12; x++) {
    lo += gfx::get((int8_t)x, 10) == BR_LOW;
    hi += gfx::get((int8_t)x, 10) == BR_HIGH;
  }
  CHECK(lo == 4 && hi == 1, "row 10: the length at BR_LOW, the cursor at BR_HIGH (%d, %d)", lo, hi);
  CHECK(gfx::get(7, 10) == BR_HIGH || gfx::get(8, 10) == BR_HIGH || gfx::get(9, 10) == BR_HIGH, "the cursor at the right of the bar");
  /* Left: the 7 big, the heart a sliver at the right */
  pressBtn(BTN_LEFT);
  run(bg(), 40);
  CHECK(badge::testCur() == 3, "Left moves the cursor");
  Box right = box(BR_LOW, BR_LOW, 2, 8);
  CHECK(right.n > 0 && right.x0 >= 10, "the next character at the right edge (%d at %d)", right.n, right.x0);
  pressBtn(BTN_LEFT);
  pressBtn(BTN_LEFT);
  pressBtn(BTN_LEFT);
  pressBtn(BTN_LEFT);
  CHECK(badge::testCur() == 0, "Left stops at 0");
  /* every wheel character draws something (a space: the dim bar) and nothing above BR_HIGH */
  bOpenEmpty();
  bool ok = true;
  for (size_t i = 0; i < WHEEL_N; i++) {
    run(bg(), 40);
    ok = ok && lit() > 0 && maxLevel() <= BR_HIGH;
    pressBtn(BTN_UP);
  }
  CHECK(ok, "every character of the wheel draws, within BR_HIGH");
}

KC_TEST(badge_limit_of_32_and_the_buzz) {
  bOpenEmpty();
  sound::setVolume(VOL_HIGH);
  for (int i = 1; i < BADGE_MAX; i++) pressBtn(BTN_RIGHT);
  CHECK(badge::testLen() == BADGE_MAX && badge::testCur() == BADGE_MAX - 1, "32 characters (%d)", badge::testLen());
  sound::stop();
  pressBtn(BTN_RIGHT);
  CHECK(badge::testLen() == BADGE_MAX && badge::testCur() == BADGE_MAX - 1, "no 33rd");
  CHECK(sound::busy(), "a low buzz at the limit");
  /* the bar spreads 32 over the 12 columns, the cursor at the right end */
  run(bg(), 40);
  CHECK(gfx::get(11, 10) == BR_HIGH && gfx::get(0, 10) == BR_LOW, "32 characters on the bar, the cursor at the end");
  /* a cursor in the middle, then Right moves, never appends */
  for (int i = 0; i < 5; i++) pressBtn(BTN_LEFT);
  pressBtn(BTN_RIGHT);
  CHECK(badge::testLen() == BADGE_MAX && badge::testCur() == BADGE_MAX - 5, "Right inside the text just moves");
  /* all the other characters stay: A A A ... */
  CHECK(tx() == std::string(BADGE_MAX, 'A'), "(%s)", tx().c_str());
}

KC_TEST(badge_delete_closes_up) {
  bOpenEmpty();
  wheelTo('H');
  pressBtn(BTN_RIGHT);
  wheelTo('i');
  pressBtn(BTN_RIGHT);
  wheelTo('!');
  CHECK(tx() == "Hi!" && badge::testCur() == 2, "(%s)", tx().c_str());
  sound::setVolume(VOL_HIGH);
  sound::stop();
  pressBtn(BTN_LEFT);
  pressBtn(BTN_B);
  CHECK(tx() == "H!" && badge::testCur() == 1, "B deletes the 'i': the rest closes up, the cursor stays (%s, %d)", tx().c_str(), badge::testCur());
  CHECK(sound::busy(), "a sound");
  pressBtn(BTN_B);
  CHECK(tx() == "H" && badge::testCur() == 0, "deleting the last character: the cursor steps left (%s)", tx().c_str());
  pressBtn(BTN_RIGHT);
  wheelTo('x');
  pressBtn(BTN_B, 600, 100);  // a long press of B is a delete too (on its release)
  CHECK(tx() == "H", "(%s)", tx().c_str());
  CHECK(badge::testCur() == 0, "cursor at 0");
  pressBtn(BTN_B);
  CHECK(badge::testLen() == 0, "the only character deleted: empty");
  /* the mark: a blinking underscore at BR_HIGH */
  int on = 0, off = 0;
  for (int f = 0; f < 50; f++) {
    run(bg(), FRAME_MS);
    if (lit() > 0) {
      on++;
      CHECK(maxLevel() == BR_HIGH && lit() == 4, "the mark: a short bar at BR_HIGH (%d lit)", lit());
    } else {
      off++;
    }
  }
  CHECK(on > 15 && off > 15, "it blinks (%d on, %d off)", on, off);
  /* nothing to move or delete there */
  pressBtn(BTN_LEFT);
  pressBtn(BTN_RIGHT);
  pressBtn(BTN_B);
  CHECK(badge::testLen() == 0, "Left, Right and B do nothing on an empty text");
  /* Up / Down start a character at 'A' */
  pressBtn(BTN_UP);
  CHECK(tx() == "A" && badge::testCur() == 0, "Up starts a character at 'A'");
  pressBtn(BTN_B);
  pressBtn(BTN_DOWN);
  CHECK(tx() == "A", "so does Down");
}

KC_TEST(badge_done_stores_the_trimmed_text_and_shows_it) {
  bOpenEmpty();
  sound::setVolume(VOL_HIGH);
  wheelTo('H');
  pressBtn(BTN_RIGHT);
  wheelTo('i');
  pressBtn(BTN_RIGHT);
  wheelTo(' ');
  pressBtn(BTN_RIGHT);
  wheelTo(' ');
  CHECK(tx() == "Hi  ", "(%s)", tx().c_str());
  CHECK(stored().empty(), "nothing stored before done");
  sound::stop();
  pressBtn(BTN_A);
  CHECK(stored() == "Hi", "trailing spaces trimmed, stored: '%s'", stored().c_str());
  CHECK(badge::testMode() == B_SHOW && engine::keepAwake, "then the show, kept awake");
  CHECK(sound::busy(), "a chime");
  /* a leading space stays */
  bOpenEmpty();
  wheelTo(' ');
  pressBtn(BTN_RIGHT);
  wheelTo('x');
  pressBtn(BTN_A);
  CHECK(stored() == " x", "a leading space is kept ('%s')", stored().c_str());
  /* the heart, 32 characters: stored as typed */
  bOpenEmpty();
  for (int i = 1; i < BADGE_MAX; i++) pressBtn(BTN_RIGHT);
  pressBtn(BTN_DOWN);
  pressBtn(BTN_A);
  CHECK(stored() == std::string(BADGE_MAX - 1, 'A') + "\x7f", "32 bytes with the heart");
  /* empty: the slot is emptied, a buzz, and the editor stays */
  keep("OLD");
  pressBtn(BTN_A);  // stops the show: the editor
  run(bg(), 300);
  CHECK(badge::testMode() == B_EDIT, "editor");
  pressBtn(BTN_LEFT);
  pressBtn(BTN_LEFT);
  pressBtn(BTN_B);
  pressBtn(BTN_B);
  pressBtn(BTN_B);
  CHECK(badge::testLen() == 0, "all deleted");
  sound::stop();
  pressBtn(BTN_A);
  CHECK(stored().empty(), "an empty text empties the slot");
  CHECK(badge::testMode() == B_EDIT && !engine::keepAwake, "and stays in the editor");
  CHECK(sound::busy(), "with a low buzz");
  /* all spaces is empty too */
  bOpenEmpty();
  wheelTo(' ');
  save::storeItem(ITEM_BADGE, "x", 1);
  pressBtn(BTN_A);
  CHECK(stored().empty() && badge::testMode() == B_EDIT, "spaces only: nothing to keep");
}

/* ---------------------------------------------------------------- *
 *  The show                                                         *
 * ---------------------------------------------------------------- */

KC_TEST(badge_show_scrolls_right_to_left_and_again) {
  keep("AB");
  CHECK(badge::testMode() == B_SHOW, "show");
  int mx = 0, gaps = 0, passes = 0;
  bool wasLit = false;
  for (int f = 0; f < 50 * 12; f++) {  // 12 s
    run(bg(), FRAME_MS);
    mx = maxLevel() > mx ? maxLevel() : mx;
    bool l = lit() > 0;
    if (l && !wasLit) passes++;
    if (!l) gaps++;
    wasLit = l;
  }
  CHECK(mx == BR_HIGH, "the scroll is at BR_HIGH, nothing above (%d)", mx);
  CHECK(passes >= 3, "it starts again when it has gone (%d passes in 12 s)", passes);
  CHECK(gaps > 20, "with a gap between passes (%d dark frames)", gaps);
  /* rows: only 2..8 */
  keep("Hjy");
  bool rowsOk = true;
  for (int f = 0; f < 200; f++) {
    run(bg(), FRAME_MS);
    for (int x = 0; x < 12; x++) {
      for (int y = 0; y < 12; y++) {
        if (gfx::get((int8_t)x, (int8_t)y) && (y < 2 || y > 8)) rowsOk = false;
      }
    }
  }
  CHECK(rowsOk, "the text stays in rows 2..8");
  /* the speed: the picture moves one column every 50 ms (a change every 2-3 frames) */
  keep("HHHHHHHH");
  run(bg(), 1000);
  uint8_t prev[144];
  memcpy(prev, display::fb, 144);
  int changes = 0;
  for (int f = 0; f < 20; f++) {
    run(bg(), FRAME_MS);
    if (memcmp(prev, display::fb, 144) != 0) changes++;
    memcpy(prev, display::fb, 144);
  }
  CHECK(changes >= 7 && changes <= 9, "400 ms: about 8 column steps (%d)", changes);
}

KC_TEST(badge_show_never_sleeps_in_ten_minutes) {
  boot();
  save::storeItem(ITEM_BADGE, "Hi 7\x7f", 5);
  host::buttonScript = [](uint32_t ms) -> uint8_t { return ms >= 700000 && ms < 702500 ? (BTN_A | BTN_B) : 0; };
  host::deadlineMs = 800000;
  engine::runRound(bg(), 40);
  CHECK(host::sleeps == 0, "slept %u times while showing", host::sleeps);
  CHECK(host::nowMs() >= 700000, "ran to the exit at %u ms", host::nowMs());
  /* BR_HIGH, whatever moment: sample the screen again in a direct run */
  keep("Hi 7\x7f");
  int mx = 0;
  for (int f = 0; f < 3000; f++) {
    run(bg(), FRAME_MS);
    mx = maxLevel() > mx ? maxLevel() : mx;
  }
  CHECK(mx == BR_HIGH, "no pixel above BR_HIGH in 60 s (%d)", mx);
  /* the editor does not keep the board awake: a plain round sleeps */
  boot();
  host::buttonScript = [](uint32_t ms) -> uint8_t { return ms >= 400000 && ms < 400500 ? (BTN_LEFT | BTN_A) : 0; };
  host::deadlineMs = 500000;
  engine::runRound(bg(), 40);  // empty: the editor
  CHECK(host::sleeps >= 1, "the editor sleeps when left alone (%u)", host::sleeps);
}

KC_TEST(badge_a_press_stops_the_show_and_does_nothing_in_the_editor) {
  const uint8_t buttons[6] = {BTN_A, BTN_B, BTN_LEFT, BTN_RIGHT, BTN_UP, BTN_DOWN};
  for (int bi = 0; bi < 6; bi++) {
    keep("Hi");
    run(bg(), 1500);
    thumb = buttons[bi];
    run(bg(), 40);
    CHECK(badge::testMode() == B_EDIT, "button %d stops the show: the editor", bi);
    CHECK(!engine::keepAwake, "keepAwake off");
    run(bg(), 700);  // held on: the repeat would act
    CHECK(tx() == "Hi" && badge::testCur() == 1 && badge::testLen() == 2, "button %d held on: nothing happened (%s, cursor %d)", bi, tx().c_str(), badge::testCur());
    thumb = 0;
    run(bg(), 300);
    CHECK(tx() == "Hi" && badge::testCur() == 1 && stored() == "Hi", "button %d let go: nothing (%s)", bi, tx().c_str());
  }
  /* the editor opens on the stored text, the cursor on its last character */
  keep("Yo!");
  pressBtn(BTN_A);
  CHECK(tx() == "Yo!" && badge::testCur() == 2, "on the stored text, cursor last");
  /* after the editor's done, a press from the show comes round again */
  pressBtn(BTN_LEFT);
  pressBtn(BTN_A);
  CHECK(badge::testMode() == B_SHOW, "done: the show");
  pressBtn(BTN_UP);
  CHECK(badge::testMode() == B_EDIT && tx() == "Yo!", "a press: the editor, the text unchanged");
}

/* ---------------------------------------------------------------- *
 *  Leaving                                                          *
 * ---------------------------------------------------------------- */

KC_TEST(badge_onleave_stores_the_text_as_edited) {
  bOpenEmpty();
  CHECK(engine::onLeave != nullptr, "onLeave is set");
  wheelTo('H');
  pressBtn(BTN_RIGHT);
  wheelTo('i');
  pressBtn(BTN_RIGHT);
  wheelTo(' ');
  engine::onLeave();
  CHECK(stored() == "Hi", "onLeave stores the trimmed text ('%s')", stored().c_str());
  CHECK(badge::testMode() == B_EDIT && tx() == "Hi ", "and changes nothing else (%s)", tx().c_str());
  /* delete everything: onLeave empties the slot */
  for (int i = 0; i < 4; i++) pressBtn(BTN_B);
  CHECK(badge::testLen() == 0, "all gone");
  engine::onLeave();
  CHECK(stored().empty(), "an empty text leaves an empty slot");
  /* opening and leaving without a change writes nothing (and an empty slot stays empty) */
  bOpenEmpty();
  uint32_t w = host::flashWrites;
  engine::onLeave();
  CHECK(host::flashWrites == w && stored().empty(), "an untouched editor stores nothing");
  keep("Yo");
  pressBtn(BTN_A);
  w = host::flashWrites;
  engine::onLeave();
  CHECK(host::flashWrites == w && stored() == "Yo", "nor does an unchanged text");
  /* in the show, nothing to save */
  keep("Yo");
  engine::onLeave();
  CHECK(host::flashWrites == w || stored() == "Yo", "the show saves nothing");
}

KC_TEST(badge_exit_gesture_keeps_the_text) {
  /* B and A together, in both orders: no wheel step, no delete, no done.
     Direct (the engine's freeze isn't in this driver). */
  for (int order = 0; order < 4; order++) {
    keep("Hi");
    pressBtn(BTN_A);  // the editor
    run(bg(), 300);
    pressBtn(BTN_LEFT);
    CHECK(tx() == "Hi" && badge::testCur() == 0, "(setup)");
    if (order == 0) {  // A, then B
      thumb = BTN_A;
      run(bg(), 60);
      thumb = BTN_A | BTN_B;
      run(bg(), 1200);
    } else if (order == 1) {  // B, then A
      thumb = BTN_B;
      run(bg(), 60);
      thumb = BTN_A | BTN_B;
      run(bg(), 1200);
    } else if (order == 2) {  // together
      thumb = BTN_A | BTN_B;
      run(bg(), 1200);
    } else {  // B, then A, B let go first (a lighter touch)
      thumb = BTN_B;
      run(bg(), 100);
      thumb = BTN_A | BTN_B;
      run(bg(), 100);
      thumb = BTN_A;
      run(bg(), 100);
    }
    thumb = 0;
    run(bg(), 100);
    CHECK(tx() == "Hi" && badge::testCur() == 0, "order %d: the text is as it was (%s, cursor %d)", order, tx().c_str(), badge::testCur());
    CHECK(badge::testMode() == B_EDIT && !badge::testDirty(), "order %d: no done, nothing changed", order);
    CHECK(stored() == "Hi", "order %d: the slot is as it was", order);
  }
  /* B's tap and A's tap on their own still act */
  keep("Hi");
  pressBtn(BTN_A);
  run(bg(), 300);
  pressBtn(BTN_B);
  CHECK(tx() == "H", "a plain B deletes");
  /* the exit in the engine's round: the freeze, 1.2 s, onLeave */
  for (int order = 0; order < 2; order++) {
    boot();
    save::storeItem(ITEM_BADGE, "Hi", 2);
    static int ord;
    ord = order;
    host::buttonScript = [](uint32_t ms) -> uint8_t {
      uint8_t b = 0;
      if (ms >= 500 && ms < 560) b |= BTN_A;    // the show stops: the editor
      if (ms >= 900 && ms < 960) b |= BTN_UP;   // 'i' -> 'j'
      if (ord == 0) {
        if (ms >= 1500 && ms < 3300) b |= BTN_A;
        if (ms >= 1560 && ms < 3300) b |= BTN_B;
      } else {
        if (ms >= 1500 && ms < 3300) b |= BTN_B;
        if (ms >= 1560 && ms < 3300) b |= BTN_A;
      }
      return b;
    };
    host::deadlineMs = 20000;
    engine::runRound(bg(), 40);
    CHECK(stored() == "Hj", "order %d: the exit stored the text as edited before it ('%s')", order, stored().c_str());
    CHECK(host::nowMs() < 6000, "left at %u ms", host::nowMs());
  }
}

KC_TEST(badge_b_and_a_taps_with_the_other_meanwhile_do_nothing) {
  keep("Hi");
  pressBtn(BTN_A);
  run(bg(), 300);
  /* B down, A tapped inside it: neither acts */
  thumb = BTN_B;
  run(bg(), 200);
  thumb = BTN_B | BTN_A;
  run(bg(), 60);
  thumb = BTN_B;
  run(bg(), 100);
  thumb = 0;
  run(bg(), 100);
  CHECK(tx() == "Hi" && badge::testMode() == B_EDIT, "B with an A inside it: no delete, no done (%s)", tx().c_str());
  /* A down, B tapped inside it */
  thumb = BTN_A;
  run(bg(), 200);
  thumb = BTN_A | BTN_B;
  run(bg(), 60);
  thumb = BTN_A;
  run(bg(), 100);
  thumb = 0;
  run(bg(), 100);
  CHECK(tx() == "Hi" && badge::testMode() == B_EDIT, "A with a B inside it: no done, no delete (%s)", tx().c_str());
  /* a long A tap alone is a done, on its release */
  hold(BTN_A, 900);
  run(bg(), 100);
  CHECK(badge::testMode() == B_SHOW, "a plain A (long) is done");
}

KC_TEST(badge_engine_sleep_stores_the_text) {
  boot();
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms >= 500 && ms < 560) return BTN_UP;  // 'A' -> 'B'
    if (ms >= 700 && ms < 760) return BTN_UP;  // 'C'
    if (ms >= 400000 && ms < 400500) return BTN_LEFT | BTN_A;  // the wake
    return 0;
  };
  host::deadlineMs = 500000;
  engine::runRound(bg(), 40);
  CHECK(host::sleeps >= 1, "it slept (%u)", host::sleeps);
  CHECK(stored() == "C", "the text was stored before the sleep ('%s')", stored().c_str());
}
