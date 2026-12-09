/*
 * air.h — a simulated 2.4 GHz air for the host tests: radio_phy.h for
 * several boards in one process (test/air.cpp), so two or three
 * link::Cores can find each other, pair and play.
 *
 * Time is the air's own, in us, shared by all boards; each board's radio
 * clock (rphy_nowUs) runs from it with its own offset and skew (crystals
 * differ by tens of ppm). The rphy_* calls act on the board chosen with
 * use(): call use(b) before running that board's code.
 *
 * What it models, from the chip's behaviour as src/radio_phy.cpp drives it:
 *  - a send starts on air TX_START_US after rphy_tx (the PLL's settle)
 *    and lasts radio::airUs(); at its end the sender stops, or, with
 *    listenAfter, turns round to listen once its main loop calls
 *    rphy_service() (ready TURN_US after that), as radio_phy.cpp does;
 *  - a board hears a packet if it was listening, ready, on the same
 *    channel, access address and PHY for the whole packet; it then listens
 *    on once its main loop calls rphy_service() (ready RESTART_US later);
 *  - the filter (rphy_setFilter) drops what isn't a KC packet;
 *  - per-pair RSSI (+-2 dB of noise a packet), nothing under
 *    SENSITIVITY_DBM, a loss probability, and blackouts (nothing heard by
 *    anyone); two packets overlapping on a channel are both lost;
 *  - if asked (setJitter), a send's start-up varying round TX_START_US, and
 *    the interrupt's timestamps of a send's or a frame's end coming up to
 *    some us late (an interrupt waiting behind the scan's).
 *  - every radio event wakes that board's main loop (its interrupt ends
 *    a WFI): wakeAt.
 */
#ifndef KC_AIR_H
#define KC_AIR_H

#include <stdint.h>

#include "radio_phy.h"

namespace air {

constexpr uint32_t TX_START_US = 400;  // as measured-ish on the chip: the PLL's settle reads an RF register 202 times
constexpr uint32_t TURN_US = 40;       // rphy_service() to listening, after a send
constexpr uint32_t RESTART_US = 30;    // rphy_service() to listening again, after a frame
constexpr uint64_t NEVER = ~0ull;
constexpr int MAX_BOARDS = 16;          // a crowd of boards
constexpr int8_t SENSITIVITY_DBM = -95;  // the radio hears nothing weaker (datasheet: -95 dBm at 1M)

struct Board {
  uint8_t mac[6] = {};
  int32_t skewPpm = 0;     // its clock runs this many ppm fast
  uint32_t offsetUs = 0;   // and from this offset
  /* the phy */
  uint8_t state = RPHY_OFF;
  uint8_t channel = 0, phy = 0;
  uint32_t aa = 0;
  bool afterTx = false;
  uint8_t pend = 0;         // 1 listen again, 2 turn round: waits for rphy_service()
  uint16_t filter = 0;      // rphy_setFilter
  uint32_t rxSession = 0;   // changes whenever listening stops or restarts
  uint64_t rxReadyAt = 0;
  bool txDone = false;
  uint64_t txDoneAt = 0;
  rphy_frame ring[RPHY_RING];
  uint64_t ringAt[RPHY_RING] = {};
  uint8_t head = 0, tail = 0;
  uint8_t ringMost = 0;     // the most frames ever waiting in its ring at once (RPHY_RING - 1 at most)
  rphy_stats stats = {};
  /* bookkeeping for the tests */
  uint64_t wakeAt = NEVER;  // a radio event: its main loop should run
  uint64_t rxOnUs = 0, txOnUs = 0;  // radio time listening / sending
  uint64_t rxSince = 0;
  uint32_t sends = 0;
  uint32_t chanSends[40] = {};          // sends per channel
  uint8_t lastPdu[RPHY_PDU_MAX] = {};   // the last packet it sent
  uint8_t lastLen = 0;
  int index = 0;
};

/* A fresh air: time 0, no boards, no loss, RSSI -40 dBm between all. */
void reset(uint32_t seed = 1);
Board* add(uint32_t macSeed);
void use(Board* b);
Board* current();

uint64_t now();
uint64_t nextEvent();         // the time of the next packet start or end, or NEVER
void advanceTo(uint64_t t);   // move time on, packets starting and ending on the way

/* The channel between two boards (both directions). */
void setRssi(Board* a, Board* b, int8_t dBm);
void setLoss(uint16_t perMille);  // every packet, every receiver
/* A send's start-up spread over txStartUs round TX_START_US, and the end's timestamps 0..stampUs late. */
void setJitter(uint16_t txStartUs, uint16_t stampUs);
/* The radio's start-ups: a send on air txAirUs after rphy_tx (TX_START_US by default; rphy_txStartUs() still
   says TX_START_US, the call's own time, as on the chip), a listen ready rxReadyUs after rphy_rx (20). The
   boards, 2026-11-28 (tree, our radio driver): a send's first bit ~870 us after the call. */
void setStartUps(uint16_t txAirUs, uint16_t rxReadyUs);
void blackout(uint64_t from, uint64_t to);  // nothing is heard in [from, to)

uint32_t collisions();
uint32_t delivered();
uint32_t deliveredBetween(Board* from, Board* to);

}  // namespace air

#endif
