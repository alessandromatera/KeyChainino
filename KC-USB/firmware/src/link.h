/*
 * link.h — two KCs playing together over the radio (radio.h): find the
 * one held next to you, pair with a key press on both, then a session
 * that swaps a few bytes every frame. This is how to use it.
 *
 *   link::Config c;  c.game = 7;        // only KCs asking for the same game pair
 *   link::begin(c);                      // radio on, searching
 *   loop:
 *     link::service();                   // every pass of the main loop (non-blocking)
 *     SEARCH:    link::candidate(id, rssi) -> show link::code() (2 digits, the same
 *                on both screens); A: link::confirm(); B: link::cancel()
 *     CONFIRMED: waiting for the other to press A (link::peerConfirmed() says if
 *                it has); the session starts by itself
 *     SESSION:   if (link::tick()) { link::takeIn(...); step the game; link::setOut(...); }
 *     ENDED:     link::endReason(): LOST, PEER_LEFT, NO_ANSWER, LOCAL
 *   link::end();                          // in a session: tell the other, then off
 *
 * Roles: the board with the larger id is the host. It keeps the frame
 * clock (one frame every Config::periodUs, 20 ms = the engine's 50 Hz)
 * and sends first; the guest's frames follow the host's packets, so
 * tick() comes once per frame on both boards, in step (the guest's about
 * 4 ms after the host's: the host ticks 3 ms before it sends, so what the
 * game sets on that tick goes out in the same frame; the guest ticks once
 * its answer is out, so its bytes go out with the next frame's answer).
 *
 * Each frame: the host sends its bytes, the guest answers with its own
 * (up to PAYLOAD_MAX each way). setOut() sets what goes in every packet
 * from then on; takeIn() gives the newest bytes heard, once. A frame can
 * be lost (a few % is normal on a busy 2.4 GHz band): a game sends its
 * whole state, or repeats an event until the other side's ack shows it
 * (peerAck()). Nothing heard for LOST_MS ends the session (LOST).
 *
 * Off when not in use: begin() powers the radio, the end of a session (or
 * end()) switches it off. The board must not sleep with the link on:
 * call end() first (the engine's hook will).
 *
 * link::Core is the protocol itself, one per board; the namespace
 * functions are the board's own (KC_RADIO builds). The host tests run two
 * or three Cores over a simulated air (test/air.cpp).
 */
#ifndef KC_LINK_H
#define KC_LINK_H

#include <stdint.h>

#include "radio.h"

namespace link {

constexpr uint8_t DATA_HEAD = 7;                           // frame, ack, flags, late, rssi, tag (2)
constexpr uint8_t PAYLOAD_MAX = radio::BODY_MAX - DATA_HEAD;  // 16 bytes a frame, each way
constexpr uint32_t LOST_MS = 1000;

/* Where a session's frames go. */
constexpr uint8_t PLAN_DATA = 0;  // hop over six BLE data channels between Wi-Fi 1, 6 and 11, an
                                  // access address of the pair's own: no phone or other device sees them
constexpr uint8_t PLAN_ADV = 1;   // the advertising channels 37-39 and their access address: a
                                  // phone sees the session too (the fallback if data channels fail)

enum State : uint8_t {
  OFF,        // radio off (before begin(), after end() outside a session)
  SEARCH,     // looking for KCs; candidate() says who is near
  CONFIRMED,  // the player chose the candidate; waiting for the other
  JOINING,    // the host calls the guest in (under a second, normally)
  SESSION,    // frames flow
  LEAVING,    // end() in a session: a few frames telling the other
  ENDED,      // the session is over (endReason()); radio off
};

enum End : uint8_t {
  END_NONE,
  END_LOST,       // nothing heard from the other for LOST_MS
  END_PEER_LEFT,  // the other ended the session
  END_NO_ANSWER,  // host: the guest never answered the call
  END_LOCAL,      // end() here
};

struct Config {
  uint8_t game = 0;              // pair only with KCs searching for the same game
  uint32_t periodUs = 20000;     // a session's frame: 20 ms = 50 Hz (40000: 25 Hz)
  int8_t nearDbm = -70;          // a KC is a candidate from this RSSI up, the mean of its last 4 HELLOs
                                 // (measured 2026-11-12: 5 cm -38..-45, 30 cm -55..-59, 1 m -50..-61, 3 m -76..-79).
                                 // -45 (held together) until 2026-11-20: the pairing
                                 // distance was too narrow. Neighbours are told apart by LEAD_DB, not by this.
  uint8_t plan = PLAN_DATA;
  uint8_t phy = radio::PHY_1M;   // the session's PHY (discovery is always 1M: phones listen there)
  int8_t txDbm = 0;              // TX power
};

/* Counters, for the radio test and for tuning. Times in us. */
struct Stats {
  uint32_t hellosSent, hellosHeard;  // discovery
  uint32_t frames;     // session frames run (host: sent or skipped; guest: windows)
  uint32_t heard;      // frames heard from the other
  uint32_t missed;     // frames with nothing from the other
  uint32_t lateSkips;  // host: frames not sent, the main loop came too late
  uint32_t replyLate;  // guest: answers not sent, too late for the host's window
  uint32_t rttSum, rttMax, rttN;     // host: from its send to the answer's end
  uint32_t lateSum, lateMax;         // host: how late its sends were against the frame clock
  uint32_t earlySum, earlyN;         // guest: listening time before each frame arrived
  int32_t rssiSum;                   // over `heard`
  int8_t rssi, peerRssi;             // the last: how we hear the other, how it hears us
  uint32_t rxUs, txUs;               // time the radio listened / sent (for the current)
  uint32_t resyncs;                  // guest: a frame arrived more than 200 us off the prediction
  uint32_t replyDelayMax;            // guest: the longest from a frame's end to its answer's send (REPLY_LATE_US: too late)
};

class Core {
 public:
  void begin(const Config& c);  // radio on (if it can), SEARCH
  void end();                   // SESSION: LEAVING then ENDED; otherwise OFF at once
  void service();               // call often; never blocks (a send waits ~0.1 ms for the radio)

