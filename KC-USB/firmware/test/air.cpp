/*
 * air.cpp — radio_phy.h on a simulated air (air.h).
 */
#include "air.h"

#include <stdlib.h>
#include <string.h>

#include <vector>

#include "radio.h"

namespace air {

namespace {

struct Tx {
  Board* from;
  uint8_t pdu[RPHY_PDU_MAX];
  uint8_t len, channel, phy;
  uint32_t aa;
  uint64_t start, end;
  bool started, corrupt;
  std::vector<std::pair<Board*, uint32_t>> hearers;  // listening and ready at the start, with their rxSession
};

std::vector<Board*> boards;
std::vector<Tx> txs;  // scheduled or on air
Board* cur;
/* The board in use when no test chose one (a game test that starts the
   radio, TENNIS FOR TWO under the random players): alone in an air that
   doesn't move. */
Board nobody;
uint64_t t;
uint32_t rng = 1;
uint16_t lossPm;
std::vector<std::pair<uint64_t, uint64_t>> blackouts;
int8_t rssiTab[MAX_BOARDS][MAX_BOARDS];
uint32_t nCollisions, nDelivered;
uint32_t pairTab[MAX_BOARDS][MAX_BOARDS];
uint16_t txAirUs = TX_START_US, rxReadyUs = 20;  // setStartUps()
uint16_t txJitter, stampJitter;  // setJitter(): 0 = none (and no draw from rnd(), so older tests replay as they were)

uint32_t rnd(uint32_t m) {
  rng ^= rng << 13;
  rng ^= rng >> 17;
  rng ^= rng << 5;
  return m ? rng % m : 0;
}

void wake(Board* b, uint64_t at) {
  if (at < b->wakeAt) b->wakeAt = at;
}

void rxStart(Board* b, uint64_t readyAt) {
  b->state = RPHY_RX;
  b->rxSession++;
  b->rxReadyAt = readyAt;
}

void accountStop(Board* b) {
  if (b->state == RPHY_RX) b->rxOnUs += t - b->rxSince;
}

void cancelTx(Board* b) {
  for (size_t i = 0; i < txs.size(); i++) {
    if (txs[i].from == b) {
      txs.erase(txs.begin() + (long)i);
      i--;
    }
  }
}

bool blackedOut(uint64_t at) {
  for (auto& w : blackouts)
    if (at >= w.first && at < w.second) return true;
  return false;
}

void startTx(Tx& x) {
  x.started = true;
  for (Tx& o : txs) {  // another packet on air on this channel: both are lost
    if (&o != &x && o.started && o.channel == x.channel && o.end > x.start) {
      o.corrupt = x.corrupt = true;
      nCollisions++;
    }
  }
  for (Board* b : boards) {
    if (b == x.from || b->state != RPHY_RX || b->rxReadyAt > x.start) continue;
    if (b->channel != x.channel || b->aa != x.aa || b->phy != x.phy) continue;
    x.hearers.push_back({b, b->rxSession});
  }
}

void endTx(Tx x) {  // a copy: the vector entry is gone
  Board* a = x.from;
  a->txDone = true;
  a->txDoneAt = x.end + (stampJitter ? rnd(stampJitter + 1u) : 0);
  a->stats.sent++;
  a->txOnUs += x.end - (x.start - txAirUs);
  if (a->state == RPHY_TX) {
    if (a->afterTx) {  // listening once the main loop gets to it (rphy_service)
      a->rxSince = x.end;
      a->channel = x.channel;
      a->aa = x.aa;
      a->phy = x.phy;
      a->state = RPHY_RX;
      a->rxSession++;
      a->rxReadyAt = NEVER;
      a->pend = 2;
    } else {
      a->state = RPHY_IDLE;
    }
  }
  wake(a, a->txDoneAt);
  if (x.corrupt || blackedOut(x.start)) return;
  for (auto& h : x.hearers) {
    Board* b = h.first;
    if (b->state != RPHY_RX || b->rxSession != h.second) continue;  // stopped or moved meanwhile
    if (lossPm && rnd(1000) < lossPm) {
      b->stats.crcBad++;
      continue;
    }
    if (rssiTab[a->index][b->index] < SENSITIVITY_DBM) {  // under the radio's floor: nothing heard
      b->stats.crcBad++;
      continue;
    }
    if (b->filter) {  // radio_phy.cpp's isKc(): manufacturer data first, the company, "KC"
      const uint8_t* f = x.pdu;
      bool kc = (f[0] & 0x0F) == 0x02 && x.len >= 14 && f[9] == 0xFF && f[10] == (uint8_t)b->filter &&
                f[11] == (uint8_t)(b->filter >> 8) && f[12] == 'K' && f[13] == 'C';
      if (!kc) {
        b->stats.filtered++;
        rxStart(b, NEVER);  // the listen ended all the same
        b->pend = 1;
        wake(b, x.end);
        continue;
      }
    }
    uint8_t next = (uint8_t)((b->head + 1) % RPHY_RING);
    if (next == b->tail) {
      b->stats.overflow++;
    } else {
      rphy_frame& f = b->ring[b->head];
      memcpy(f.pdu, x.pdu, x.len);
      f.len = x.len;
      f.rssi = (int8_t)(rssiTab[a->index][b->index] + (int)rnd(5) - 2);
      f.channel = x.channel;
      b->ringAt[b->head] = x.end + (stampJitter ? rnd(stampJitter + 1u) : 0);  // the interrupt's timestamp
      b->head = next;
      uint8_t waiting = (uint8_t)((b->head + RPHY_RING - b->tail) % RPHY_RING);
      if (waiting > b->ringMost) b->ringMost = waiting;
      b->stats.frames++;
      nDelivered++;
      pairTab[a->index][b->index]++;
    }
    rxStart(b, NEVER);  // deaf until its main loop listens again (rphy_service)
    b->pend = 1;
    wake(b, x.end + stampJitter);
  }
}

}  // namespace

void reset(uint32_t seed) {
  for (Board* b : boards) delete b;
  boards.clear();
  txs.clear();
  blackouts.clear();
  cur = nullptr;
  nobody = Board();
  t = 0;
  rng = seed ? seed : 1;
  lossPm = 0;
  txJitter = stampJitter = 0;
  txAirUs = TX_START_US;
  rxReadyUs = 20;
  nCollisions = nDelivered = 0;
  memset(pairTab, 0, sizeof(pairTab));
  memset(rssiTab, -40, sizeof(rssiTab));  // held together (measured: -38..-45 at 5 cm)
}

Board* add(uint32_t macSeed) {
  if (boards.size() >= MAX_BOARDS) abort();
  Board* b = new Board();
  uint32_t h = macSeed * 2654435761u + 12345;
  for (int i = 0; i < 6; i++) {
    h ^= h << 13;
    h ^= h >> 17;
    h ^= h << 5;
    b->mac[i] = (uint8_t)h;
  }
  b->index = (int)boards.size();
  boards.push_back(b);
  return b;
}

void use(Board* b) { cur = b; }
Board* current() { return cur ? cur : &nobody; }
uint64_t now() { return t; }

uint64_t nextEvent() {
  uint64_t n = NEVER;
  for (Tx& x : txs) {
    uint64_t e = x.started ? x.end : x.start;
    if (e < n) n = e;
  }
  return n;
}

void advanceTo(uint64_t to) {
  for (;;) {
    size_t best = txs.size();
    uint64_t bt = NEVER;
    for (size_t i = 0; i < txs.size(); i++) {
      uint64_t e = txs[i].started ? txs[i].end : txs[i].start;
      if (e < bt) {
        bt = e;
        best = i;
      }
    }
    if (best == txs.size() || bt > to) break;
    t = bt;
    if (!txs[best].started) {
      startTx(txs[best]);
    } else {
      Tx x = txs[best];
      txs.erase(txs.begin() + (long)best);
      endTx(x);
    }
  }
  if (to > t) t = to;
}

void setRssi(Board* a, Board* b, int8_t dBm) {
  rssiTab[a->index][b->index] = dBm;
  rssiTab[b->index][a->index] = dBm;
}
void setLoss(uint16_t perMille) { lossPm = perMille; }
void setJitter(uint16_t txStartUs, uint16_t stampUs) {
  txJitter = txStartUs;
  stampJitter = stampUs;
}
void setStartUps(uint16_t txAir, uint16_t rxReady) {
  txAirUs = txAir;
  rxReadyUs = rxReady;
}
void blackout(uint64_t from, uint64_t to) { blackouts.push_back({from, to}); }
uint32_t collisions() { return nCollisions; }
uint32_t delivered() { return nDelivered; }
uint32_t deliveredBetween(Board* a, Board* b) { return pairTab[a->index][b->index]; }

}  // namespace air

