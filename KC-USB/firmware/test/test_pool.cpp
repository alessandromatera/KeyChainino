/*
 * test_pool.cpp — the game pool (engine.h, "The game pool"): every game's
 * layout fits it (its size is the KC API's, kcabi.h: a game file's RAM
 * plus the system's state for it, so it may be larger); the engine
 * zeroes it for another card and keeps it for the same one; an effect
 * playing from it stops before it is zeroed.
 *
 * KC_POOL_AUDIT=1 build/host_tests pool_audit prints, for each game, the
 * bytes of its pool that one round leaves behind for the next (a relaunch
 * with no other card between): what a game carries from round to round.
 * tools/pool_fields.sh names them.
 */
#include <algorithm>
#include <vector>

#include "kcabi.h"
#include "sound.h"
#include "tests.h"

typedef engine::PoolUse::Entry Use;
static std::vector<Use> uses() {
  return std::vector<Use>(engine::PoolUse::entries(), engine::PoolUse::entries() + engine::PoolUse::count());
}

KC_TEST(pool_fits_every_game) {
  unsigned most = 0;
  const char* who = "";
  for (const Use& u : uses()) {
    if (u.bytes > most) most = u.bytes, who = u.file;
  }
  CHECK(uses().size() >= 25, "every game declares its pool (%zu layouts)", uses().size());
  CHECK(most <= POOL_BYTES, "the largest layout fits (%u, %s)", most, who);
  CHECK(POOL_BYTES == KC_POOL_BYTES, "the pool is the KC API's (%u, kcabi.h %u)", POOL_BYTES, (unsigned)KC_POOL_BYTES);
  (void)who;
  if (getenv("KC_POOL_AUDIT")) {
    std::vector<Use> v = uses();
    std::sort(v.begin(), v.end(), [](const Use& a, const Use& b) { return a.bytes > b.bytes; });
    for (const Use& u : v) printf("  %5u  %s %s\n", u.bytes, u.file, u.type);
  }
}

KC_TEST(pool_zeroed_for_another_card_kept_for_the_same) {
  const GameDef& a = gameNamed("SNAKE");
  const GameDef& b = gameNamed("BRICKS");
  boot();
  engine::claimPool(a);
  memset(engine::pool, 0x5A, POOL_BYTES);
  engine::claimPool(a);
  CHECK(engine::pool[0] == 0x5A && engine::pool[POOL_BYTES - 1] == 0x5A, "the same card keeps its variables");
  engine::claimPool(b);
  bool zero = true;
  for (int i = 0; i < POOL_BYTES; i++) zero = zero && engine::pool[i] == 0;
  CHECK(zero, "another card finds the pool zeroed");
  memset(engine::pool, 0x33, POOL_BYTES);
  engine::dropPool();
  engine::claimPool(b);
  CHECK(engine::pool[0] == 0, "after dropPool() even the same card finds it zeroed");
}

static const Sfx FLASH_FX[] PROGMEM = {{1000, 1000, 200, SFX_TONE}, {0, 0, 0, 0}};

KC_TEST(pool_effect_from_it_stops_before_it_is_zeroed) {
  boot();
  sound::setVolume(VOL_HIGH);
  engine::claimPool(gameNamed("LIFE"));  // nobody's -> LIFE: zeroed
  Sfx* fx = reinterpret_cast<Sfx*>(engine::pool + 64);  // as LIFE's and TOWER's own effects
  fx[0] = {2000, 2000, 200, SFX_TONE};
  fx[1] = {0, 0, 0, 0};
  sound::sfx(fx);
  CHECK(sound::busy(), "an effect from the pool plays");
  engine::claimPool(gameNamed("LIFE"));
  CHECK(sound::busy(), "the same card: it plays on");
  engine::claimPool(gameNamed("TOWER"));
  CHECK(!sound::busy(), "another card: it stopped before the pool was zeroed");
  sound::sfx(FLASH_FX);
  engine::claimPool(gameNamed("LIFE"));
  CHECK(sound::busy(), "an effect from flash plays on over a claim");
  sound::stop();
}

/* What one round leaves for the next: play a round with random buttons,
   then reset() as a relaunch does (the pool kept), and compare with a
   fresh reset() (the pool zeroed) from the same random seed. */
KC_TEST(pool_audit) {
  if (!getenv("KC_POOL_AUDIT")) return;
  for (uint8_t gi = 0; gi < engine::numGames(); gi++) {
    const GameDef& g = engine::game(gi);
    if (g.flags & GF_TWO) continue;
    start(g, 7);
    uint32_t r = 12345 + gi;
    for (int k = 0; k < 400; k++) {
      r = r * 1103515245u + 12345u;
      thumb = (uint8_t)((r >> 16) & 0x3F);
      if ((r >> 24) % 3 == 0) thumb = 0;
      if (run(g, 60) != GAME_ON) {
        randomSeed(99);
        g.reset();
      }
    }
    thumb = 0;  // a relaunch: start() without the fresh board
    engine::score = 0;
    randomSeed(5);
    input::flush();
    gfx::clear();
    engine::onLeave = nullptr;
    engine::claimPool(g);
    g.reset();
    std::vector<uint8_t> kept(engine::pool, engine::pool + POOL_BYTES);
    start(g, 5);
    printf("  %-10s", g.name);
    int n = 0;
    for (int i = 0; i < POOL_BYTES; i++) {
      if (kept[i] == engine::pool[i]) continue;
      int j = i;
      while (j + 1 < POOL_BYTES && kept[j + 1] != engine::pool[j + 1]) j++;
      printf(" %d", i);
      if (j > i) printf("-%d", j);
      n += j - i + 1;
      i = j;
    }
    printf("  (%d bytes)\n", n);
  }
}
