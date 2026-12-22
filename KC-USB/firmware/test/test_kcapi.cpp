/*
 * test_kcapi.cpp — the system's side of the KC API (src/kcapi.cpp; make test KC_API=1): the
 * table, the calls a game file makes through it, the library (its games in the menu, their records
 * and saves) and the adapter that runs a game file as a card. On the host a game file is a KcGame
 * of host pointers said to lie at a library address (kc::hostLib) whose setup() and loop() call the
 * table, as a game file's inline calls do on the chip. The game files
 * themselves (RISC-V) run on the simulator: simulator/tools/kc_examples.mjs, test/kcapi.test.mjs.
 */
#include "tests.h"

#if KC_API
#include <math.h>

#include "display.h"
#include "engine.h"
#include "gfx.h"
#include "input.h"
#include "kcapi.h"
#include "save.h"
#include "sound.h"

extern "C" const KcApi kc_api_table;

namespace {

const KcApi& T = kc_api_table;

/* The test's game: what its loop() does is set per test. */
uint16_t gScore;
uint32_t gVars[4];          // its "variables": [0] starts at 7 (the file's value), the rest at 0
const uint32_t gStart[1] = {7};
void (*gLoop)();
int gSetups, gLoops, gLeaves;
void tSetup() { gSetups++; }
void tLoop() {
  gLoops++;
  if (gLoop) gLoop();
}
void tLeave() { gLeaves++; }

KcGame game(const char* name, uint8_t kind = KC_KIND_GAME) {
  KcGame g = {};
  g.magic = KC_GAME_MAGIC;
  g.api = KC_API_VERSION;
  g.kind = kind;
  g.format = 1;
  g.name = name;
  g.score = &gScore;
  g.setup = tSetup;
  g.loop = tLoop;
  g.dataLoad = gStart;
  g.dataStart = gVars;
  g.dataEnd = gVars + 1;
  g.bssEnd = gVars + 4;
  return g;
}
KcGame slot[4];

/* The library holds game g alone (at 0x60000), selected as runGame() selects it. */
void use(const KcGame& g) {
  slot[0] = g;
  kc::hostLib[0] = {0x60000, &slot[0], 0};
  kc::hostGames = 1;
  kc::select(0);
  gLoop = nullptr;
  gSetups = gLoops = gLeaves = 0;
}
void none() { kc::hostGames = 0; }

int8_t menuUntil(uint32_t ms) {
  int8_t sel = -1;
  while (sel < 0 && host::nowMs() < ms) {
    input::poll();
    sel = menu::tick();
  }
  return sel;
}

uint8_t lv(int x, int y) { return display::fb[x * MATRIX_H + y]; }
int lit() {
  int n = 0;
  for (uint8_t v : display::fb) n += v != 0;
  return n;
}

}  // namespace

KC_TEST(kcapi_table_is_whole) {
  CHECK(T.version == KC_API_VERSION, "version %u", (unsigned)T.version);
  CHECK(T.count == KC_API_ENTRIES, "count %u, the table has %u", (unsigned)T.count, (unsigned)KC_API_ENTRIES);
  const void* const* e = (const void* const*)&T.win;
  for (uint32_t i = 0; i < KC_API_ENTRIES; i++) CHECK(e[i] != nullptr, "entry %u is empty", (unsigned)i);
}

KC_TEST(kcapi_lights_are_five_steps) {
  boot();
  const uint8_t want[5] = {BR_OFF, BR_LOW, BR_MID, BR_HIGH, BR_MAX};
  for (uint8_t s = 0; s < 5; s++) {
    T.drawPixel(s, 0, s);
    CHECK(lv(s, 0) == want[s], "step %u: level %u", s, lv(s, 0));
    CHECK(T.getPixel(s, 0) == s, "getPixel %u", T.getPixel(s, 0));
  }
  CHECK(T.getPixel(-1, 0) == 0 && T.getPixel(0, 12) == 0, "off the screen reads OFF");
  /* invertScreen: DIM <-> FULL, MEDIUM <-> BRIGHT, OFF stays */
  T.invertScreen();
  const uint8_t inv[5] = {0, 4, 3, 2, 1};
  for (uint8_t s = 0; s < 5; s++) CHECK(T.getPixel(s, 0) == inv[s], "inverted step %u: %u", s, T.getPixel(s, 0));
  T.fillScreen(2);
  CHECK(lit() == 144 && lv(5, 5) == BR_MID, "fillScreen");
  T.clear();
  CHECK(lit() == 0, "clear");
}