/* ---------------------------------------------------------------- *
 *  radio_phy.h for the board in use                                  *
 * ---------------------------------------------------------------- */

using air::Board;

extern "C" {

int rphy_on(uint8_t txPower) {
  (void)txPower;
  Board* b = air::current();
  b->state = RPHY_IDLE;
  b->head = b->tail = 0;
  b->txDone = false;
  return 1;
}

void rphy_off(void) {
  Board* b = air::current();
  if (b->state == RPHY_OFF) return;
  air::accountStop(b);
  air::cancelTx(b);
  b->state = RPHY_OFF;
  b->pend = 0;
  b->rxSession++;
}

uint8_t rphy_state(void) { return air::current()->state; }

void rphy_tx(const uint8_t* pdu, uint8_t len, uint8_t channel, uint32_t aa, uint8_t phy, int listenAfter) {
  Board* b = air::current();
  if (b->state == RPHY_OFF) return;
  air::accountStop(b);
  air::cancelTx(b);
  b->state = RPHY_TX;
  b->pend = 0;
  b->rxSession++;
  b->afterTx = listenAfter != 0;
  b->sends++;
  if (channel < 40) b->chanSends[channel]++;
  memcpy(b->lastPdu, pdu, len);
  b->lastLen = len;
  air::Tx x;
  x.from = b;
  memcpy(x.pdu, pdu, len);
  x.len = len;
  x.channel = channel;
  x.phy = phy;
  x.aa = aa;
  x.start = air::t + air::txAirUs;
  if (air::txJitter) x.start = x.start - air::txJitter / 2 + air::rnd(air::txJitter + 1u);
  x.end = x.start + radio::airUs(len, phy);
  x.started = x.corrupt = false;
  air::txs.push_back(x);
}

void rphy_rx(uint8_t channel, uint32_t aa, uint8_t phy) {
  Board* b = air::current();
  if (b->state == RPHY_OFF) return;
  air::accountStop(b);
  air::cancelTx(b);
  b->channel = channel;
  b->aa = aa;
  b->phy = phy;
  b->afterTx = false;
  b->pend = 0;
  b->rxSince = air::t;
  air::rxStart(b, air::t + air::rxReadyUs);
}

void rphy_stop(void) {
  Board* b = air::current();
  if (b->state == RPHY_OFF) return;
  air::accountStop(b);
  air::cancelTx(b);
  b->state = RPHY_IDLE;
  b->afterTx = false;
  b->pend = 0;
  b->rxSession++;
}

void rphy_service(void) {
  Board* b = air::current();
  uint8_t p = b->pend;
  b->pend = 0;
  if (b->state != RPHY_RX || !p) return;
  air::rxStart(b, air::t + (p == 2 ? air::TURN_US : air::RESTART_US));
}

void rphy_setFilter(uint16_t companyId) { air::current()->filter = companyId; }
uint16_t rphy_txStartUs(void) { return air::TX_START_US; }
uint16_t rphy_onUs(void) { return 0; }
void rphy_regNs(uint16_t* ll, uint16_t* rf) {
  *ll = 0;
  *rf = 0;
}

int rphy_txDone(uint32_t* ageUs) {
  Board* b = air::current();
  if (!b->txDone) return 0;
  b->txDone = false;
  if (ageUs) *ageUs = (uint32_t)(air::t - b->txDoneAt);
  return 1;
}

int rphy_take(rphy_frame* f) {
  Board* b = air::current();
  if (b->tail == b->head) return 0;
  *f = b->ring[b->tail];
  f->ageUs = (uint32_t)(air::t - b->ringAt[b->tail]);
  b->tail = (uint8_t)((b->tail + 1) % RPHY_RING);
  return 1;
}

void rphy_mac(uint8_t out[6]) { memcpy(out, air::current()->mac, 6); }

uint32_t rphy_nowUs(void) {
  Board* b = air::current();
  int64_t skew = (int64_t)air::t * b->skewPpm / 1000000;
  return (uint32_t)((int64_t)air::t + skew + b->offsetUs);
}

const rphy_stats* rphy_getStats(void) { return &air::current()->stats; }
void rphy_clearStats(void) { air::current()->stats = rphy_stats(); }

}  // extern "C"
