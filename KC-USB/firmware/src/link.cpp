/*
 * link.cpp — the two-player link (link.h): discovery, pairing, session.
 *
 * Everything runs from service(), in the main loop, on the radio's
 * events (a packet sent, a packet heard) and the radio's clock. Nothing
 * waits: a send returns once the radio has started (~0.1 ms).
 *
 * Discovery (SEARCH, CONFIRMED). In each period of ~100 ms (+0..20 ms) a
 * HELLO goes out on 37, 38 and 39 in turn, at a random moment of the
 * period, and the board listens on one of them (a different one each
 * period) all the time except while it sends. Until 2026-11-13 SEARCH was
 * also deaf for 50 ms of each period (placed at random, to save the
 * cell); that switched the radio's ~7 mA on and off ~9 times a second,
 * and on a coin cell the LEDs flashed with it while pairing (seen on the
 * boards). A HELLO says: the game, "I have confirmed", and whom this
 * board chose.
 *
 * Pairing. The candidate is the strongest KC of the same game heard in
 * the last 1.5 s, if it is at nearDbm or better and 6 dB clear of the
 * next one (a neighbour's KC across the table doesn't win by chance),
 * heard 3 times at least, and not in a search's first 0.5 s (every KC
 * near has been heard by then, so the first one heard doesn't win just
 * for that). Once picked it stays while it is the strongest, 3 dB clear,
 * and no more than 6 dB under the threshold; otherwise the rule starts
 * over (two KCs about as close: no candidate, "move closer"). Both screens show the pair's code. A on both:
 * each sends HELLOs naming the other, confirmed. The board with the
 * larger id is the host: when it has confirmed and hears the other's
 * confirmed HELLO naming it, it starts calling (JOINING).
 *
 * The call (JOINING). The host runs its frame clock and sends each frame
 * on an advertising channel (37, 38, 39 in turn, the advertising access
 * address, 1M) with the JOIN flag; the guest, listening there in
 * CONFIRMED, answers the first one it hears and moves to the session's
 * channels; the host moves when it hears the answer. If that answer is
 * lost, the guest hears nothing on the session's channels and goes back
 * to listening for the call after 10 frames, for as long as the host
 * calls (JOIN_TIMEOUT_US): a host that gave up searches again, and its
 * first HELLO (not confirmed) ends the guest's wait too (LOST), so both
 * boards end up searching (two boards waited "confirmed" for minutes while
 * the other searched, 2026-11-12).
 *
 * Session, every frame n (period P):
 *   host:  tick at tau(n) - 3 ms (the game computes and calls setOut),
 *          send at tau(n) with its lateness against the clock, then (from
 *          the radio's interrupt) listen until the answer or 2.5 ms
 *   guest: listen from 1.3 ms before the frame can start (tau(n),
 *          predicted from the last frame heard less the host's lateness,
 *          plus a send's start-up);
 *          on hearing it, answer 0.5 ms after the frame ended (the host
 *          has turned round by then, from its main loop) on the same
 *          channel, then tick. Nothing by the latest the frame could have
 *          ended: a missed frame, tick anyway.
 * The frame number travels as its low byte; everything worked out from
 * it (channel, ack) uses only that byte, so the two boards agree.
 */
#include "link.h"

#include <string.h>