KC_TEST(kcapi_lines_and_shapes_clip) {
  boot();
  T.drawLine(-30000, 5, 30000, 5, 4);  // from far outside, across the screen
  for (int x = 0; x < 12; x++) CHECK(lv(x, 5) == BR_MAX, "row 5 at %d", x);
  CHECK(lit() == 12, "only row 5 (%d lit)", lit());
  T.clear();
  T.drawLine(0, 0, 11, 11, 4);
  for (int i = 0; i < 12; i++) CHECK(lv(i, i) == BR_MAX, "the diagonal at %d", i);
  T.clear();
  T.drawLine(20, 20, 40, 3, 4);  // all outside: nothing, and it ends
  CHECK(lit() == 0, "a line off the screen drew %d", lit());
  T.fillRect(-5, -5, 7, 7, 3);   // only (0..1, 0..1) on screen
  CHECK(lit() == 4, "fillRect clipped: %d", lit());
  T.clear();
  T.drawRect(2, 2, 4, 3, 4);
  CHECK(lit() == 10 && lv(2, 2) && lv(5, 4) && !lv(3, 3), "drawRect outline: %d", lit());
  T.clear();
  T.fillRect(0, 0, 0, 5, 4);
  CHECK(lit() == 0, "a 0-wide box draws nothing");
  T.drawCircle(5, 5, 0, 4);
  CHECK(lit() == 1 && lv(5, 5), "a circle of radius 0 is its centre");
  T.clear();
  T.fillCircle(5, 5, 2, 4);
  CHECK(lit() == 13, "fillCircle r 2: %d", lit());
  T.clear();
  T.drawCircle(5, 5, 4, 4);
  CHECK(!lv(5, 5) && lv(9, 5) && lv(5, 1), "drawCircle: an outline");
  T.clear();
  T.shiftScreen(100, 0);
  T.drawPixel(0, 0, 4);
  T.shiftScreen(3, 2);
  CHECK(lv(3, 2) == BR_MAX && lit() == 1, "shiftScreen");
}

KC_TEST(kcapi_images_from_text) {
  boot();
  T.fillScreen(2);
  T.drawImage(0, 0, 3, "#.0"
                       "123"
                       "4..",
              0xFF);
  CHECK(lv(0, 0) == BR_MAX && lv(1, 0) == BR_MID && lv(2, 0) == BR_OFF, "row 0: # . 0");
  CHECK(lv(0, 1) == BR_LOW && lv(1, 1) == BR_MID && lv(2, 1) == BR_HIGH, "row 1: 1 2 3");
  CHECK(lv(0, 2) == BR_MAX, "row 2: the 4");
  T.clear();
  T.drawImage(10, 10, 4, "####"
                         "####"
                         "####",
              1);  // half off the screen, every lit one DIM
  CHECK(lit() == 4 && lv(11, 11) == BR_LOW, "clipped and recoloured: %d", lit());
  T.clear();
  T.drawImage(0, 0, 0, "###", 0xFF);
  T.drawImage(0, 0, 2, nullptr, 0xFF);
  CHECK(lit() == 0, "no width, no picture: nothing");
}

KC_TEST(kcapi_text_and_numbers) {
  boot();
  int16_t x = T.drawText(0, "HI", 4);
  CHECK(x > 3 && x < 12, "drawText returns the next column: %d", x);
  CHECK(lit() > 0, "letters drawn");
  T.clear();
  CHECK(T.drawText(-200, "ABC", 4) < 0 && lit() == 0, "text far left: nothing drawn");
  T.drawNumber(11, 0, 42, 4);
  CHECK(lv(11, 0) || lv(10, 0) || lv(9, 0), "digits at the right edge");
  T.clear();
  T.drawNumber(-32000, 0, 65535, 4);  // nothing on screen, nothing wrapped round
  T.drawNumber(32000, 32000, 1, 4);
  CHECK(lit() == 0, "numbers off the screen drew %d", lit());
}

