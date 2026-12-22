/*
 * registry.cpp — the installed games, in menu order. Each game's file
 * (src/games/game_*.cpp) holds its own name, icon, tunes and GameDef.
 *
 * Row order = menu order (no groups).
 * The GF_TOOL rows come last: the TOOLS card's carousel has its own order
 * (TOOLS below). Each row also names the game's record slot (save.cpp keeps
 * 48), fixed for the game: reorder freely, never reuse a slot. TENNIS FOR TWO
 * exists only with the radio; its link id is its own (GameDef::twoId), not
 * its slot.
 */
#include "engine.h"
#include "save.h"
#include "gfx.h"
#include "kcapi.h"

/* The stock games are game files of the library on the chip; the Pictures firmware has none. */
#if (!KC_STOCK_LIB || defined(KC_HOST)) && !KC_PICTURES
extern const GameDef GAME_BRICKS;
extern const GameDef GAME_SNAKE;
extern const GameDef GAME_BLOCKS;
extern const GameDef GAME_INVADERS;
extern const GameDef GAME_TENNIS;
extern const GameDef GAME_TOWER;
extern const GameDef GAME_FROG;
extern const GameDef GAME_FLAP;
extern const GameDef GAME_ECHO;
extern const GameDef GAME_WHACK;
extern const GameDef GAME_DICE;
extern const GameDef GAME_LIFE;
extern const GameDef GAME_MUNCHER;
extern const GameDef GAME_STEROIDS;
extern const GameDef GAME_PINBALL;
extern const GameDef GAME_LEAP;
extern const GameDef GAME_RALLY;
extern const GameDef GAME_ARENA;
extern const GameDef GAME_LANTERN;
extern const GameDef GAME_PALACE;
extern const GameDef GAME_MUSIC;
extern const GameDef GAME_DRAW;
extern const GameDef GAME_BADGE;
extern const GameDef GAME_CLOCK;
extern const GameDef GAME_TIMER;
extern const GameDef GAME_ALARM;
#if KC_RADIO
extern const GameDef GAME_TENNIS2;  // TENNIS FOR TWO: only with the radio (RADIO=1)
#endif
#endif  // stock games linked in

/* Each entry: the game and its record slot (save.h, SAVE_SCORE_SLOTS). The slot is fixed
   for the game whatever its place in the menu (2026-11-21): a game taken out leaves
   its slot empty, a new game takes a slot never used, so taking out and reordering never moves a record.
   The slots are the menu places the games had until then, so the records already stored stay with their game.
   Slots empty and never to be given again: save.h SAVE_SLOTS_RETIRED (8, 10, 11, 18, 19, 22, 24, 25, 26): a game
   taken out adds its slot there, and the library drops a stock game file left behind with one. */
#if (!KC_STOCK_LIB || defined(KC_HOST)) && !KC_PICTURES
struct Entry {
  const GameDef* def;
  uint8_t slot;
};
static const Entry GAMES[] PROGMEM = {
    {&GAME_BRICKS, 0},
    {&GAME_SNAKE, 1},
    {&GAME_BLOCKS, 2},
    {&GAME_INVADERS, 3},
    {&GAME_TENNIS, 4},
    {&GAME_TOWER, 5},
    {&GAME_FROG, 6},
    {&GAME_FLAP, 7},
    {&GAME_MUNCHER, 15},
    {&GAME_STEROIDS, 16},
    {&GAME_PINBALL, 17},
    {&GAME_ARENA, 23},
    {&GAME_ECHO, 9},
    {&GAME_WHACK, 12},
    {&GAME_LEAP, 20},
    {&GAME_RALLY, 21},
    {&GAME_LANTERN, 27},
    {&GAME_PALACE, 35},
#if KC_RADIO
    {&GAME_TENNIS2, 34},
#endif
    {&GAME_DICE, 13},
    {&GAME_LIFE, 14},
    {&GAME_MUSIC, 28},
    {&GAME_DRAW, 29},
    {&GAME_BADGE, 30},
    {&GAME_CLOCK, 31},
    {&GAME_TIMER, 32},
    {&GAME_ALARM, 33},
};

/* The TOOLS card's carousel, in its order (menu.h): each is a GF_TOOL
   entry of the table above, which keeps the record slots' order. */
static const GameDef* const TOOLS[] PROGMEM = {
    &GAME_CLOCK,
    &GAME_TIMER,
    &GAME_ALARM,
    &GAME_MUSIC,
    &GAME_DRAW,
    &GAME_BADGE,
    &GAME_DICE,
    &GAME_LIFE,
};
#define STOCK_LINKED 1
#define STOCK_GAMES (sizeof(GAMES) / sizeof(GAMES[0]))
#define STOCK_TOOLS (sizeof(TOOLS) / sizeof(TOOLS[0]))
#else  // the games are all in the library: nothing stock is linked in
#define STOCK_LINKED 0
#define STOCK_GAMES 0
#define STOCK_TOOLS 0
#endif

