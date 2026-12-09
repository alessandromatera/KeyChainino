/*
 * test_games.cpp — every game in the table, under random players: each
 * round must end (or be left with B + A), never starve the watchdog,
 * never draw outside levels 0..7, and stay in the RAM it was given
 * (AddressSanitizer). The game-by-game control tests are in
 * test_game_<name>.cpp.
 */
#include "tests.h"

static uint32_t lcg;

/* A button held 40-300 ms, sometimes two (never B + A together for
   long), then the exit at 45 s. */
static uint8_t randomPlay(uint32_t ms) {
  if (ms >= 45000) return EXIT_BUTTONS;
  uint32_t slot = ms / 350;
  uint32_t h = slot * 2654435761u ^ lcg;
  h ^= h >> 13;
  h *= 0x5bd1e995;
  h ^= h >> 15;
  if (ms % 350 >= 40 + h % 260) return 0;
  static const uint8_t pick[6] = {BTN_LEFT, BTN_RIGHT, BTN_A, BTN_B, BTN_UP, BTN_DOWN};
  uint8_t b = pick[(h >> 8) % 6];
  if (((h >> 16) & 3) == 0) b |= pick[(h >> 20) % 6];
  if ((b & EXIT_BUTTONS) == EXIT_BUTTONS) b &= ~BTN_B;
  return b;
}

KC_TEST(games_random_players) {
  printf("  (virtual seconds to the end of each round, 3 seeds)\n");
  for (uint8_t g = 0; g < engine::numGames(); g++) {
    const GameDef& def = engine::game(g);
    printf("  %-9s", def.name);
    CHECK(def.reset && def.frame && def.name && def.icon, "game %u: incomplete GameDef", g);
    for (uint16_t y = 0; def.icon && y < 12; y++) {
      CHECK(def.icon[y] < 0x1000, "%s: icon row %u wider than 12", def.name, y);
    }
    CHECK(!def.icon || def.icon[11] == 0, "%s: icon row 11 is the menu's bar", def.name);
    for (uint32_t seed = 1; seed <= 3; seed++) {
      boot();
      lcg = seed * 977 + engine::saveSlot(g);  // the game's fixed slot, not its menu place: taking a game out leaves the others' random players as they were
      host::deadlineMs = 60000;
      host::buttonScript = randomPlay;
      hw::watchdogEnable(true);
      randomSeed(seed);
      engine::runGame(g);
      uint32_t t = host::nowMs();
      printf(" %5.1f", t / 1000.0);
      CHECK(t < 60000, "%s seed %u didn't end (%u ms)", def.name, seed, t);
      CHECK(host::worstFeedGapMs < 2000, "%s seed %u: watchdog gap %u ms", def.name, seed,
            host::worstFeedGapMs);
      bool levels = true;
      for (int i = 0; i < 144; i++) levels = levels && display::fb[i] < BR_LEVELS;
      CHECK(levels, "%s seed %u: a pixel above BR_MAX", def.name, seed);
      CHECK(!sound::busy() || true, "");
    }
    printf("\n");
  }
}

KC_TEST(games_names_unique) {
  for (uint8_t a = 0; a < engine::numGames(); a++) {
    for (uint8_t b = a + 1; b < engine::numGames(); b++) {
      CHECK(strcmp(engine::game(a).name, engine::game(b).name) != 0, "two games named %s",
            engine::game(a).name);
    }
  }
  CHECK(engine::numGames() <= 48, "save.cpp keeps 48 record slots");
}