  State state() const { return st; }
  End endReason() const { return endWhy; }
  uint32_t myId() const { return me; }

  /* SEARCH */
  bool candidate(uint32_t& id, int8_t& rssi) const;  // the KC held next to this one, if any
  uint8_t code() const;          // 0..99 for the candidate (or the chosen one): both screens match
  void confirm();                // pair with the candidate (the player pressed A)
  void cancel();                 // back to SEARCH from CONFIRMED
  bool peerConfirmed() const;    // the candidate has chosen this board too
  uint8_t peerCount() const;     // KCs heard in the last 1.5 s (any game)
  bool peerAt(uint8_t i, uint32_t& id, int8_t& rssi, uint8_t& game) const;

  /* SESSION */
  bool isHost() const { return host; }
  uint32_t peer() const { return chosen; }
  bool tick();                   // once per frame, in step on both boards
  uint16_t frame() const { return tickN; }  // the frame of the last tick
  void setOut(const uint8_t* data, uint8_t len);
  bool takeIn(uint8_t* data, uint8_t& len, uint16_t& fromFrame);
  uint8_t peerAck() const { return ackIn; }  // the last of our frames (low byte) the other heard
  uint32_t quietMs() const;                  // since the last packet from the other
  /* How long the main loop may be away before the link needs it again (0:
     now). Slow work (a USB print, a flash write) fits in this gap without
     costing a frame: the radio test prints only inside it. */
  uint32_t quietForUs() const;
  /* How long the main loop may sleep if the radio's interrupt wakes it at
     once (a frame heard, a send ended): until the link's next deadline of
     its own (0: now). Longer than quietForUs() while a frame is under way:
     waiting for a send's end or an answer is the interrupt's to end. The
     radio's loops idle on it (engine_two.cpp, 2026-11-20). */
  uint32_t dueInUs() const;
  /* What a loop that the radio's interrupt wakes may idle before its next
     pass (hw::idleFor): until IDLE_LEAD_US before dueInUs() (the chip's
     idle runs past its time by up to one scan pad, 1 ms, and a pass takes
     ~0.4 ms), at most IDLE_MAX_US (the buttons, a screen's steps); 0 =
     at every interrupt. */
  static constexpr uint32_t IDLE_LEAD_US = 1500, IDLE_MAX_US = 4000;
  uint32_t idleUs() const {
    uint32_t q = dueInUs();
    return q <= IDLE_LEAD_US ? 0 : q - IDLE_LEAD_US > IDLE_MAX_US ? IDLE_MAX_US : q - IDLE_LEAD_US;
  }
  const Stats& stats() const { return s; }
  /* The radio's time on since clearStats(): rxUs + txUs and a listen still
     on, counted to now (rxUs alone counts a listen when it ends, so a
     second's figure took in the end of the one before: 92-107 % on the
     rig while confirmed, 2026-11-12). */
  uint32_t radioUs() const;
  void clearStats();  // the counters to 0; a listen still on counts from now

 private:
  static constexpr uint8_t RSSI_N = 4;  // a KC's RSSI: the mean of its last 4 HELLOs
  struct Peer {
    uint32_t id, seenUs, chosen;
    int16_t rssiQ4;  // RSSI x 16, the mean of hist
    int8_t hist[RSSI_N];
    uint8_t game, flags, heard;
    bool used;
  };
  static constexpr uint8_t PEERS = 6;

