/*
 * test_game_lantern.cpp — LANTERN: the start and walking with the view
 * following, the dark under a roof, the sword and what it opens, keys and
 * doors, lava and waking at the shrine, the map, and above all the saved
 * state: leaving and coming back, a new game, the end clearing it.
 * And the whole quest, start to end, by a bot that walks the real game
 * along the way the world's solver found (lantern_world.h, QUEST).
 */
#include <vector>

#include "tests.h"

namespace lantern {
struct State {
  uint8_t ver;
  uint8_t x, y, face;
  uint8_t hp, maxHp;
  uint8_t items, keys, shards, gems;
  uint8_t rx, ry;
  uint16_t deaths;
  uint32_t secs;
  uint8_t flags[16];
  uint8_t seen[18];
};
State& testState();
uint8_t testMode();
uint8_t testTile(int x, int y);
void testWarp(int x, int y);
int testEnemies();
int testEnemyHp(uint8_t kind);
void testSetEnemyHp(uint8_t kind, uint8_t hp);
int testCamX();
int testCamY();
bool testWalkable(int x, int y);
bool testEnemyPos(uint8_t kind, int* x, int* y);
}  // namespace lantern

using namespace lantern;

/* The world's own tables: where things are, and the solver's way through. */
#define LANTERN_TEST_DATA
namespace world {
#include "lantern_world.h"
}
using world::LStep;

enum { M_TITLE, M_PLAY, M_PIC, M_DEAD };

static const world::LObj& chest(int item) {
  for (const world::LObj& o : world::OBJS)
    if (o.kind == world::O_CHEST && o.arg == item) return o;
  CHECK(false, "no chest %d", item);
  return world::OBJS[0];
}
static const world::LScene& scene(const char* name) {
  for (const world::LScene& s : world::LSCENES)
    if (!strcmp(s.name, name)) return s;
  CHECK(false, "no scene %s", name);
  return world::LSCENES[0];
}
/* The first gate of this tile on the way through. */
static const LStep& firstGate(uint8_t tile) {
  for (const LStep& q : world::QUEST)
    if (q.op == 1 && world::LMAP[q.y * LW + q.x] == tile) return q;
  CHECK(false, "no gate of tile %d", tile);
  return world::QUEST[0];
}

/* ---- the whole quest ---- */
static const GameDef* Q;
static const int QW = LW, QH = LH;

static void closePics() {
  for (int k = 0; k < 4 && testMode() == M_PIC; k++) {
    run(*Q, 600);
    tap(*Q, BTN_A);
  }
}

/* One step along the shortest way to (tx, ty) (the last pixel may be
   something solid: a door, a boss); a slash when the step is refused.
   False when there is no way. */
static bool stepToward(int tx, int ty) {
  State& s = testState();
  s.hp = s.maxHp;  // the bot is no fighter
  closePics();
  static std::vector<uint8_t> path;  // the steps still to take, last first
  static int pathTo = -1, pathAt = -1;
  const int DX[4] = {0, 1, 0, -1}, DY[4] = {-1, 0, 1, 0};
  int start = s.y * QW + s.x, goal = ty * QW + tx;
  if (start == goal) return true;
  if (pathTo != goal || pathAt != start || path.empty()) {
    static std::vector<int8_t> from;
    from.assign(QW * QH, -1);
    std::vector<int> q;
    from[start] = 4;
    q.push_back(start);
    for (size_t h = 0; h < q.size() && from[goal] < 0; h++) {
      int c = q[h];
      for (int d = 0; d < 4; d++) {
        int x = c % QW + DX[d], y = c / QW + DY[d], n = y * QW + x;
        if (x < 0 || y < 0 || x >= QW || y >= QH || from[n] >= 0) continue;
        if (n != goal && !testWalkable(x, y)) continue;
        from[n] = (int8_t)d;
        q.push_back(n);
      }
    }
    if (from[goal] < 0) return false;
    path.clear();
    for (int c = goal; c != start; c -= DY[from[c]] * QW + DX[from[c]]) path.push_back((uint8_t)from[c]);
    pathTo = goal;
  }
  int d = path.back();
  static const uint8_t BTN[4] = {BTN_UP, BTN_RIGHT, BTN_DOWN, BTN_LEFT};
  int x0 = s.x, y0 = s.y;
  thumb = BTN[d];
  for (int k = 0; k < 8 && s.x == x0 && s.y == y0 && testMode() == M_PLAY; k++) run(*Q, 20);
  thumb = 0;
  run(*Q, 20);
  if (s.x == x0 + DX[d] && s.y == y0 + DY[d]) {
    path.pop_back();
    pathAt = s.y * QW + s.x;
  } else {
    pathAt = -1;  // refused, or thrown somewhere: look again
    if (s.x == x0 && s.y == y0 && testMode() == M_PLAY) tap(*Q, BTN_A, 40, 300);
  }
  return true;
}