namespace link {

/* Discovery */
#define SEARCH_PERIOD_US 100000  // a HELLO burst every 100 ms ...
#define SEARCH_JITTER_US 20000   // ... + up to 20 ms at random
#define FRESH_US 1500000         // a KC counts as near for 1.5 s after its last HELLO
                                 // its RSSI: the mean of its last RSSI_N HELLOs (Peer::hist)
#define LEAD_DB 6                // the candidate must be 6 dB clear of the next KC
#define KEEP_LEAD_DB 3           // and keeps its place while it is the strongest, 3 dB clear,
#define HYST_DB 6                // and no more than 6 dB under nearDbm
#define PICK_SETTLE_US 500000    // no candidate in a search's first 0.5 s: let every KC near be heard
#define PICK_MIN_HEARD 3         // a KC is a candidate after 3 HELLOs (the RSSI average settles)
#define CHOSEN_LOST_US 5000000   // CONFIRMED: the chosen one unheard for 5 s: back to SEARCH
#define HELLO_LEN 6              // game, flags, chosen (4)
#define HELLO_CONFIRMED 0x01

/* Session timing ("Timing"). A send takes radio::txStartUs()
   to start on air (measured; a few hundred us on the chip: the PLL's
   settle reads an RF register up to 202 times, radio_phy.cpp). The host turns round to listen
   from its main loop, which the radio's interrupt wakes. */
#define REPLY_DELAY_US 500  // the guest answers this long after the host's frame ended
#define REPLY_WAIT_US 3000  // the host listens this long after its frame for the answer
#define REPLY_LATE_US 1600  // the guest doesn't answer later than this after the frame (the host stops listening)
#define TICK_LEAD_US 3000   // the host's tick comes this long before its send
#define LATE_SKIP_US 2000   // a host this late for a frame skips it (the guest stopped listening)
#define GUEST_OPEN_US 1300   // the guest listens from this long before the frame can start (the send + its start-up) ...
#define GUEST_CLOSE_US 700   // ... until this long after the latest it can end (LATE_SKIP_US late, a full frame)
#define TX_STUCK_US 5000    // a send never reported: give it up
#define RESYNC_US 200       // a frame further off the prediction counts as a resync
#define JOIN_TIMEOUT_US 5000000
#define JOIN_FALLBACK 10    // guest: frames missed after its answer to the call before it listens for the call again
                            // (for JOIN_TIMEOUT_US at most, and not once the host searches again: then it ends)
#define BYE_FRAMES 3

/* DATA flags */
#define F_JOIN 0x01
#define F_BYE 0x02

/* PLAN_DATA's channels: BLE data channels clear of Wi-Fi 1, 6 and 11
   (2424, 2448, 2450, 2474, 2476, 2478 MHz). */
static const uint8_t HOP[] = {10, 21, 22, 34, 35, 36};
#define HOPS (sizeof(HOP) / sizeof(HOP[0]))

static inline bool reached(uint32_t now, uint32_t t) { return (int32_t)(now - t) >= 0; }

static inline uint32_t le32(const uint8_t* b) {
  return (uint32_t)b[0] | ((uint32_t)b[1] << 8) | ((uint32_t)b[2] << 16) | ((uint32_t)b[3] << 24);
}

uint32_t Core::rnd(uint32_t m) {
  seed ^= seed << 13;  // xorshift32
  seed ^= seed >> 17;
  seed ^= seed << 5;
  return m ? seed % m : 0;
}

/* ---------------------------------------------------------------- *
 *  Life                                                              *
 * ---------------------------------------------------------------- */

void Core::begin(const Config& c) {
  if (st != OFF && st != ENDED) end();
  if (st == LEAVING) finish(END_LOCAL);
  *this = Core();
  cfg = c;
  if (cfg.periodUs < 10000) cfg.periodUs = 10000;
  me = radio::myId();
  seed = me ^ 0x2545F491u;
  if (!seed) seed = 1;
  if (!radio::begin(cfg.txDbm)) return;  // stays OFF
  radio::filterOurs(true);
  st = SEARCH;
  searchSince = radio::nowUs();
  periodEnd = searchSince;  // the first period starts at the first service()
}

void Core::end() {
  if (st == SESSION) {
    st = LEAVING;
    byeLeft = BYE_FRAMES;
    return;
  }
  if (st == LEAVING) return;
  if (st != OFF && st != ENDED) {
    stopRadio(radio::nowUs());
    radio::end();
  }
  st = OFF;
}

void Core::finish(End why) {
  stopRadio(radio::nowUs());
  radio::end();
  st = ENDED;
  endWhy = why;
  txPending = windowOpen = inReply = replyPending = false;
  burstLeft = 0;
}

void Core::service() {
  if (st == OFF || st == ENDED) return;
  radio::service();  // listen again, turn round: what the radio's interrupt left to the loop
  uint32_t at;
  if (radio::sent(&at)) onSent(at);
  radio::Packet p;
  while (st != OFF && st != ENDED && radio::receive(p)) onPacket(p);
  if (st == OFF || st == ENDED) return;
  uint32_t now = radio::nowUs();
  if (st == SEARCH || st == CONFIRMED) discovery(now);
  else session(now);
}

/* ---------------------------------------------------------------- *
 *  Radio bookkeeping                                                 *
 * ---------------------------------------------------------------- */

void Core::listen(uint8_t ch, uint32_t aa, uint8_t phy, uint32_t now) {
  if (listening) s.rxUs += now - rxSince;
  radio::listen(ch, aa, phy);
  listening = true;
  rxSince = now;
}

void Core::stopRadio(uint32_t now) {
  if (listening) s.rxUs += now - rxSince;
  listening = false;
  radio::stop();
}

uint32_t Core::radioUs() const { return s.rxUs + s.txUs + (listening ? radio::nowUs() - rxSince : 0); }

void Core::clearStats() {
  s = Stats();
  if (listening) rxSince = radio::nowUs();  // what came before was counted (radioUs()) and is cleared
}

void Core::onSent(uint32_t at) {
  txPending = false;
  uint8_t kind = txKind;
  txKind = TX_NONE;
  bool inSession = st == JOINING || st == SESSION || st == LEAVING;
  if (kind == TX_HELLO) {
    if ((st == SEARCH || st == CONFIRMED) && burstLeft) burstLeft--;
  } else if (kind == TX_DATA && !inSession) {
    stopRadio(at);  // cancelled mid-send: the radio turned round to listen for nothing
  } else if (kind == TX_DATA && host) {
    /* The radio's interrupt has turned round to listen (listenAfter). */
    listening = true;
    rxSince = at;
    inReply = true;
    gotReply = false;
    replyUntil = at + REPLY_WAIT_US;
  }
}

void Core::sendHello() {
  uint8_t b[HELLO_LEN];
  bool conf = st == CONFIRMED;
  b[0] = cfg.game;
  b[1] = conf ? HELLO_CONFIRMED : 0;
  uint32_t c = conf ? chosen : 0;
  for (uint8_t i = 0; i < 4; i++) b[2 + i] = (uint8_t)(c >> (8 * i));
  uint8_t ch = (uint8_t)(radio::CH_ADV_FIRST + 3 - burstLeft);
  uint32_t now = radio::nowUs();
  if (listening) stopRadio(now);
  radio::send(radio::T_HELLO, b, HELLO_LEN, ch, radio::ADV_AA, radio::PHY_1M, false);
  txPending = true;
  txKind = TX_HELLO;
  txAt = now;
  s.hellosSent++;
  s.txUs += radio::txStartUs() + radio::airUs(16 + HELLO_LEN, radio::PHY_1M);
}

void Core::sendData(uint16_t frame, uint8_t ch, uint32_t aa, uint8_t phy, uint8_t flags, uint8_t late, bool listenAfter,
                    uint32_t now) {
  uint8_t b[radio::BODY_MAX];
  b[0] = (uint8_t)frame;
  b[1] = lastPeerFrame;
  b[2] = flags;
  b[3] = late;
  b[4] = (uint8_t)lastRssi;
  b[5] = (uint8_t)tag;
  b[6] = (uint8_t)(tag >> 8);
  memcpy(b + DATA_HEAD, out, outLen);
  if (listening) stopRadio(now);
  radio::send(radio::T_DATA, b, (uint8_t)(DATA_HEAD + outLen), ch, aa, phy, listenAfter);
  txPending = true;
  txKind = TX_DATA;
  txAt = now;
  s.txUs += radio::txStartUs() + radio::airUs((uint8_t)(16 + DATA_HEAD + outLen), phy);
}

uint8_t Core::channelOf(uint16_t frame) const {
  uint8_t b = (uint8_t)frame;  // both boards share only the low byte
  if (cfg.plan == PLAN_ADV) return (uint8_t)(radio::CH_ADV_FIRST + b % 3);
  return HOP[(b * hopStep + hopOffset) % HOPS];
}

uint32_t Core::aaOf() const { return sessionAa; }

/* ---------------------------------------------------------------- *
 *  Packets                                                           *
 * ---------------------------------------------------------------- */

Core::Peer* Core::find(uint32_t id) {
  for (Peer& q : peers)
    if (q.used && q.id == id) return &q;
  return nullptr;
}

const Core::Peer* Core::freshPeer(uint32_t id, uint32_t now) const {
  for (const Peer& q : peers)
    if (q.used && q.id == id && now - q.seenUs < FRESH_US) return &q;
  return nullptr;
}

void Core::onPacket(const radio::Packet& p) {
  if (p.type == radio::T_HELLO) {
    if ((st != SEARCH && st != CONFIRMED) || p.len < HELLO_LEN || p.from == me) return;
    s.hellosHeard++;
    Peer* q = find(p.from);
    if (!q) {  // a free slot, or the one heard longest ago
      q = &peers[0];
      for (Peer& r : peers) {
        if (!r.used) {
          q = &r;
          break;
        }
        if ((int32_t)(r.seenUs - q->seenUs) < 0) q = &r;
      }
      *q = Peer();
      q->used = true;
      q->id = p.from;
    }
    /* The mean of the last RSSI_N readings: one reading close to the
       threshold (on the boards: -50 dBm once at 1 m, where most read -55 to
       -61) doesn't make a candidate. */
    q->hist[q->heard % RSSI_N] = p.rssi;
    if (q->heard < 255) q->heard++;
    uint8_t k = q->heard < RSSI_N ? q->heard : RSSI_N;
    int16_t sum = 0;
    for (uint8_t i = 0; i < k; i++) sum = (int16_t)(sum + q->hist[i]);
    q->rssiQ4 = (int16_t)(sum * 16 / k);
    q->seenUs = p.atUs;
    q->game = p.body[0];
    q->flags = p.body[1];
    q->chosen = le32(p.body + 2);
    if (st == CONFIRMED && p.from == chosen) {
      chosenLostAt = p.atUs + CHOSEN_LOST_US;
      bool namesUs = q->game == cfg.game && (q->flags & HELLO_CONFIRMED) && q->chosen == me;
      if (host && namesUs) startJoining(radio::nowUs());
      if (fellBack && !namesUs) finish(END_LOST);  // the host has given the call up and searches again
    }
    return;
  }

  if (p.type != radio::T_DATA || p.len < DATA_HEAD || !chosen || p.from != chosen) return;
  if ((uint16_t)(p.body[5] | (p.body[6] << 8)) != tag) return;
  uint8_t fb = p.body[0], flags = p.body[2], late = p.body[3];
  if (host) {
    if ((st == JOINING || st == SESSION || st == LEAVING) && inReply && !gotReply && fb == (uint8_t)n) {
      gotReply = true;
      uint32_t rtt = p.atUs - txAt;
      s.rttSum += rtt;
      s.rttN++;
      if (rtt > s.rttMax) s.rttMax = rtt;
      s.heard++;
      s.rssiSum += p.rssi;
      s.rssi = lastRssi = p.rssi;
      s.peerRssi = (int8_t)p.body[4];
      ackIn = p.body[1];
      lastPeerFrame = fb;
      lastHeard = p.atUs;
      inLen = (uint8_t)(p.len - DATA_HEAD);
      memcpy(in, p.body + DATA_HEAD, inLen);
      inNew = true;
      inFrame = n;
      if (st == JOINING) st = SESSION;  // the guest is on the session's channels from the next frame
      if (flags & F_BYE) finish(END_PEER_LEFT);
    }
    return;
  }
  if (st == CONFIRMED && (flags & F_JOIN)) {
    joinAsGuest(p, fb);
  } else if (st == SESSION || st == LEAVING) {
    uint16_t nrx = (uint16_t)(n + (int8_t)(fb - (uint8_t)n));
    guestHeard(p, nrx, flags, late);
  }
}

/* ---------------------------------------------------------------- *
 *  Discovery and pairing                                             *
 * ---------------------------------------------------------------- */

void Core::discovery(uint32_t now) {
  if (st == CONFIRMED && fellBack && reached(now, fallbackUntil)) {
    finish(END_LOST);  // no call came again after ours was lost
    return;
  }
  if (st == CONFIRMED && reached(now, chosenLostAt)) {
    st = SEARCH;  // the chosen one went away
    chosen = 0;
  }
  if (txPending) {
    if (now - txAt > TX_STUCK_US) {
      txPending = false;
      burstLeft = 0;
    }
    return;
  }
  if (burstLeft) {
    sendHello();
    return;
  }
  if (reached(now, periodEnd)) {  // a new period: its burst placed at random
    uint32_t len = SEARCH_PERIOD_US + rnd(SEARCH_JITTER_US);
    periodEnd = now + len;
    burstAt = now + rnd(len);
    burstDone = false;
    rotate++;
    if (listening) stopRadio(now);  // on to the next channel
  }
  if (!burstDone && reached(now, burstAt)) {
    burstDone = true;
    burstLeft = 3;
    sendHello();
    return;
  }
  if (!listening) listen((uint8_t)(radio::CH_ADV_FIRST + rotate % 3), radio::ADV_AA, radio::PHY_1M, now);
  pick(now);
}

void Core::pick(uint32_t now) {
  if (st != SEARCH) return;
  const Peer *best = nullptr, *second = nullptr, *cur = nullptr;
  for (const Peer& q : peers) {
    if (!q.used || now - q.seenUs >= FRESH_US || q.game != cfg.game) continue;
    if (q.id == cand) cur = &q;
    if (!best || q.rssiQ4 > best->rssiQ4) {
      second = best;
      best = &q;
    } else if (!second || q.rssiQ4 > second->rssiQ4) {
      second = &q;
    }
  }
  auto db = [](const Peer* q) { return q->rssiQ4 / 16; };
  if (cur && cur == best && db(cur) >= cfg.nearDbm - HYST_DB && (!second || db(cur) - db(second) >= KEEP_LEAD_DB))
    return;
  if (best && best->heard >= PICK_MIN_HEARD && now - searchSince >= PICK_SETTLE_US && db(best) >= cfg.nearDbm &&
      (!second || db(best) - db(second) >= LEAD_DB))
    cand = best->id;
  else
    cand = 0;
}

bool Core::candidate(uint32_t& id, int8_t& rssi) const {
  uint32_t c = st == SEARCH ? cand : (st == OFF || st == ENDED ? 0 : chosen);
  if (!c) return false;
  for (const Peer& q : peers) {
    if (q.used && q.id == c) {
      id = c;
      rssi = (int8_t)(q.rssiQ4 / 16);
      return true;
    }
  }
  id = c;
  rssi = 0;
  return true;
}

uint8_t Core::code() const {
  uint32_t c = st == SEARCH ? cand : chosen;
  return c ? radio::pairCode(me, c) : 0;
}

void Core::confirm() {
  if (st != SEARCH || !cand) return;
  uint32_t now = radio::nowUs();
  chosen = cand;
  st = CONFIRMED;
  fellBack = false;
  host = me > chosen;
  tag = radio::pairTag(me, chosen);
  sessionAa = cfg.plan == PLAN_ADV ? radio::ADV_AA : radio::sessionAccessAddress(me, chosen);
  hopStep = (tag & 1) ? 1 : 5;  // both coprime with 6: every channel in turn
  hopOffset = (uint8_t)((tag >> 1) % HOPS);
  chosenLostAt = now + CHOSEN_LOST_US;
  if (!burstLeft) {  // tell the other at once
    burstAt = now;
    burstDone = false;
  }
  const Peer* q = freshPeer(chosen, now);
  if (host && q && (q->flags & HELLO_CONFIRMED) && q->chosen == me) startJoining(now);
}

void Core::cancel() {
  if (st != CONFIRMED && st != JOINING) return;
  uint32_t now = radio::nowUs();
  if (!txPending) stopRadio(now);
  st = SEARCH;
  chosen = 0;
  fellBack = false;
  inReply = false;
  periodEnd = now;
}

bool Core::peerConfirmed() const {
  uint32_t c = st == SEARCH ? cand : chosen;
  if (!c) return false;
  uint32_t now = radio::nowUs();
  const Peer* q = freshPeer(c, now);
  return q && (q->flags & HELLO_CONFIRMED) && q->chosen == me;
}

uint8_t Core::peerCount() const {
  uint32_t now = radio::nowUs();
  uint8_t k = 0;
  for (const Peer& q : peers)
    if (q.used && now - q.seenUs < FRESH_US) k++;
  return k;
}

bool Core::peerAt(uint8_t i, uint32_t& id, int8_t& rssi, uint8_t& game) const {
  uint32_t now = radio::nowUs();
  for (const Peer& q : peers) {
    if (!q.used || now - q.seenUs >= FRESH_US) continue;
    if (i--) continue;
    id = q.id;
    rssi = (int8_t)(q.rssiQ4 / 16);
    game = q.game;
    return true;
  }
  return false;
}

/* ---------------------------------------------------------------- *
 *  Session                                                           *
 * ---------------------------------------------------------------- */

void Core::startJoining(uint32_t now) {
  if (listening) stopRadio(now);  // a HELLO still on air ends by itself (onSent ignores it now)
  st = JOINING;
  burstLeft = 0;
  n = 0;
  tauN = now + 1000;
  joinStart = lastHeard = now;
  inReply = tickedFor = false;
}

void Core::advance() {
  n++;
  tauN += cfg.periodUs;
  tickedFor = false;
}

void Core::session(uint32_t now) {
  if (st == JOINING) {
    if (now - joinStart > JOIN_TIMEOUT_US) {
      finish(END_NO_ANSWER);
      return;
    }
  } else if (now - lastHeard > LOST_MS * 1000u && (host || settled)) {
    finish(END_LOST);  // (a guest not settled yet goes back to the call after JOIN_FALLBACK frames instead)
    return;
  }
  if (host) hostFrame(now);
  else guestFrame(now);
}

void Core::hostFrame(uint32_t now) {
  if (txPending) {
    if (now - txAt > TX_STUCK_US) {  // the send never ended: count the frame lost
      txPending = false;
      stopRadio(now);
      s.missed++;
      advance();
    }
    return;
  }
  if (inReply) {
    if (!gotReply && !reached(now, replyUntil)) return;
    if (!gotReply) s.missed++;
    stopRadio(now);
    inReply = false;
    bool last = st == LEAVING && byeLeft == 0;
    advance();
    if (last) finish(END_LOCAL);
    return;
  }
  if (!tickedFor && (st == SESSION || st == LEAVING) && reached(now, tauN - TICK_LEAD_US)) {
    ticked = true;
    tickN = n;
    tickedFor = true;
  }
  if (!reached(now, tauN)) return;
  uint32_t late = now - tauN;
  s.frames++;
  if (late > LATE_SKIP_US) {  // the guest has stopped listening for this one
    s.lateSkips++;
    s.missed++;
    advance();
    return;
  }
  s.lateSum += late;
  if (late > s.lateMax) s.lateMax = late;
  bool join = st == JOINING;
  uint8_t flags = join ? F_JOIN : 0;
  if (st == LEAVING) {
    flags |= F_BYE;
    if (byeLeft) byeLeft--;
  }
  uint8_t ch = join ? (uint8_t)(radio::CH_ADV_FIRST + (uint8_t)n % 3) : channelOf(n);
  uint32_t aa = join ? radio::ADV_AA : aaOf();
  uint8_t phy = join ? radio::PHY_1M : cfg.phy;
  sendData(n, ch, aa, phy, flags, (uint8_t)(late / 16), true, now);
}

void Core::joinAsGuest(const radio::Packet& p, uint16_t frame) {
  uint32_t now = radio::nowUs();
  if (listening) stopRadio(now);
  st = SESSION;
  fellBack = false;
  burstLeft = 0;
  settled = false;
  unsettledMisses = 0;
  n = frame;
  anchorN = frame;
  joinStart = now;
  guestHeard(p, frame, p.body[2], p.body[3]);
}

void Core::guestHeard(const radio::Packet& p, uint16_t nrx, uint8_t flags, uint8_t late) {
  uint32_t now = radio::nowUs();
  uint8_t phy = (flags & F_JOIN) ? radio::PHY_1M : cfg.phy;
  uint32_t air = radio::airUs((uint8_t)(16 + p.len), phy);
  uint32_t tau = p.atUs - air - radio::txStartUs() - (uint32_t)late * 16;  // the other's start-up: like ours
  if (lastHeard && anchorN != nrx) {
    uint32_t predicted = anchorTau + (uint32_t)(uint16_t)(nrx - anchorN) * cfg.periodUs;
    int32_t off = (int32_t)(tau - predicted);
    if (off > RESYNC_US || off < -RESYNC_US) s.resyncs++;
  }
  anchorTau = tau;
  anchorN = nrx;
  if (windowOpen) {
    s.earlySum += (p.atUs - air) - windowOpenedAt;
    s.earlyN++;
  }
  if (listening) stopRadio(now);
  windowOpen = false;
  s.heard++;
  s.frames++;
  s.rssiSum += p.rssi;
  s.rssi = lastRssi = p.rssi;
  s.peerRssi = (int8_t)p.body[4];
  ackIn = p.body[1];
  lastPeerFrame = (uint8_t)nrx;
  lastHeard = p.atUs;
  inLen = (uint8_t)(p.len - DATA_HEAD);
  memcpy(in, p.body + DATA_HEAD, inLen);
  inNew = true;
  inFrame = nrx;
  if (!(flags & F_JOIN) || cfg.plan == PLAN_ADV) settled = true;
  unsettledMisses = 0;
  replyPending = true;
  replyAt = p.atUs + REPLY_DELAY_US;
  replyHeardAt = p.atUs;
  replyN = nrx;
  replyCh = p.channel;
  replyAa = (flags & F_JOIN) ? radio::ADV_AA : aaOf();
  replyPhy = phy;
  n = (uint16_t)(nrx + 1);
  if (flags & F_BYE) finish(END_PEER_LEFT);
}

void Core::guestFrame(uint32_t now) {
  if (txPending) {
    if (now - txAt > TX_STUCK_US) txPending = false;
    return;
  }
  if (replyPending) {
    if (!reached(now, replyAt)) return;
    replyPending = false;
    if (now - replyHeardAt > s.replyDelayMax) s.replyDelayMax = now - replyHeardAt;
    if (now - replyHeardAt > REPLY_LATE_US) {
      s.replyLate++;
    } else {
      uint8_t flags = st == LEAVING ? F_BYE : 0;
      sendData(replyN, replyCh, replyAa, replyPhy, flags, 0, false, now);
      if (st == LEAVING && byeLeft) byeLeft--;
    }
    /* The guest's tick comes once its answer is out, so the game's step
       (a millisecond or two) never makes the answer late; what the game
       sets now goes in the next frame's answer. */
    ticked = true;
    tickN = replyN;
    return;
  }
  if (st == LEAVING && byeLeft == 0) {
    finish(END_LOCAL);
    return;
  }
  uint32_t tau = anchorTau + (uint32_t)(uint16_t)(n - anchorN) * cfg.periodUs;
  /* The host's frame starts on air between tau + its start-up and, at the
     latest, LATE_SKIP_US later; it lasts up to a full packet. */
  uint32_t start = radio::txStartUs();
  uint32_t openAt = tau + start - GUEST_OPEN_US;
  uint32_t closeAfter = start + LATE_SKIP_US + radio::airUs(RPHY_PDU_MAX, cfg.phy) + GUEST_CLOSE_US;
  if (!windowOpen) {
    /* Frames whose window has passed already (the loop was away): missed. */
    bool skipped = false;
    while (reached(now, tau + closeAfter)) {
      s.missed++;
      s.frames++;
      if (st == LEAVING && byeLeft) byeLeft--;
      n++;
      tau += cfg.periodUs;
      openAt += cfg.periodUs;
      skipped = true;
    }
    if (skipped) {
      ticked = true;
      tickN = (uint16_t)(n - 1);
    }
    if (!reached(now, openAt)) return;
    listen(channelOf(n), aaOf(), cfg.phy, now);
    windowOpen = true;
    windowOpenedAt = now;
    windowClose = tau + closeAfter;
    return;
  }
  if (!reached(now, windowClose)) return;
  stopRadio(now);
  windowOpen = false;
  s.missed++;
  s.frames++;
  ticked = true;
  tickN = n;
  if (st == LEAVING && byeLeft) byeLeft--;
  n++;
  if (!settled && ++unsettledMisses >= JOIN_FALLBACK) {  // our answer to the call was lost: listen for it again
    st = CONFIRMED;
    fellBack = true;
    fallbackUntil = now + JOIN_TIMEOUT_US;
    chosenLostAt = now + CHOSEN_LOST_US;
    periodEnd = now;
  }
}

/* ---------------------------------------------------------------- *
 *  Game side                                                         *
 * ---------------------------------------------------------------- */

bool Core::tick() {
  if (!ticked) return false;
  ticked = false;
  return true;
}

void Core::setOut(const uint8_t* data, uint8_t len) {
  if (len > PAYLOAD_MAX) len = PAYLOAD_MAX;
  memcpy(out, data, len);
  outLen = len;
}

bool Core::takeIn(uint8_t* data, uint8_t& len, uint16_t& fromFrame) {
  if (!inNew) return false;
  memcpy(data, in, inLen);
  len = inLen;
  fromFrame = inFrame;
  inNew = false;
  return true;
}

uint32_t Core::quietMs() const { return (radio::nowUs() - lastHeard) / 1000; }

uint32_t Core::quietForUs() const {
  uint32_t now = radio::nowUs();
  int32_t q;
  switch (st) {
    case SEARCH:
    case CONFIRMED: {
      if (burstLeft || txPending) return 0;
      q = (int32_t)((burstDone ? periodEnd : burstAt) - now);  // listening on or off can wait
      break;
    }
    case JOINING:
    case SESSION:
    case LEAVING:
      if (txPending || inReply || replyPending || windowOpen) return 0;
      if (host) q = (int32_t)((tickedFor || st == JOINING ? tauN : tauN - TICK_LEAD_US) - now);  // the game's tick, then the send
      else
        q = (int32_t)(anchorTau + (uint32_t)(uint16_t)(n - anchorN) * cfg.periodUs + radio::txStartUs() - GUEST_OPEN_US -
                      now);
      break;
    default:
      return 0xFFFFFFFFu;
  }
  return q > 0 ? (uint32_t)q : 0;
}

/* As quietForUs(), but a wait the radio's interrupt ends (a send under way,
   the host's answer, the guest's window) runs to its own deadline only:
   the interrupt wakes the loop for the event, so the loop may sleep until
   then. The deadlines are service()'s: a send never reported
   (TX_STUCK_US), the host's REPLY_WAIT_US, the guest's window's end and
   its answer's time; in discovery the burst, the period's end, and
   CONFIRMED's own two. Every other check service() makes (LOST_MS,
   JOIN_TIMEOUT_US, a KC heard long ago) is on a scale of seconds: a loop
   at least every few ms sees it in time. */
uint32_t Core::dueInUs() const {
  uint32_t now = radio::nowUs();
  int32_t q;
  auto sooner = [&](uint32_t t) {
    int32_t d = (int32_t)(t - now);
    if (d < q) q = d;
  };
  switch (st) {
    case SEARCH:
    case CONFIRMED:
      if (txPending) {
        q = (int32_t)(txAt + TX_STUCK_US - now);
        break;
      }
      if (burstLeft || !listening) return 0;  // a send or a listen to start
      q = (int32_t)((burstDone ? periodEnd : burstAt) - now);
      if (st == CONFIRMED) {
        sooner(chosenLostAt);
        if (fellBack) sooner(fallbackUntil);
      }
      break;
    case JOINING:
    case SESSION:
    case LEAVING:
      if (txPending) {
        q = (int32_t)(txAt + TX_STUCK_US - now);
        break;
      }
      if (host) {
        if (inReply) q = gotReply ? 0 : (int32_t)(replyUntil - now);
        else q = (int32_t)((tickedFor || st == JOINING ? tauN : tauN - TICK_LEAD_US) - now);
      } else if (replyPending) {
        q = (int32_t)(replyAt - now);
      } else if (windowOpen) {
        q = (int32_t)(windowClose - now);
      } else if (st == LEAVING && byeLeft == 0) {
        return 0;
      } else {
        q = (int32_t)(anchorTau + (uint32_t)(uint16_t)(n - anchorN) * cfg.periodUs + radio::txStartUs() -
                      GUEST_OPEN_US - now);
      }
      break;
    default:
      return 0xFFFFFFFFu;
  }
  return q > 0 ? (uint32_t)q : 0;
}

#if KC_RADIO
static Core theBoard;
Core& board() { return theBoard; }
#endif

}  // namespace link