KC_TEST(kcapi_melodies_as_text) {
  boot();
  /* 240 beats a minute: 250 ms a beat; C6 E6 G6 one each, C7 two: 1250 ms */
  T.play("C6 E G C7:2");
  CHECK(R32_TMR1_CNT_END == 7644, "C6's half period %u", R32_TMR1_CNT_END);
  double ms = drainSound() / 16000.0;
  CHECK(fabs(ms - 1250) < 3, "lasted %.1f ms, want 1250", ms);
  T.play("T120 A#6 Bb6 R:2 T60 B6");  // 500 + 500 + 1000 rest, then a beat at 60: 1000
  uint32_t h1 = R32_TMR1_CNT_END;
  ms = drainSound() / 16000.0;
  CHECK(h1 == 8000000 / 1865 || h1 == 4290, "A#6's half period %u", h1);
  CHECK(fabs(ms - 3000) < 3, "with a tempo change and a rest: %.1f ms, want 3000", ms);
  T.play("C6 X9 Q C6:x E9 G6");  // what it can't read is skipped: C6 and G6
  ms = drainSound() / 16000.0;
  CHECK(fabs(ms - 500) < 3, "unreadable parts skipped: %.1f ms, want 500", ms);
  T.play("");
  CHECK(!T.playing(), "an empty melody plays nothing");
  T.play("T1 C6");  // the speed clamps at 30: two seconds
  ms = drainSound() / 16000.0;
  CHECK(fabs(ms - 2000) < 3, "T1 clamps to 30: %.1f ms", ms);
}

KC_TEST(kcapi_tones_up_to_two_seconds) {
  boot();
  T.tone(1000, 1000);
  CHECK(T.playing(), "playing");
  double ms = drainSound() / 16000.0;
  CHECK(fabs(ms - 1000) < 3, "a 1 s tone lasted %.1f ms", ms);
  T.sweep(1000, 3000, 600);
  ms = drainSound() / 16000.0;
  CHECK(fabs(ms - 600) < 3, "a 600 ms sweep lasted %.1f ms", ms);
  T.noise(500, 9000);
  ms = drainSound() / 16000.0;
  CHECK(fabs(ms - 2000) < 3, "9 s asked: 2 s (%.1f ms)", ms);
  T.noteOn(1760);
  CHECK(sound::holding() && R32_TMR1_CNT_END == 8000000 / 1760, "noteOn(1760): %u", R32_TMR1_CNT_END);
  T.noteOff();
  CHECK(!sound::holding(), "noteOff");
}

KC_TEST(kcapi_a_round_through_the_adapter) {
  use(game("TEST GAME"));
  const GameDef& g = kc::def(0);
  CHECK((g.flags & GF_KC) && !(g.flags & (GF_TOOL | GF_SCORELESS)), "a GAME's flags %02x", g.flags);
  gVars[0] = 99;
  gVars[2] = 5;
  start(g);
  CHECK(gSetups == 1 && gVars[0] == 7 && gVars[2] == 0, "fresh: setup %d, vars %u %u", gSetups, gVars[0], gVars[2]);
  /* the loop's presses: the same answer however often a loop asks */
  static int asked[2];
  gLoop = [] {
    bool a = T.pressed(BTN_A), b = T.pressed(BTN_A);
    if (a) asked[0]++;
    if (a != b) asked[1]++;
    if (T.frames() == 20) gScore = 12;
    if (T.frames() == 30) T.win();
  };
  tap(g, BTN_A, 60, 40);
  CHECK(asked[0] == 1 && asked[1] == 0, "one press seen once (%d), both asks alike (%d)", asked[0], asked[1]);
  uint8_t r = run(g, 1000);
  CHECK(r == GAME_WIN, "win() ended the round: %u", r);
  CHECK(T.frames() == 31 && T.millis() == 31 * FRAME_MS, "frames %u millis %u", (unsigned)T.frames(), (unsigned)T.millis());
  CHECK(engine::score == 12, "the score reaches the engine: %u", engine::score);
  /* a new round starts fresh */
  gVars[0] = 1;
  g.reset();
  CHECK(gVars[0] == 7 && T.frames() == 0 && gSetups == 2, "the second round starts as the first");
  none();
}