static bool walkTo(int tx, int ty, const char* what) {
  State& s = testState();
  for (int k = 0; k < 20000; k++) {
    if (s.x == tx && s.y == ty) {
      closePics();
      return true;
    }
    if (!stepToward(tx, ty)) break;
  }
  CHECK(false, "the bot never reached %s at %d,%d (it is at %d,%d)", what, tx, ty, s.x, s.y);
  return false;
}

/* Go at a gate until the tile behind it opens. */
static void openAt(int gx, int gy, const char* what) {
  for (int k = 0; k < 20000 && !testWalkable(gx, gy); k++)
    if (!stepToward(gx, gy)) break;
  CHECK(testWalkable(gx, gy), "%s at %d,%d never opened", what, gx, gy);
}

static void slay(uint8_t kind, int sx, int sy) {
  State& s = testState();
  uint8_t before = s.shards;
  for (int k = 0; k < 20000 && s.shards == before && testMode() != M_PIC; k++) {
    int x = sx, y = sy;
    testEnemyPos(kind, &x, &y);
    if (!stepToward(x, y)) break;
  }
}

/* A new game, past the opening picture. */
static const GameDef& lt() {
  const GameDef& g = gameNamed("LANTERN");
  start(g);
  run(g, 600);
  tap(g, BTN_A);
  Q = &g;
  return g;
}

static int litPixels() {
  int n = 0;
  for (int i = 0; i < 144; i++) n += display::fb[i] != 0;
  return n;
}

KC_TEST(lantern_starts_and_walks) {
  const GameDef& g = gameNamed("LANTERN");
  start(g);
  run(g, 40);
  CHECK(testMode() == M_PIC, "a new game opens on the goal's picture");
  run(g, 600);
  tap(g, BTN_A);
  CHECK(testMode() == M_PLAY, "A closes it");
  State& s = testState();
  CHECK(s.hp == 3 && s.maxHp == 3 && !s.items, "three hearts, nothing carried");
  int x0 = s.x, y0 = s.y;
  CHECK(gfx::get((int8_t)(x0 - testCamX()), (int8_t)(y0 - testCamY())) == BR_MAX, "you are the brightest pixel");
  thumb = BTN_RIGHT;
  run(g, 1000);
  thumb = 0;
  run(g, 40);
  CHECK(s.x >= x0 + 7 && s.x <= x0 + 10 && s.y == y0, "a second of Right: %d pixels", s.x - x0);
  CHECK(testCamX() == s.x - 6, "the view follows");
  tap(g, BTN_A);
  CHECK(gfx::get((int8_t)(s.x + 1 - testCamX()), (int8_t)(s.y - testCamY())) != BR_BRIGHT,
        "no sword yet: A does nothing");
}