/* The library (KC_API=1 builds, kcapi.h): its game files are more entries, after the stock games, in
   the order they lie in the flash (so its GAMEs are the last main cards before TOOLS, its TOOLs the
   last in the TOOLS carousel). Their record slots here are only the menu's memory of the last game
   played (save::lastGame): the k-th's is 47 - k, the 11th and later share 37 (36 is LEAP's mark, save.h); their records and
   saves are kept with their ids. */
#define KC_SLOT_RECORD 47  // never a stock game's (save.h: SAVE_SCORE_SLOTS)
#define KC_SLOT_RECORDS 11
#if KC_API
static uint8_t kcCount() { return kc::count(); }
static uint8_t kcTools() { return kc::tools(); }
#else
static uint8_t kcCount() { return 0; }
static uint8_t kcTools() { return 0; }
#endif

namespace engine {

uint8_t numGames() { return (uint8_t)(STOCK_GAMES + kcCount()); }

uint8_t numTools() { return (uint8_t)(STOCK_TOOLS + kcTools()); }

uint8_t toolGame(uint8_t i) {
#if KC_API
  if (i >= STOCK_TOOLS && i - STOCK_TOOLS < kcTools()) return (uint8_t)(STOCK_GAMES + kc::tool((uint8_t)(i - STOCK_TOOLS)));
#endif
#if STOCK_LINKED
  const GameDef* t = (const GameDef*)pgm_read_ptr(&TOOLS[i < STOCK_TOOLS ? i : 0]);
  for (uint8_t g = 0; g < STOCK_GAMES; g++)
    if ((const GameDef*)pgm_read_ptr(&GAMES[g].def) == t) return g;
#endif
  return 0;
}

/* The library's k-th for menu index idx, or -1 for a stock game (or an index past the end). */
static int16_t kcOf(uint8_t idx) {
  return idx >= STOCK_GAMES && idx - STOCK_GAMES < kcCount() ? (int16_t)(idx - STOCK_GAMES) : -1;
}

const GameDef& game(uint8_t idx) {
#if KC_API
  int16_t k = kcOf(idx);
  if (k >= 0) return kc::def((uint8_t)k);
#endif
#if STOCK_LINKED
  return *(const GameDef*)pgm_read_ptr(&GAMES[idx < STOCK_GAMES ? idx : 0].def);
#elif KC_API
  return kc::def(0);  // (no game at all: nobody asks)
#else
  static const GameDef none = {};  // the Pictures firmware: no game at all, nobody asks
  return none;
#endif
}

#if KC_API
const char* gameName(uint8_t idx) {
  int16_t k = kcOf(idx);
  if (k >= 0) return kc::name((uint8_t)k);
  return (const char*)pgm_read_ptr(&game(idx).name);
}

const uint16_t* gameIcon(uint8_t idx, uint16_t rows[MATRIX_H]) {
  int16_t k = kcOf(idx);
  if (k >= 0) return kc::icon((uint8_t)k, rows);
  return (const uint16_t*)pgm_read_ptr(&game(idx).icon);
}

void selectGame(uint8_t idx) {
  int16_t k = kcOf(idx);
  if (k >= 0) kc::select((uint8_t)k);
}
#endif

uint16_t recordOf(uint8_t idx) {
#if KC_API
  int16_t k = kcOf(idx);
  if (k >= 0) return kc::record((uint8_t)k);  // a game file keeps its own (kcapi.h)
#endif
  return save::hiScore(saveSlot(idx));
}

uint8_t saveSlot(uint8_t idx) {
  int16_t k = kcOf(idx);
  (void)k;
#if KC_API
  if (k >= 0) {
    uint8_t s = kc::slot((uint8_t)k);  // a stock game file keeps its slot in the stock saves
    if (s != 0xFF) return s;
    return (uint8_t)(KC_SLOT_RECORD - (k < KC_SLOT_RECORDS ? k : KC_SLOT_RECORDS - 1));
  }
#endif
#if STOCK_LINKED
  return pgm_read_byte(&GAMES[idx < STOCK_GAMES ? idx : 0].slot);
#else
  return 0;
#endif
}

uint8_t gameOfSlot(uint8_t slot) {
  for (uint8_t g = 0; g < numGames(); g++)
    if (saveSlot(g) == slot) return g;
  return 0;
}

}  // namespace engine