KC_TEST(kcapi_a_quick_press_between_loops_is_not_lost) {
  use(game("TEST GAME"));
  const GameDef& g = kc::def(0);
  start(g);
  static int seen;
  seen = 0;
  gLoop = [] { seen += T.pressed(BTN_LEFT); };
  run(g, 100);
  script({{host::nowMs() + 3, host::nowMs() + 15, BTN_LEFT}});  // 12 ms down (over the 8 ms debounce), inside one loop
  run(g, 200);
  CHECK(seen == 1, "a 12 ms press seen %d times", seen);
  none();
}

KC_TEST(kcapi_save_and_record_go_with_the_game) {
  use(game("SAVER"));
  const GameDef& g = kc::def(0);
  start(g);
  uint8_t buf[100], out[100] = {};
  for (int i = 0; i < 100; i++) buf[i] = (uint8_t)(i * 7);
  CHECK(!T.loadBytes(out, 100), "nothing kept yet");
  T.saveBytes(buf, 100);
  CHECK(T.loadBytes(out, 100) && !memcmp(out, buf, 100), "kept and put back");
  CHECK(!T.loadBytes(out, 4), "another size is not what was kept");
  CHECK(kc::submitScore(30) && T.record() == 30, "a record: %u", T.record());
  CHECK(!kc::submitScore(20) && T.record() == 30, "a lower score isn't one");
  CHECK(T.loadBytes(out, 100) && !memcmp(out, buf, 100), "the save survives the record");
  /* another game: neither is its; each keeps its own (a log each) */
  use(game("OTHER"));
  CHECK(T.record() == 0 && !T.loadBytes(out, 100), "another game finds nothing");
  T.saveBytes(buf, 3);
  CHECK(kc::submitScore(9), "the other's record");
  use(game("SAVER"));
  CHECK(T.record() == 30 && T.loadBytes(out, 100) && !memcmp(out, buf, 100), "the first game's are still its own");
  T.saveBytes(buf, 10);
  T.forget();
  CHECK(!T.loadBytes(out, 10) && T.record() == 30, "forget() keeps the record");
  kc::clearRecords();
  CHECK(T.record() == 0, "clear scores clears it");
  use(game("OTHER"));
  CHECK(T.record() == 0 && T.loadBytes(out, 3), "and every game's, keeping the saves");
  none();
}

KC_TEST(kcapi_the_menu_lists_the_library) {
  boot();
  none();
  uint8_t games = engine::numGames(), tools = engine::numTools();
  use(game("MINE"));
  CHECK(engine::numGames() == games + 1 && engine::numTools() == tools, "a GAME: one more game, no more tools");
  CHECK(&engine::game(games) == &kc::def(0) && !strcmp(engine::gameName(games), "MINE"), "the last entry");
  CHECK(engine::saveSlot(games) == 47 && engine::gameOfSlot(47) == games, "its slot for the last game played");
  use(game("LAMP", KC_KIND_TOOL));
  CHECK(engine::numTools() == tools + 1 && engine::toolGame(tools) == games, "a TOOL: last in TOOLS");
  CHECK((kc::def(0).flags & (GF_TOOL | GF_SCORELESS)) == (GF_TOOL | GF_SCORELESS), "a TOOL's flags");
  use(game("RACE", KC_KIND_TWO));
  CHECK((kc::def(0).flags & GF_TWO) && kc::def(0).twoId == 29, "a GAME_FOR_TWO's flags and link id");
  /* refused: not shown */
  KcGame bad = game("MINE");
  bad.magic = 0;
  use(bad);
  CHECK(engine::numGames() == games, "no magic");
  bad = game("MINE");
  bad.api = KC_API_VERSION + 1;
  use(bad);
  CHECK(!kc::count(), "a newer API");
  bad = game("MINE");
  bad.kind = 7;
  use(bad);
  CHECK(!kc::count(), "an unknown kind");
  for (const char* n : {"", "lower", "SEVENTEEN LETTERS", "A-B"}) {
    use(game(n));
    CHECK(!kc::count(), "the name \"%s\"", n);
  }
  none();
  CHECK(engine::numGames() == games, "none");
}

/* Several game files: listed in the flash's order (GAMEs last before TOOLS, TOOLs last in TOOLS), each
   run by its menu index, each with its own record; one taken out takes its record with it, one taken
   out to be replaced (KEEP) keeps it; with every log in use, one whose game has gone is reused. */