KC_TEST(lantern_dark_under_a_roof) {
  const GameDef& g = lt();
  const world::LScene& f = scene("the forest");  // the ground is dark (four lights): trees show the daylight
  testWarp(f.x, f.y);
  run(g, 100);
  int day = litPixels();
  const world::LScene& w = scene("the Warren");
  testWarp(w.x, w.y);
  run(g, 100);
  int cave = 0;
  for (int y = 0; y < 12; y++)
    for (int x = 0; x < 12; x++)
      if (gfx::get((int8_t)x, (int8_t)y) && (x - 6) * (x - 6) + (y - 6) * (y - 6) > 20) cave++;
  CHECK(day > 8, "daylight shows the forest (%d pixels)", day);
  CHECK(litPixels() > 6, "the candle shows the walls round you (%d pixels)", litPixels());
  CHECK(cave == 0, "and nothing farther (%d far pixels lit)", cave);
  testState().items |= 2;  // the lantern
  run(g, 100);
  int lamp = litPixels();
  testState().items = 0;
  run(g, 100);
  CHECK(lamp > litPixels(), "the lantern shows more than the candle");
}

KC_TEST(lantern_sword_and_brambles) {
  const GameDef& g = lt();
  State& s = testState();
  const world::LObj& c = chest(0);
  for (int k = 0; k < 2000 && testMode() == M_PLAY && !(s.x == c.x && s.y == c.y); k++) stepToward(c.x, c.y);
  CHECK(testMode() == M_PIC && (s.items & 1), "the chest gives the sword and shows it");
  run(g, 600);
  tap(g, BTN_A);
  CHECK(testMode() == M_PLAY, "and play goes on");
  const LStep& b = firstGate(world::T_BRAMBLE);
  CHECK(testTile(b.x, b.y) == world::T_BRAMBLE && !testWalkable(b.x, b.y), "brambles close the forest");
  openAt(b.x, b.y, "the brambles");
  CHECK(testTile(b.x, b.y) == world::T_GRASS, "the sword cuts them");
  /* into the forest: a walkable tile a few steps west of the gate (the gate is two tiles high; which of
     them the quest names follows the solver) */
  int fx = b.x - 3, fy = b.y;
  for (int dy : {0, 1, -1})
    if (testWalkable(b.x - 3, b.y + dy)) { fy = b.y + dy; break; }
  walkTo(fx, fy, "the forest");
}

KC_TEST(lantern_keys_and_doors) {
  const GameDef& g = lt();
  State& s = testState();
  const LStep& d = firstGate(world::T_DOOR);
  testWarp(d.a, d.b);
  thumb = d.y < d.b ? BTN_UP : d.y > d.b ? BTN_DOWN : d.x < d.a ? BTN_LEFT : BTN_RIGHT;
  run(g, 500);
  CHECK(s.x == d.a && s.y == d.b && testTile(d.x, d.y) == world::T_DOOR, "a door stops you without a key");
  s.keys = 1;
  run(g, 700);
  thumb = 0;
  CHECK(s.keys == 0 && testTile(d.x, d.y) == world::T_CAVE && !(s.x == d.a && s.y == d.b),
        "a key opens it for good");
}

KC_TEST(lantern_lava_and_waking) {
  const GameDef& g = lt();
  State& s = testState();
  uint8_t into = LAVA_DY < 0 ? BTN_UP : LAVA_DY > 0 ? BTN_DOWN : LAVA_DX < 0 ? BTN_LEFT : BTN_RIGHT;
  testWarp(LAVA_X, LAVA_Y);
  CHECK(testTile(LAVA_X + LAVA_DX, LAVA_Y + LAVA_DY) == world::T_LAVA, "lava beside you");
  tap(g, into, 60, 100);
  CHECK(s.hp == 2 && testTile(s.x, s.y) != world::T_LAVA, "lava burns and throws you back (hp %d)", s.hp);
  s.hp = 1;
  run(g, 1100);  // past the blink
  testWarp(LAVA_X, LAVA_Y);
  tap(g, into, 60, 100);
  CHECK(testMode() == M_DEAD, "the last heart: you fall");
  run(g, 1700);
  CHECK(testMode() == M_PLAY && s.x == s.rx && s.y == s.ry && s.hp == 3 && s.deaths == 1,
        "and wake at the shrine, whole");
}

