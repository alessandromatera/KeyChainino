/*
 * wrap.cpp — a stock game's file header (kcabi.h, KcGame format 2): compiled once per game by
 * tools/stock_games.py with the game's own name, GameDef and slot (stockgames/games.txt) as -D, linked
 * with the game's own object (game_*.cpp, as it stands) and the system's stubs (thunks.S). The system
 * runs the game through STOCK_DEF as it would a linked-in game; this only says where the file's parts are.
 */
#include "engine.h"
#include "kcabi.h"
#include "save.h"

extern const GameDef STOCK_DEF;
extern "C" const char kc_ld_base[], kc_ld_end[];
extern "C" const uint32_t kc_ld_data_load[];  // = kc_ld_end: a stock game has no starting values (kc_stock.ld.in)
extern "C" const uint32_t kc_ld_ram_load[];
extern "C" uint32_t kc_ld_ram_start[], kc_ld_ram_end[];  // its hot code (KC_RAM): in the file, run from the code area

static_assert(STOCK_SLOT < SAVE_SCORE_SLOTS && !((SAVE_SLOTS_RETIRED >> STOCK_SLOT) & 1),
              "a stock game's slot is its own, never a retired one (save.h): the library would drop the file");

static const char kName[] = STOCK_NAME;  // must be the GameDef's name (kc_game.py check compares them)

extern "C" __attribute__((section(".kc_game"), used)) const KcStockGame kc_game = {
    {KC_GAME_MAGIC, KC_API_VERSION, STOCK_KIND, 2, kc_ld_base, kc_ld_end, kName, nullptr, nullptr, nullptr, nullptr,
     nullptr, nullptr, nullptr, nullptr, kc_ld_data_load, nullptr, nullptr, nullptr, nullptr, nullptr},
    {&STOCK_DEF, STOCK_SLOT, KC_GF_STOCK, STOCK_STATE, STOCK_ITEM, {0, 0, 0}, kc_ld_ram_load, kc_ld_ram_start,
     kc_ld_ram_end}};