  void onSent(uint32_t at);
  void onPacket(const radio::Packet& p);
  void discovery(uint32_t now);
  void session(uint32_t now);
  void hostFrame(uint32_t now);
  void guestFrame(uint32_t now);
  void pick(uint32_t now);
  void startJoining(uint32_t now);
  void joinAsGuest(const radio::Packet& p, uint16_t n);
  void guestHeard(const radio::Packet& p, uint16_t n, uint8_t flags, uint8_t late);
  void finish(End why);
  void listen(uint8_t ch, uint32_t aa, uint8_t phy, uint32_t now);
  void stopRadio(uint32_t now);
  void sendHello();
  void sendData(uint16_t frame, uint8_t ch, uint32_t aa, uint8_t phy, uint8_t flags, uint8_t late, bool listenAfter,
                uint32_t now);
  void advance();
  uint8_t channelOf(uint16_t n) const;
  uint32_t aaOf() const;
  uint32_t rnd(uint32_t n);
  Peer* find(uint32_t id);
  const Peer* freshPeer(uint32_t id, uint32_t now) const;

  Config cfg = {};
  State st = OFF;
  End endWhy = END_NONE;
  uint32_t me = 0, seed = 1;
  Peer peers[PEERS] = {};
  uint32_t cand = 0;    // SEARCH: the candidate (0: none)
  uint32_t searchSince = 0;
  uint32_t chosen = 0;  // CONFIRMED on: the one picked
  bool host = false;
  uint16_t tag = 0;
  uint32_t sessionAa = 0;
  uint8_t hopStep = 1, hopOffset = 0;

  /* radio bookkeeping */
  static constexpr uint8_t TX_NONE = 0, TX_HELLO = 1, TX_DATA = 2;
  bool txPending = false;
  uint8_t txKind = TX_NONE;  // what is on air
  uint32_t txAt = 0;         // when the last send was asked for
  bool listening = false;
  uint32_t rxSince = 0;

  /* discovery */
  uint8_t burstLeft = 0;
  uint32_t periodEnd = 0, burstAt = 0, chosenLostAt = 0;
  bool burstDone = true;
  uint8_t rotate = 0;

  /* session: the frame clock (host: tau0 + n x period; guest: anchored on
     the host's packets) */
  uint16_t n = 0;           // the frame being run
  uint32_t tauN = 0;        // host: frame n's send time
  uint32_t anchorTau = 0;   // guest: the estimated send time of frame anchorN
  uint16_t anchorN = 0;
  bool windowOpen = false;  // guest: listening for frame n
  uint32_t windowClose = 0;
  uint32_t windowOpenedAt = 0;
  bool inReply = false;     // host: listening for the answer to frame n
  uint32_t replyUntil = 0;
  bool gotReply = false;
  bool replyPending = false;  // guest: answer frame replyN at replyAt
  uint32_t replyAt = 0, replyHeardAt = 0;
  uint16_t replyN = 0;
  uint8_t replyCh = 0, replyPhy = radio::PHY_1M;
  uint32_t replyAa = 0;
  bool settled = false;     // guest: heard a frame on the session's own channels
  uint8_t unsettledMisses = 0;
  bool fellBack = false;    // guest: back in CONFIRMED after a call that didn't take ...
  uint32_t fallbackUntil = 0;  // ... listening for the call again until then
  uint32_t joinStart = 0;
  uint32_t lastHeard = 0;
  uint8_t byeLeft = 0;
  bool ticked = false;      // a tick waits for tick()
  uint16_t tickN = 0;
  bool tickedFor = false;   // host: frame n's tick has been given
  uint8_t out[PAYLOAD_MAX] = {}, outLen = 0;
  uint8_t in[PAYLOAD_MAX] = {}, inLen = 0;
  bool inNew = false;
  uint16_t inFrame = 0;
  uint8_t ackIn = 0, lastPeerFrame = 0;
  int8_t lastRssi = 0;
  Stats s = {};
};

#if KC_RADIO
/* The board's own link (radio test, games). */
Core& board();
inline void begin(const Config& c) { board().begin(c); }
inline void end() { board().end(); }
inline void service() { board().service(); }
inline State state() { return board().state(); }
inline End endReason() { return board().endReason(); }
inline bool candidate(uint32_t& id, int8_t& rssi) { return board().candidate(id, rssi); }
inline uint8_t code() { return board().code(); }
inline void confirm() { board().confirm(); }
inline void cancel() { board().cancel(); }
inline bool peerConfirmed() { return board().peerConfirmed(); }
inline bool isHost() { return board().isHost(); }
inline bool tick() { return board().tick(); }
inline uint16_t frame() { return board().frame(); }
inline void setOut(const uint8_t* d, uint8_t len) { board().setOut(d, len); }
inline bool takeIn(uint8_t* d, uint8_t& len, uint16_t& fromFrame) { return board().takeIn(d, len, fromFrame); }
inline uint32_t quietMs() { return board().quietMs(); }
inline uint32_t quietForUs() { return board().quietForUs(); }
inline uint32_t dueInUs() { return board().dueInUs(); }
inline uint32_t idleUs() { return board().idleUs(); }
#endif

}  // namespace link

#endif