KC_TEST(lantern_map_and_pips) {
  const GameDef& g = lt();
  thumb = BTN_B;
  run(g, 700);
  State& s = testState();
  int n = 0;
  for (int y = 0; y < 11; y++)
    for (int x = 0; x < 12; x++) n += gfx::get((int8_t)x, (int8_t)y) != 0;
  CHECK(n == 1, "B held: the map, one part seen so far (%d)", n);
  CHECK(gfx::get((int8_t)(s.x / LSECT), (int8_t)(s.y / LSECT)) != 0, "the one you are on");
  thumb = 0;
  run(g, 60);
  tap(g, BTN_B, 80, 60);
  CHECK(gfx::get(0, 0) == BR_BRIGHT && gfx::get(2, 0) == BR_BRIGHT && gfx::get(3, 0) == 0,
        "B tapped: three hearts on the top row");
}

KC_TEST(lantern_resumes) {
  const GameDef& g = lt();
  State& s = testState();
  thumb = BTN_LEFT;
  run(g, 1000);
  thumb = 0;
  run(g, 40);
  s.gems = 4;
  int x = s.x, y = s.y;
  CHECK(engine::onLeave != nullptr, "the game asks to be told when it's left");
  engine::onLeave();
  uint32_t w = host::flashWrites;
  engine::onLeave();
  CHECK(host::flashWrites == w, "nothing new: nothing written");

  save::begin(engine::numGames());  // the cell was changed
  memset(&s, 0, sizeof(s));
  g.reset();
  CHECK(testMode() == M_TITLE, "a kept game opens on the lantern");
  CHECK(s.x == x && s.y == y && s.gems == 4, "where you were (%d,%d), with what you had", s.x, s.y);
  run(g, 100);
  tap(g, BTN_A);
  CHECK(testMode() == M_PLAY, "A carries on");

  g.reset();
  thumb = BTN_B;
  run(g, 2200);
  thumb = 0;
  CHECK(testMode() == M_PIC && s.gems == 0 && s.x != x, "B held 2 s: a new game");
}

KC_TEST(lantern_the_end) {
  const GameDef& g = lt();
  State& s = testState();
  s.items = 0x0F;
  s.gems = 5;
  int hx = 0, hy = 0;
  for (const world::LSpawn& sp : world::SPAWNS)
    if (sp.kind == world::E_BOSS3) hx = sp.x, hy = sp.y;
  testWarp(hx - 2, hy + 1);  // beside the Heart
  run(g, 400);
  CHECK(testEnemyHp(8) == 9, "the Heart is there");
  testSetEnemyHp(8, 1);
  s.face = 1;
  uint8_t r = GAME_ON;
  for (int i = 0; i < 40 && testMode() == M_PLAY; i++) {  // strike wherever it stands
    s.hp = s.maxHp;
    r = tap(g, i % 4 == 0 ? BTN_RIGHT : i % 4 == 1 ? BTN_UP : i % 4 == 2 ? BTN_LEFT : BTN_DOWN, 40, 40);
    r = tap(g, BTN_A, 40, 300);
  }
  CHECK(testMode() == M_PIC, "the Heart is out: day breaks");
  run(g, 600);
  thumb = BTN_A;
  r = run(g, 100);
  thumb = 0;
  CHECK(r == GAME_WIN, "and the round is won");
  CHECK(engine::score >= 1000, "score %u", engine::score);
  g.reset();
  CHECK(testMode() == M_PIC, "the kept game is gone: the next one is new");
}

KC_TEST(lantern_state_log) {
  boot();
  uint8_t a[40], b[40];
  for (int i = 0; i < 40; i++) a[i] = (uint8_t)(i * 7);
  CHECK(!save::loadState(0x1234, b, 40), "blank flash: no state");
  for (int n = 0; n < 100; n++) {
    a[0] = (uint8_t)n;
    save::storeState(0x1234, a, 40);
  }
  save::submitScore(3, 77);
  save::begin(engine::numGames());
  CHECK(save::loadState(0x1234, b, 40) && memcmp(a, b, 40) == 0, "the newest of 100 states survives a reboot");
  CHECK(!save::loadState(0x1235, b, 40) && !save::loadState(0x1234, b, 39), "another tag or size is no state");
  CHECK(save::hiScore(3) == 77, "the records are untouched");
  save::clearState(0x1234);
  save::begin(engine::numGames());
  CHECK(!save::loadState(0x1234, b, 40), "cleared");
}