KC_TEST(kcapi_several_games) {
  boot();
  none();
  uint8_t games = engine::numGames(), tools = engine::numTools();
  slot[0] = game("BETA");
  slot[1] = game("ALPHA");
  slot[2] = game("LAMP", KC_KIND_TOOL);
  slot[3] = game("GAMMA");
  kc::hostLib[0] = {0x62000, &slot[0], 0x1800};  // its space: to 0x64000
  kc::hostLib[1] = {0x50000, &slot[1], 0x400};
  kc::hostLib[2] = {0x6F000, &slot[2], 0x100};
  kc::hostLib[3] = {0x63000, &slot[3], 0x100};   // inside BETA's space: not a game of the library
  kc::hostGames = 4;
  CHECK(kc::count() == 3 && engine::numGames() == games + 3, "three games: %u", kc::count());
  CHECK(!strcmp(engine::gameName(games), "ALPHA") && !strcmp(engine::gameName(games + 1), "BETA") &&
            !strcmp(engine::gameName(games + 2), "LAMP"),
        "in the flash's order");
  CHECK(engine::numTools() == tools + 1 && engine::toolGame(tools) == games + 2, "the TOOL last in TOOLS");
  CHECK(engine::saveSlot(games) == 47 && engine::saveSlot(games + 1) == 46 && engine::gameOfSlot(46) == games + 1,
        "the menu's memory of each");
  CHECK(kc::used(0x63000, 4) && kc::used(0x50300, 0x100) && !kc::used(0x51000, 0x11000) && kc::used(0x51000, 0x11001),
        "the games' spaces");
  engine::selectGame(games + 1);
  CHECK(!strcmp(slot[0].name, "BETA") && kc::id() != 0 && kc::submitScore(40), "BETA's record");
  engine::selectGame(games);
  CHECK(kc::record() == 0 && kc::submitScore(7), "ALPHA's own");
  CHECK(kc::record(0) == 7 && kc::record(1) == 40 && kc::recordAt(0x62000) == 40, "each its own: %u %u", kc::record(0),
        kc::record(1));
  /* taken out: BETA keeping its record (a new version going in), then ALPHA with it */
  CHECK(kc::remove(0x62000, true) && kc::count() == 3, "BETA out: the space it held shows GAMMA, which lay inside it");
  kc::hostLib[kc::hostGames++] = {0x62000, &slot[0], 0x1800};  // its new version goes in
  CHECK(kc::recordAt(0x62000) == 40, "KEEP");
  CHECK(!kc::remove(0x51000, false), "no game there");
  CHECK(kc::remove(0x50000, false) && kc::recordAt(0x50000) == 0, "ALPHA's record gone with it");
  /* every log in use: one whose game is no longer in the library is reused */
  kc::hostGames = 0;
  static KcGame many[KC_LOGS + 1];
  static char names[KC_LOGS + 1][8];
  for (uint8_t i = 0; i < KC_LOGS + 1; i++) {
    snprintf(names[i], sizeof(names[i]), "G%u", i);
    many[i] = game(names[i]);
  }
  for (uint8_t i = 0; i < KC_LOGS; i++) {
    kc::hostLib[0] = {0x50000, &many[i], 0x100};
    kc::hostGames = 1;
    kc::select(0);
    CHECK(kc::submitScore((uint16_t)(i + 1)), "G%u's record", i);
  }
  kc::hostLib[0] = {0x50000, &many[KC_LOGS], 0x100};  // only the new one is installed now
  kc::select(0);
  CHECK(kc::submitScore(99) && kc::record() == 99, "a log reused");
  none();
}

/* An update that shrinks the stock games leaves the old copies of the last ones past the new end (DICE and
   LIFE twice in the menu). The scan erases a stock file whose record slot an earlier stock file has, and one
   with a retired slot (a game since taken out of the stock firmware), keeping the records; the owner's own game past them stays. */
