/*
 * save.h — what we keep across power-downs: the last selected game and
 * the settings, the watchdog reset count, and one 16-bit high score per
 * game, in the CH592's DataFlash.
 *
 * Flash has no byte update like the 328P's EEPROM, so each change appends
 * a whole record (128 bytes) to a log of 16 x 256-byte pages; boot loads
 * the newest record whose checksum holds. A page is erased only when the
 * log comes round to it, so a power cut mid-write loses at most that one
 * change, never the record before it.
 *
 * A second log of the same kind, in the next 16 pages, keeps one game's
 * saved state (up to STATE_MAX bytes, tagged by the game that wrote it):
 * an adventure resumes where it was left. Games reach it through
 * engine::loadState() and engine::storeState().
 *
 * Then the items (2026-11-13): things the owner makes and keeps, each in
 * a numbered slot of up to ITEM_MAX bytes (DRAW's pictures, BADGE's text;
 * later whatever else needs a few bytes of its own). Every slot is its own
 * small log (2 pages, 4 records): a change writes one record for that slot
 * only, and a power cut mid-write loses at most that change. Games reach
 * them through engine::loadItem() and engine::storeItem().
 */
#ifndef KC_SAVE_H
#define KC_SAVE_H

#include "board.h"

namespace save {

/* The menu's settings. */
struct Settings {
  uint8_t volume;      // VOL_OFF, VOL_LOW, VOL_HIGH (sound.h)
  uint8_t unused;      // was the brightness setting (older records: 1..4); not read
  uint8_t sleep;       // index into the menu's sleep times
  uint8_t unused2;     // a switch no longer used; not read
};

void begin(uint8_t numGames);

const Settings& settings();  // the record as stored (a reference: read every pass of the loop)
void setSettings(const Settings& s);  // writes only if something changed
void clearScores();  // also the watchdog reset count
void clearScore(uint8_t slot);  // one game's record (a stock game taken out of the library)

/* How many times the watchdog has reset the board (a hang), saturating at
   255; kept in the settings' record, cleared with the scores. */
uint8_t watchdogResets();
void countWatchdogReset(uint32_t why = 0);
/* Why the last one (keep.h: where the program hung, or what faulted and
   where); 0 when it isn't known. Cleared with the scores. */
uint32_t watchdogWhy();

uint8_t lastGame();
void setLastGame(uint8_t idx);

/* One record a game, by its slot (engine::saveSlot: fixed for the game, not its menu place). */
#define SAVE_SCORE_SLOTS 48
/* The slots of games taken out of the stock firmware: empty, never given again (src/games/registry.cpp). A stock game
   file holding one is a copy an update left behind (src/kcapi.cpp, the library's scan), never a game to run: its
   calls into the system may be gone. 8, 10, 11, 18, 19, 22, 24, 25, 26. */
#define SAVE_SLOTS_RETIRED                                                                                    \
  ((1ull << 8) | (1ull << 10) | (1ull << 11) | (1ull << 18) | (1ull << 19) | (1ull << 22) | (1ull << 24) |   \
   (1ull << 25) | (1ull << 26))
uint16_t hiScore(uint8_t gameIdx);
bool submitScore(uint8_t gameIdx, uint16_t score);  // true = new record

/* Marks: a game's one small number, how far it got, in a slot no game has its record in (37..47 are the menu's
   memory of a library game: src/games/registry.cpp). Cleared with the scores. Games reach them through
   engine::loadMark() and storeMark(). A stock game's `item` (stockgames/games.txt), what goes when the game is
   taken out, is SAVE_MARK + the slot for a mark. */
#define MARK_LEAP 36  // LEAP: the level reached, from 0
#define SAVE_MARK 0x80

/* The record between this board and another, for a two-player game:
   matches won by each side. The last VERSUS_SLOTS pairs are kept (a tag
   names the other board and the game; 0 is none), the newest first; a
   change moves the pair to the front and drops the oldest. setVersus()
   writes only if the numbers changed. Cleared with the scores. */
#define VERSUS_SLOTS 3
bool versus(uint16_t tag, uint8_t& mine, uint8_t& theirs);  // true if this pair is kept
void setVersus(uint16_t tag, uint8_t mine, uint8_t theirs);

/* A game's saved state. loadState() is true when a state with this tag
   and length is stored (and copies it); storeState() writes only if it
   differs from what is stored; clearState() forgets it. */
#define STATE_MAX 112
bool loadState(uint16_t tag, void* buf, uint8_t len);
void storeState(uint16_t tag, const void* buf, uint8_t len);
void clearState(uint16_t tag);

/* Items. Each slot holds 0..ITEM_MAX bytes (0 = empty) and keeps them
   until it is written again: not cleared with the scores, kept through
   sleep, a cell change and a firmware upload. The slots, and the format
   each one's bytes are in (groups 7 and 8 send and fetch them):

   ITEM_PICTURE(0..7)  DRAW's pictures: PICTURE_BYTES = 72 bytes, the 144
                       pixels row by row from the top left (index y * 12
                       + x), two to a byte, the even index in the low
                       nibble; each the pixel's level 0..7 (BR_*, board.h;
                       8..15 read as BR_MAX).
   ITEM_BADGE          BADGE's text: 1..BADGE_MAX bytes of printable ASCII
                       (0x20..0x7E, and 0x7F for the font's heart), no
                       terminator.
   ITEM_TIME           the clock's and the alarm's settings (2026-11-13):
                       timers::Settings, 8 bytes, lowest byte first: alarm
                       on (0/1), alarm hour, alarm minute, flags (bit 0:
                       the time after the KC face; bit 1: the alarm Monday
                       to Friday only), the clock's trim (int16,
                       0.1 ppm), the TIMER card's last length (uint16, s).
   ITEM_PALACE         PALACE's progress (2026-11-21): 8 bytes, lowest byte
                       first: the format (1), the level reached (from 0),
                       the pips (3..6), 0, the deaths (uint16), the levels
                       whose big potion is drunk (uint16, bit per level).
                       Emptied when the last level is done.
   11..15              free (15 was the owner's slot's game until
                       2026-11-25: the library's games have logs of their
                       own, KC_LOGS below).

   loadItem() copies up to max bytes and returns the stored length (0 =
   empty); storeItem() writes only if the bytes differ from what is stored
   (len 0 empties the slot); the picture stays lit while it writes (flashctl.h). */
#define ITEMS 16
#define ITEM_MAX 116
#define ITEM_PICTURES 8
#define ITEM_PICTURE(n) ((uint8_t)(n))
#define ITEM_BADGE 8
#define ITEM_TIME 9
#define ITEM_PALACE 10
#define PICTURE_BYTES 72
#define BADGE_MAX 32
uint8_t loadItem(uint8_t id, void* buf, uint8_t max);
void storeItem(uint8_t id, const void* buf, uint8_t len);

#if KC_API
/* The library's games (kcapi.cpp; KC_API=1 builds, 2026-11-25): KC_LOGS logs after the items, in
   DataFlash the saves didn't use (hw.h, KC_LOG_PAGES), each like an item's (two pages, four
   records of up to ITEM_MAX bytes) but with no RAM index: a log's newest record is looked for
   where it is stored, as seldom as a round ends or a game saves. What a log holds is kcapi.cpp's
   (a game's id, its record and its save). No copy on the stack but the write's own record (the
   stack's floor): peekLog() is the newest record's bytes where they lie (4-aligned; null when the
   log is empty), storeLog() writes head then tail as its new bytes (only if they differ; 0 + 0
   bytes empties it; tail may lie in the log itself). */
#define KC_LOGS 24
const uint8_t* peekLog(uint8_t k, uint8_t& len);
void storeLog(uint8_t k, const void* head, uint8_t headLen, const void* tail, uint8_t tailLen);
#endif

}  // namespace save

#endif