KC_TEST(lantern_the_whole_quest) {
  const GameDef& g = lt();
  State& s = testState();
  static const char* const OP[] = {"the thing", "the gate", "the boss"};
  uint8_t r = GAME_ON;
  int failed = failures;
  for (const LStep& q : world::QUEST) {
    closePics();
    if (failures != failed) break;  // lost: the rest would only repeat it
    if (q.op == 0) walkTo(q.x, q.y, OP[0]);
    else if (q.op == 1) openAt(q.x, q.y, OP[1]);
    else if (q.a != world::E_BOSS3) {
      uint8_t before = s.shards;
      slay(q.a, q.x, q.y);
      closePics();
      CHECK(s.shards != before, "the boss at %d,%d gave no shard", q.x, q.y);
    } else {
      CHECK(s.shards == 7 && s.keys == 0 && s.items == 15 && s.gems == N_GEMS && s.maxHp == 7,
            "before the Heart: everything found (shards %d, keys %d, items %d, gems %d, hearts %d)", s.shards,
            s.keys, s.items, s.gems, s.maxHp);
      for (int k = 0; k < 20000 && testMode() == M_PLAY; k++) {
        int x = q.x, y = q.y;
        testEnemyPos(world::E_BOSS3, &x, &y);
        if (!stepToward(x, y)) break;
      }
      CHECK(testMode() == M_PIC, "the Heart is out");
      run(g, 600);
      thumb = BTN_A;
      r = run(g, 100);
      thumb = 0;
    }
  }
  CHECK(r == GAME_WIN, "the quest is won");
  printf("  (the bot's quest, everything collected: %u s of play, score %u)\n", (unsigned)s.secs, engine::score);
}

KC_TEST(lantern_signs_point_and_sleep_keeps) {
  const GameDef& g = lt();
  State& s = testState();
  for (const world::LObj& o : world::OBJS) {
    if (o.kind != world::O_MURAL || o.arg != 1) continue;  // the sword's sign
    testWarp(o.x - 1, o.y);
    tap(g, BTN_RIGHT, 60, 300);
    CHECK(testMode() == M_PIC && !(s.items & 1), "a sign shows the sword, it doesn't give it");
    int top = 0, arrow = 0;
    for (int k = 0; k < 30; k++) {
      run(g, 20);
      for (int i = 0; i < 144; i++) {
        if (display::fb[i] == BR_MAX) arrow++;
        else if (display::fb[i] > top) top = display::fb[i];
      }
    }
    CHECK(top <= BR_MID, "drawn dim (top level %d)", top);
    CHECK(arrow > 0, "with a blinking arrow toward the chest");
  }
  /* left alone, the board sleeps and the place is kept */
  boot();
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    return ms > 1000 && ms < 1100 ? BTN_A : ms > 1500 && ms < 2600 ? BTN_LEFT
           : ms > 100000 && ms < 100500 ? BTN_LEFT | BTN_A  // the wake, later: in the pause
           : ms > 103000 && ms < 104500 ? BTN_B | BTN_A : 0;
  };
  host::deadlineMs = 150000;
  int8_t idx = gameIndex("LANTERN");
  engine::runGame((uint8_t)idx);
  CHECK(host::sleeps >= 1 && host::sleptMs > 30000, "an untouched LANTERN sleeps within 70 s (slept %u ms)", host::sleptMs);
  State kept;
  CHECK(save::loadState(0x4C41, &kept, sizeof(kept)) && kept.x < START_X, "and your place is saved (x %d)", kept.x);
}
