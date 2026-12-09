/*
 * tennis_two.h — TENNIS FOR TWO's hooks for the two-player test firmware
 * (twotest/) and the host tests: a bot for this board's player, the
 * numbers of the match, and (host tests) a second board's state.
 * RADIO=1 builds only.
 */
#ifndef KC_TENNIS_TWO_H
#define KC_TENNIS_TWO_H

#include <stddef.h>
#include <stdint.h>

/* TENNIS FOR TWO's record slot in registry.cpp (fixed; its menu place is
   always the last entry, whatever the games before it). */
#define TENNIS2_SLOT 34
/* Its link game id is 0x40 + this (GameDef::twoId), so boards pair only for
   the same game. Fixed at what the slot was when the firmware first shipped
   it, whatever the menu does: a board with another card list still pairs,
   and the pair records (save.h, "versus") stay tagged the same. */
#define TENNIS2_LINK_ID 28

namespace tennis {

/* What this board shows of the match. */
struct TwoInfo {
  bool host;
  bool any;              // the guest: a snapshot has come
  uint8_t ballX, ballY;  // the host's coordinates (its paddle on row 11)
  uint8_t pad[2];        // left pixels: [0] the host's (row 11), [1] the guest's (row 0)
  uint8_t pts[2];        // [0] the host's, [1] the guest's
  uint8_t phase;         // 0 serve, 1 rally, 2 point, 3 over, 4 the coin, 5 the record (the session's start)
  uint8_t match;         // matches started in this session, mod 16
  uint8_t first;         // the coin: who serves the match's first point (0 the host, 1 the guest)
  uint8_t wins[2];       // the record: matches won between the two boards, ever ([0] the host's)
  uint8_t clock;         // frames in the phase (the coin, the record, after a match), saturating
  uint8_t rally;         // the host: returns in this rally
  uint16_t points;       // the host: points played in this session
  uint16_t matches;      // the host: matches finished in this session
};
void twoInfo(TwoInfo& i);

/* The bot: plays this board's player from what the board shows (both
   roles). twoBotButtons() is what it holds down after the last frame. */
void twoBot(bool on);
bool twoBotOn();
uint8_t twoBotButtons();

#ifdef KC_HOST
/* The host tests run two boards in one process: each its own state. */
size_t twoStateSize();
void twoUseState(void* s);  // nullptr: the board's own again
#endif

}  // namespace tennis

#endif