KC_TEST(kcapi_stock_copies_left_behind_go) {
  boot();
  none();
  static KcStockGame st[5];
  static const char* const NAMES[5] = {"DICE", "LIFE", "DICE", "LIFE", "GONE"};
  static const uint8_t SLOTS[5] = {13, 14, 13, 14, 24};
  static const uint32_t AT[5] = {0x50000, 0x51000, 0x57000, 0x58000, 0x5A000};
  for (uint8_t i = 0; i < 5; i++) {
    st[i] = {};
    st[i].head = game(NAMES[i], KC_KIND_TOOL);
    st[i].head.format = 2;
    st[i].ext.slot = SLOTS[i];
    st[i].ext.item = 0xFF;
    kc::hostLib[i] = {AT[i], &st[i].head, 0x800};
  }
  slot[0] = game("BALL");
  kc::hostLib[5] = {0x59000, &slot[0], 0x100};  // the owner's, between the old copies
  kc::hostGames = 6;
  CHECK(save::submitScore(13, 50) && save::submitScore(14, 9), "DICE's and LIFE's records");
  CHECK(kc::count() == 3, "DICE, LIFE, BALL: %u", kc::count());
  CHECK(kc::addr(0) == 0x50000 && kc::addr(1) == 0x51000 && kc::addr(2) == 0x59000, "the image's copies and BALL");
  CHECK(kc::hostGames == 3, "the two old copies and GONE erased: %u left", kc::hostGames);
  CHECK(kc::recordAt(0x50000) == 50 && kc::recordAt(0x51000) == 9, "their records kept");
  CHECK(kc::seek(0x52000) == 0x59000 && !kc::used(0x57000, 0x2000) && !kc::used(0x5A000, 0x1000),
        "their places free for the next game");
  CHECK(kc::remove(0x50000, false) && kc::count() == 2 && kc::addr(0) == 0x51000, "DICE taken out: no old copy back");
  none();
}

/* The menu says an own game's record too (engine::recordOf), and LEAP's kept level goes with LEAP. */
KC_TEST(kcapi_records_in_the_menu_and_leaps_mark) {
  boot();
  none();
  static KcStockGame leap;
  leap = {};
  leap.head = game("LEAP");
  leap.head.format = 2;
  leap.ext.slot = 20;
  leap.ext.item = SAVE_MARK + MARK_LEAP;
  slot[0] = game("BALL");
  kc::hostLib[0] = {0x50000, &leap.head, 0x800};
  kc::hostLib[1] = {0x51000, &slot[0], 0x100};
  kc::hostGames = 2;
  kc::select(1);
  CHECK(kc::submitScore(77) && save::submitScore(20, 500), "a record each");
  engine::storeMark(MARK_LEAP, 2);
  uint8_t n = engine::numGames();
  CHECK(engine::recordOf((uint8_t)(n - 1)) == 77 && engine::recordOf((uint8_t)(n - 2)) == 500, "BALL %u, LEAP %u",
        engine::recordOf((uint8_t)(n - 1)), engine::recordOf((uint8_t)(n - 2)));
  for (uint8_t i = 0; i < n; i++) CHECK(engine::saveSlot(i) != MARK_LEAP, "game %u has LEAP's mark for its slot", i);
  CHECK(kc::remove(0x50000, true) && engine::loadMark(MARK_LEAP) == 2, "taken out, its things kept");
  kc::hostLib[1] = kc::hostLib[0];
  kc::hostLib[0] = {0x50000, &leap.head, 0x800};
  kc::hostGames = 2;
  kc::changed();
  CHECK(kc::remove(0x50000, false) && engine::loadMark(MARK_LEAP) == 0 && save::hiScore(20) == 0, "taken out for good");
  none();
}

/* The gear cannot take a game out (only the page does, over the link): with game files in the
   library the settings are the same four items, the third Right from SOUND is VERSION, and nothing held removes a game. */
