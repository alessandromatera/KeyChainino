/*
 * kcapi.h — the system's side of the KC API (studio/api/kc.h; the game file's format and the
 * table: kcabi.h). A build with KC_API=1 has it: the table, the calls behind it, and the library
 * (game files anywhere in KC_LIB_BASE..KC_LIB_END, each on a 4 KB boundary), which the menu shows
 * after the stock games (a TOOL in the TOOLS card), in the order they lie in the flash. In a build
 * without it, nothing here exists.
 *
 * A game file runs as a card through one of three GameDefs (by its kind), whose reset() and
 * frame() are the adapter here, for the game select() named: reset() puts the game's variables in
 * the pool as written in its file, then calls its setup(); frame() takes the loop's button events
 * once (so pressed() gives the same answer however often a loop asks), calls loop(), and returns
 * win / lose. Its tunes are text melodies (sound::melody), its record and its one save live in a
 * log of their own (save.h, KC_LOGS), tied to the game's id: its name. Another game finds neither;
 * a new version of the game (the same name) finds both.
 */
#ifndef KC_KCAPI_H
#define KC_KCAPI_H

#include "board.h"

#ifndef KC_API
#define KC_API 0
#endif
/* The stock games are game files of the library, not linked into the system (the chip build behind the
   bootloader; the host tests link them as before). */
#ifndef KC_STOCK_LIB
#define KC_STOCK_LIB 0
#endif

/* A variable the stock games reach at a fixed address (kcabi.h, KcShared): tools/boot_ld.py puts these sections
   in order after the pool and checks each one's offset. */
#if KC_STOCK_LIB && !defined(KC_HOST)
#define KC_SHARED(name) __attribute__((section(".bss.kc_shared." name), used, retain))
#else
#define KC_SHARED(name)
#endif

#if KC_API
#include "kcabi.h"

struct GameDef;

namespace kc {

/* The library, in the flash's order: how many valid game files (each header checked; cheap, no
   sum), and the k-th one's GameDef (by its kind: GF_KC, plus GF_SCORELESS | GF_TOOL for a TOOL,
   GF_TWO for two), name and menu icon (as the menu's packed rows, gfx::drawIconP: its ICON, or its
   name's first letter, drawn into rows). */
uint8_t count();
const GameDef& def(uint8_t k);
const char* name(uint8_t k);
const uint16_t* icon(uint8_t k, uint16_t rows[MATRIX_H]);
uint16_t record(uint8_t k);
uint8_t slot(uint8_t k);  // a stock game file's record slot in the stock saves, 0xFF for any other
uint32_t addr(uint8_t k);  // where the k-th game file lies (KC_LIB_END: no such)
/* The TOOLs among them (the TOOLS card's carousel): how many, and the i-th one's k. */
uint8_t tools();
uint8_t tool(uint8_t i);
/* The game the next round runs (engine::runGame): the k-th. */
void select(uint8_t k);

/* The selected game: */
void endTune(bool won);             // the end of a round (engine.cpp): its own tune, or the KC's cue
bool submitScore(uint16_t score);   // true: a new record (kept)
uint16_t record();
uint32_t id();                      // its records and save: the name's FNV-1a
uint8_t linkGame();                 // its link::Config::game for two players (0x80 | 7 bits of its id)

void clearRecords();  // the settings' "clear scores": every game's in the logs

/* The USB link's side (usblink.h, LIB), by flash address: the first game file at or after addr
   (KC_LIB_END: none), where its space ends (its end, to the next 4 KB), whether [addr, addr + len)
   meets any game file's space, and taking one out (its header's page erased first, then the rest;
   its record and save forgotten unless keep). */
uint32_t seek(uint32_t addr);
void changed();  // the library was written or erased: the starts are looked for again (seek)
uint32_t spaceEnd(uint32_t addr);
uint32_t lengthAt(uint32_t addr);  // its flash's bytes (end - base)
const char* nameAt(uint32_t addr);
uint8_t kindAt(uint32_t addr);
uint16_t recordAt(uint32_t addr);
bool used(uint32_t addr, uint32_t len);
/* Erase [addr, addr + len) of the library (addr a multiple of 256, in order): a whole 4 KB sector at a time where
   it can (one command for 16 pages), the 256-byte pages for the rest. The picture stays lit throughout (the
   flash's waits run the scan: display::service). A page that reads blank is NOT skipped: what an erased
   code-flash word reads varies, and only the saves' pattern is known. */
bool erase(uint32_t addr, uint32_t len);
bool remove(uint32_t addr, bool keep);

#ifdef KC_HOST
/* The host tests' library: game files of host pointers, each said to lie at an address of the
   library (at). Up to 8. */
struct HostGame {
  uint32_t at;
  const KcGame* game;
  uint32_t length;  // its flash's bytes (the chip reads end - base)
};
extern HostGame hostLib[8];
extern uint8_t hostGames;
#endif

}  // namespace kc
#endif
#endif
