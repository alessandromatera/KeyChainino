/*
 * test_battery.cpp — the cell watched in play and the goodbye's warning
 * (battery.h; the BATTERY card and its load test are gone, 2026-11-15),
 * the watchdog's resets and their reason on the VERSION card.
 */
#include "keep.h"
#include "tests.h"

#include "battery.h"
#include "brand.h"
#include "text.h"

/* ------------------------------------------------------------------ *
 *  Watchdog resets, counted                                           *
 * ------------------------------------------------------------------ */

KC_TEST(watchdog_reset_count) {
  boot();
  CHECK(save::watchdogResets() == 0, "starts at 0");
  save::Settings s = save::settings();
  save::countWatchdogReset();
  save::countWatchdogReset();
  CHECK(save::watchdogResets() == 2, "two resets: %u", save::watchdogResets());
  save::begin(engine::numGames());  // a power cycle: the flash keeps it
  CHECK(save::watchdogResets() == 2, "kept in the flash: %u", save::watchdogResets());
  save::Settings s2 = save::settings();
  CHECK(!memcmp(&s, &s2, sizeof(s)), "settings untouched");

  /* Scores and settings stay when only the count changes, and clearing the
     scores clears the count. */
  save::submitScore(3, 77);
  save::countWatchdogReset();
  save::begin(engine::numGames());
  CHECK(save::hiScore(3) == 77 && save::watchdogResets() == 3, "score %u, resets %u", save::hiScore(3),
        save::watchdogResets());
  save::clearScores();
  save::begin(engine::numGames());
  CHECK(save::hiScore(3) == 0 && save::watchdogResets() == 0, "cleared: score %u, resets %u", save::hiScore(3),
        save::watchdogResets());

  /* Saturates at 255, and a reset loop then writes nothing more. */
  for (int i = 0; i < 300; i++) save::countWatchdogReset();
  CHECK(save::watchdogResets() == 255, "saturated: %u", save::watchdogResets());
  uint32_t w = host::flashWrites;
  save::countWatchdogReset();
  CHECK(save::watchdogResets() == 255 && host::flashWrites == w, "saturated: no more writes");
  save::begin(engine::numGames());
  CHECK(save::watchdogResets() == 255, "255 survives a reload: %u", save::watchdogResets());

  /* A record that never counted one reads 0 (older records had zero in that
     byte, and keep their CRC: SAVE_LAYOUT is unchanged). */
  boot();
  save::submitScore(1, 9);
  save::begin(engine::numGames());
  CHECK(save::watchdogResets() == 0 && save::hiScore(1) == 9, "no count in an older record");
}

/* The VERSION card (the last: three Downs) scrolls " RESETS n" only when n is above 0. */
static uint32_t cardTextMs(uint8_t resets) {
  boot();
  host::deadlineMs = 60000;
  for (uint8_t i = 0; i < resets; i++) save::countWatchdogReset();
  script({{100, 160, BTN_LEFT}, {250, 310, BTN_A}, {400, 460, BTN_RIGHT}, {700, 760, BTN_RIGHT},
          {1000, 1060, BTN_RIGHT}});
  menu::enter();
  uint32_t from = 0, to = 0;
  while (host::nowMs() < 40000 && !to) {
    input::poll();
    menu::tick();
    if (host::nowMs() > 2200 && text::active() && !from) from = host::nowMs();
    if (from && !text::active()) to = host::nowMs();
  }
  return to - from;
}

KC_TEST(cell_watched_in_play_and_the_goodbye_says_low) {
  /* battery::watch(): the supply read as the scan runs, twice a second,
     the lowest kept; under BATT_LOW_SEEN_MV the goodbye blinks an empty
     battery. No load test (nothing flashes), and never on USB. */
  boot();
  host::deadlineMs = 100000;
  host::restMv = 2950;
  host::loadedMv = 2600;
  uint32_t reads = host::supplyReads;
  battery::watchReset();
  gfx::fillAll(BR_MAX);
  display::flush();
  uint32_t t = host::nowMs();
  while (host::nowMs() < t + 5000) input::poll();
  CHECK(battery::lowestMv() == 2600 && !battery::sawLow(), "a good cell: lowest %u mV, not low", battery::lowestMv());
  CHECK(host::supplyReads == reads && host::badLoads == 0, "no load test taken (%u reads)", host::supplyReads - reads);
  CHECK(host::sleeps == 0, "and the board stays on");
  host::loadedMv = BATT_LOW_SEEN_MV - 30;
  t = host::nowMs();
  while (host::nowMs() < t + 5000) input::poll();
  CHECK(battery::sawLow() && battery::lowestMv() == BATT_LOW_SEEN_MV - 30, "a tired cell: lowest %u mV, low", battery::lowestMv());
  /* the goodbye: after the face has faded, the empty battery's outline */
  uint32_t g0 = host::nowMs();
  brand::goodbye();
  uint32_t low = host::nowMs() - g0;
  host::loadedMv = 2600;
  battery::watchReset();
  CHECK(!battery::sawLow() && battery::lowestMv() == 0, "the wake starts it again");
  g0 = host::nowMs();
  brand::goodbye();
  uint32_t plain = host::nowMs() - g0;
  CHECK(low >= plain + 650 && low <= plain + 750, "the low goodbye is 0.7 s longer: %u against %u ms", low, plain);
  /* on USB the LDO feeds the chip: nothing is read */
  scriptVbusFrom(0);
  battery::watchReset();
  t = host::nowMs();
  while (host::nowMs() < t + 3000) input::poll();
  CHECK(battery::lowestMv() == 0, "on USB: no reading (%u)", battery::lowestMv());
}

KC_TEST(reset_says_where_it_hung_or_what_faulted) {
  /* keep.h: the scan's note of the program counter is where a hang was;
     an exception's note wins; the 24 bits go into the save's record. */
  boot();
  CHECK(keep::takeWhy() == 0, "a power-up's leftovers say nothing");
  keep::notePc(0x0001A2B4);
  uint32_t why = keep::takeWhy();
  CHECK(keep::whyCause(why) == keep::WHY_HANG && !keep::whyInRam(why) && keep::whyAddress(why) == 0x1A2B4,
        "a hang in flash: %06x", why);
  CHECK(keep::takeWhy() == 0, "taken once");
  keep::notePc(0x20000124);
  keep::hostFault(5, 0x20001F00);
  why = keep::takeWhy();
  CHECK(keep::whyCause(why) == 5 && keep::whyInRam(why) && keep::whyAddress(why) == 0x1F00, "a fault in RAM: %06x", why);
  save::countWatchdogReset(why);
  save::begin(engine::numGames());
  CHECK(save::watchdogResets() == 1 && save::watchdogWhy() == why, "kept in the flash: %u, %06x", save::watchdogResets(),
        save::watchdogWhy());
  save::clearScores();
  CHECK(save::watchdogWhy() == 0, "cleared with the scores");
}

KC_TEST(watchdog_resets_on_the_version_card) {
  uint32_t none = cardTextMs(0), some = cardTextMs(3), many = cardTextMs(255);
  /* " RESETS 3" is nine more glyphs, about 2 s of scrolling; two more digits add 0.5 s. */
  CHECK(some > none + 1500, "3 resets: %u ms against %u without", some, none);
  CHECK(many > some + 300, "255 resets: %u ms against %u", many, some);
}