KC_TEST(kcapi_the_gear_cannot_remove_a_game) {
  boot();
  slot[0] = game("ALPHA");
  slot[1] = game("BETA");
  kc::hostLib[0] = {0x50000, &slot[0], 0x100};
  kc::hostLib[1] = {0x52000, &slot[1], 0x100};
  kc::hostGames = 2;
  menu::begin();
  uint32_t erases = host::flashErases;
  script({{100, 160, BTN_LEFT}, {250, 310, BTN_A}, {450, 510, BTN_RIGHT}, {650, 710, BTN_RIGHT}, {850, 910, BTN_RIGHT},
          {1300, 1360, BTN_UP}, {2200, 5500, BTN_A}});
  menu::enter();
  uint8_t cards = menu::cards();
  menuUntil(1200);
  CHECK(gfx::get(6, 7) == BR_MAX && gfx::get(6, 6) == 0, "the third Right is VERSION, whatever the library holds");
  menuUntil(7000);
  CHECK(kc::count() == 2 && host::flashErases == erases, "nothing held on the gear takes a game out (%u games)", kc::count());
  CHECK(menu::cards() == cards, "the cards are as they were");
  none();
}

KC_TEST(kcapi_icons) {
  boot();
  KcGame g = game("ZAP");
  g.icon = "#..........#"
           "............"
           "............"
           "............"
           "............"
           "............"
           "............"
           "............"
           "............"
           "............"
           "....4..1....";
  use(g);
  uint16_t rows[MATRIX_H];
  const uint16_t* r = kc::icon(0, rows);
  CHECK(r[0] == ((1u << 0) | (1u << 11)) && r[10] == ((1u << 4) | (1u << 7)) && r[11] == 0, "packed: %04x %04x", r[0], r[10]);
  use(game("ZAP"));  // no icon: the Z, across the middle, rows 2..8
  r = kc::icon(0, rows);
  int bits = 0;
  for (int y = 0; y < 12; y++) {
    if (y < 2 || y > 8) CHECK(r[y] == 0, "row %d of the letter", y);
    for (int x = 0; x < 12; x++) bits += (r[y] >> x) & 1;
  }
  CHECK(bits > 8, "a letter (%d pixels)", bits);
  none();
}

#if KC_RADIO
KC_TEST(kcapi_two_players_trade_numbers) {
  use(game("RACE", KC_KIND_TWO));
  const GameDef& g = kc::def(0);
  start(g);
  static engine::TwoSession s;
  s = engine::TwoSession();
  static int32_t heard;
  static bool sawA, heldRight;
  heard = 0;
  sawA = heldRight = false;
  gLoop = [] {
    heard = T.received();
    sawA = sawA || T.pressed(BTN_A);
    heldRight = T.held(BTN_RIGHT);
    T.send(-123456);
  };
  /* the host: the guest's number in, its own out in the snapshot; the buttons the session's */
  s.isHost = true;
  s.guestInAny = true;
  int32_t theirs = 0x01020304;
  memcpy(s.guestIn, &theirs, 4);
  s.guestInLen = 4;
  s.pads[0] = {BTN_RIGHT, BTN_A};
  engine::twoCur = &s;
  CHECK(T.player() == 1, "the host is player 1");
  uint8_t r = g.frame();
  engine::twoCur = nullptr;
  int32_t out;
  memcpy(&out, s.out, 4);
  CHECK(r == GAME_ON && heard == theirs && out == -123456 && s.outLen == 4, "host: heard %d, sent %d (%u)", (int)heard,
        (int)out, s.outLen);
  CHECK(sawA && heldRight, "the session's buttons");
  /* the guest: the host's snapshot in, its number in its own bytes */
  s = engine::TwoSession();
  s.isHost = false;
  s.anyIn = true;
  memcpy(s.in, &theirs, 4);
  s.inLen = 4;
  engine::twoCur = &s;
  CHECK(T.player() == 2, "the guest is player 2");
  g.frame();
  engine::twoCur = nullptr;
  memcpy(&out, s.guestOut, 4);
  CHECK(heard == theirs && out == -123456 && s.guestOutLen == 4, "guest: heard %d, sent %d", (int)heard, (int)out);
  /* win() ends the match: loop() stops, the number still goes out */
  gLoop = [] { T.win(); };
  engine::twoCur = &s;
  CHECK(g.frame() == GAME_WIN, "win");
  int before = gLoops;
  s.guestOutLen = 0;
  CHECK(g.frame() == GAME_WIN && gLoops == before && s.guestOutLen == 4, "ended: no loop, still sending");
  T.saveBytes("x", 1);
  engine::twoCur = nullptr;
  uint8_t c;
  CHECK(!T.loadBytes(&c, 1), "no save in a session (the radio is on)");
  none();
}
#endif

#endif  // KC_API
