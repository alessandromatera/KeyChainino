/*
 * engine_two.cpp — two players over the radio (engine.h, "Two players";
 * GAMES.md). RADIO=1 builds only: the stock
 * firmware has none of it.
 *
 * runTwo() owns the main loop while a GF_TWO game is on: input::poll()
 * (which idles until the next interrupt) and link::service() every pass,
 * the game's frame() on link::tick(), the matrix's redraw only in the gaps
 * the link can spare. The host ticks 3 ms before its send, so what its
 * frame() does must fit there; the redraw (display::flush(), ~2-3 ms on
 * the chip even from RAM) waits for the gap after the guest's answer
 * (link::quietForUs()).
 *
 * The packet of a frame (link::PAYLOAD_MAX = 16 bytes each way):
 *   host -> guest: TWO_HOST_MAGIC, fingerprint (2), the game's snapshot (up to 13)
 *   guest -> host: the host frame it last took in (low byte), its fingerprint
 *                  of that frame (2), its buttons: levels (1), a 4-bit press
 *                  count per button (3), TWO_GUEST_MAGIC | 1 if it has taken one in,
 *                  then its game's bytes (twoGuestOut(), up to 4)
 * The fingerprint is the game's (twoShared()) mixed with the host's frame
 * number: the guest compares it with its own after decoding the snapshot
 * (a desync: the snapshot, the decoding or the frame it was taken for is
 * wrong), and the host compares the guest's echo with what it had for that
 * frame (a ring of the last 16).
 */
#include "engine.h"
#include "kcapi.h"
#include "usblink.h"

#if KC_RADIO

#include "display.h"
#include "gfx.h"
#include "hw.h"
#include "icons.h"
#include "input.h"
#include "sound.h"

namespace engine {

#define TWO_HOST_MAGIC 0xA1
#define TWO_GUEST_MAGIC 0xB0
#define TWO_GUEST_LEN 8
#define TWO_GAME_BASE 0x40      // link::Config::game = this + the game's GameDef::twoId (the radio test is 0x7E)
#define PAD_STALE_FRAMES 10     // the guest's buttons unheard this long (200 ms): none held
#define FLUSH_SPARE_US 6000     // the picture and the redraw only in a gap this long (~1 + 2-3 ms on the chip)
#define FLUSH_LATEST_MS 60      // ... or once the picture is this late (a link that never spares one)
#define PAIR_FLUSH_LATEST_MS 250
#define PAIR_GIVE_UP_MS 60000   // searching this long with no press: back to the menu (4-7 mA while it lasts)
#define LEAVE_WAIT_MS 200       // link::end(): the BYE frames go out (3 frames), then off
#define MATCH_LINGER_MS 600     // an owner's game (GF_KC) ended the match: the link kept this long, so the other hears it

TwoSession* twoCur;
KC_SHARED("twodraw") void (*twoDraw)();  // a stock game file writes it at its fixed address (kcabi.h)
link::Config twoLink;
bool twoLeaveAsked;
static TwoSession board;
static TwoUi ui;
static const Pad NO_PAD = {0, 0};

TwoSession& twoBoard() { return board; }
TwoUi twoUi() { return ui; }

bool twoHost() { return twoCur && twoCur->isHost; }
const Pad& twoPad(uint8_t p) { return (twoCur && p < 2) ? twoCur->pads[p] : NO_PAD; }

bool twoIn(const uint8_t*& data, uint8_t& len) {
  if (!twoCur || !twoCur->anyIn || twoCur->isHost) return false;
  data = twoCur->in;
  len = twoCur->inLen;
  return twoCur->inNew;
}

void twoOut(const uint8_t* data, uint8_t len) {
  if (!twoCur) return;
  if (len > TWO_SNAP_MAX) len = TWO_SNAP_MAX;
  memcpy(twoCur->out, data, len);
  twoCur->outLen = len;
}

void twoShared(uint16_t fp) {
  if (!twoCur) return;
  twoCur->fp = fp;
  twoCur->fpSet = true;
}

void twoGuestOut(const uint8_t* data, uint8_t len) {
  if (!twoCur || twoCur->isHost) return;
  if (len > TWO_GUEST_GAME_MAX) len = TWO_GUEST_GAME_MAX;
  memcpy(twoCur->guestOut, data, len);
  twoCur->guestOutLen = len;
}

bool twoGuestIn(const uint8_t*& data, uint8_t& len) {
  if (!twoCur || !twoCur->isHost || !twoCur->guestInAny) return false;
  data = twoCur->guestIn;
  len = twoCur->guestInLen;
  return true;
}

uint16_t twoVersusTag() {
  if (!twoCur || !twoCur->peer) return 0;
  uint8_t b[5] = {(uint8_t)twoCur->peer, (uint8_t)(twoCur->peer >> 8), (uint8_t)(twoCur->peer >> 16),
                  (uint8_t)(twoCur->peer >> 24), twoCur->game};
  uint16_t t = twoHash(b, 5);
  return t ? t : 1;
}

uint16_t twoHash(const uint8_t* p, uint8_t len) {
  uint32_t h = 2166136261u;
  while (len--) {
    h ^= *p++;
    h *= 16777619u;
  }
  return (uint16_t)(h ^ (h >> 16));
}

/* The game's fingerprint, tied to the host's frame number. */
static uint16_t mixFrame(uint16_t fp, uint8_t frame) {
  uint8_t b[3] = {(uint8_t)fp, (uint8_t)(fp >> 8), frame};
  return twoHash(b, 3);
}

/* ---------------------------------------------------------------- *
 *  One board's session: a frame                                      *
 * ---------------------------------------------------------------- */

void TwoSession::begin(bool host, uint32_t peerId) {
  uint8_t c = corrupt;
  *this = TwoSession();
  isHost = host;
  peer = peerId;
  game = twoLink.game;
  corrupt = c;
}

uint8_t TwoSession::tick(link::Core& l, const GameDef& g, const Pad& mine) {
  uint32_t t0 = micros();
  stats.ticks++;
  uint8_t frame = (uint8_t)l.frame();
  uint8_t buf[link::PAYLOAD_MAX], len = 0;
  uint16_t from = 0;
  bool fresh = l.takeIn(buf, len, from);
  if (isHost) {  // its own buttons as late as the guest's: neither player is quicker
    pads[0] = hostLag[0];
    for (uint8_t i = 0; i + 1 < TWO_HOST_DELAY; i++) hostLag[i] = hostLag[i + 1];
    hostLag[TWO_HOST_DELAY - 1] = mine;
  } else {
    pads[0] = mine;
  }
  inNew = false;
  if (isHost) {
    Pad& t = pads[1];
    t.pressed = 0;
    if (fresh && len >= TWO_GUEST_LEN && (buf[7] & 0xF0) == TWO_GUEST_MAGIC) {
      stats.fresh++;
      theirAge = 0;
      t.held = buf[3] & BTN_ALL;
      for (uint8_t i = 0; i < 6; i++) {
        uint8_t c = (uint8_t)((buf[4 + i / 2] >> (4 * (i & 1))) & 15);
        uint8_t was = (uint8_t)((theirCounts[i / 2] >> (4 * (i & 1))) & 15);
        if (anyIn && c != was) t.pressed |= (uint8_t)(1 << i);
      }
      memcpy(theirCounts, buf + 4, 3);
      anyIn = true;
      if (len > TWO_GUEST_LEN) {
        guestInLen = (uint8_t)(len - TWO_GUEST_LEN);
        if (guestInLen > TWO_GUEST_GAME_MAX) guestInLen = TWO_GUEST_GAME_MAX;
        memcpy(guestIn, buf + TWO_GUEST_LEN, guestInLen);
        guestInAny = true;
      }
      if (buf[7] & 1) {  // its echo: the fingerprint it found for one of our frames
        uint8_t ef = buf[0];
        uint16_t efp = (uint16_t)(buf[1] | (buf[2] << 8));
        uint8_t slot = ef & 15;
        if (ringUsed[slot] && ringFrame[slot] == ef && !(anyEcho && ef == lastEcho)) {
          lastEcho = ef;
          anyEcho = true;
          if (ringFp[slot] == efp) stats.echoOk++;
          else stats.echoBad++;
          uint8_t lag = (uint8_t)(frame - ef);
          stats.lagSum += lag;
          if (lag > stats.lagMax) stats.lagMax = lag;
        }
      }
    } else {
      if (theirAge < 255) theirAge++;
      if (theirAge > PAD_STALE_FRAMES) t.held = 0;
    }
  } else if (fresh && len >= 3 && buf[0] == TWO_HOST_MAGIC) {
    stats.fresh++;
    inLen = (uint8_t)(len - 3);
    memcpy(in, buf + 3, inLen);
    inFp = (uint16_t)(buf[1] | (buf[2] << 8));
    inFrame = from;
    inNew = anyIn = true;
    if (corrupt && inLen) {  // the tests: a snapshot spoiled after the air (a desync)
      corrupt--;
      in[0] ^= 0x01;
    }
  }

  fpSet = false;
  outLen = 0;
  TwoSession* was = twoCur;
  twoCur = this;
  uint8_t r = g.frame();
  twoCur = was;

  uint8_t pkt[link::PAYLOAD_MAX];
  if (isHost) {
    uint16_t f = mixFrame(fpSet ? fp : 0, frame);
    uint8_t slot = frame & 15;
    ringFrame[slot] = frame;
    ringFp[slot] = f;
    ringUsed[slot] = true;
    pkt[0] = TWO_HOST_MAGIC;
    pkt[1] = (uint8_t)f;
    pkt[2] = (uint8_t)(f >> 8);
    memcpy(pkt + 3, out, outLen);
    l.setOut(pkt, (uint8_t)(3 + outLen));
  } else {
    if (inNew && fpSet) {
      uint16_t f = mixFrame(fp, (uint8_t)inFrame);
      stats.checked++;
      if (f != inFp) stats.desyncs++;
      echoFrame = (uint8_t)inFrame;
      echoFp = f;
      echoValid = true;
    }
    for (uint8_t i = 0; i < 6; i++) {
      if (!(mine.pressed & (1 << i))) continue;
      uint8_t sh = (uint8_t)(4 * (i & 1));
      uint8_t c = (uint8_t)(((myCounts[i / 2] >> sh) + 1) & 15);
      myCounts[i / 2] = (uint8_t)((myCounts[i / 2] & ~(15 << sh)) | (c << sh));
    }
    pkt[0] = echoFrame;
    pkt[1] = (uint8_t)echoFp;
    pkt[2] = (uint8_t)(echoFp >> 8);
    pkt[3] = mine.held;
    memcpy(pkt + 4, myCounts, 3);
    pkt[7] = (uint8_t)(TWO_GUEST_MAGIC | (echoValid ? 1 : 0));
    memcpy(pkt + TWO_GUEST_LEN, guestOut, guestOutLen);
    l.setOut(pkt, (uint8_t)(TWO_GUEST_LEN + guestOutLen));
  }
  stats.stepUs = micros() - t0;
  if (stats.stepUs > stats.stepMaxUs) stats.stepMaxUs = stats.stepUs;
  return r;
}

/* ---------------------------------------------------------------- *
 *  runTwo: pairing, the session, the end                             *
 * ---------------------------------------------------------------- */

/* This board's player's buttons for a frame: the levels, and the presses
   since the last one (consumed). */
static Pad localPad() {
  Pad p;
  p.held = input::buttons();
  p.pressed = 0;
  for (uint8_t i = 0; i < 6; i++)
    if (input::pressed((uint8_t)(1 << i))) p.pressed |= (uint8_t)(1 << i);
  return p;
}

static bool linkSpares(uint32_t us) { return link::quietForUs() >= us; }

/* ---- the cell while the radio is on (2026-11-20) ----

   Boards on coin cells switched themselves off in TENNIS FOR TWO (the
   owner: "with different batteries and boards"): a dip under the chip's
   low-voltage reset (1.3-1.75 V, datasheet 20.2) restarts it, and a
   restart on the cell waits asleep for Left + A. With the radio on, the
   board draws ~7 mA more all the time (listening 7.1 mA, datasheet 20-4),
   and on top of that the lowest point of every frame came from BR_MAX: one
   slot of 673 us at ~26 mA (a lone LED), too long for a ~10 uF supply capacitor to
   carry, so the cell gives it all through its own resistance (*sim*,
   pairing screen: 1.90 V behind 30 ohm, 1.52 V behind 45). Shorter slots
   (BR_HIGH's 84 + 21 us, the dim pulses) the capacitor carries. So, while
   the radio is on and the board runs from the cell:
   - BR_MAX shines RADIO_TOP_UNITS (board.h) instead of 512, in a slot that
     much shorter (display::setTop): above ~80 us a frame a lone LED
     already looks full (board.h); on USB it is as drawn;
   - the loop sleeps until the link's next deadline or the radio's
     interrupt (hw::idleFor, link::idleUs), not at every scan interrupt:
     busy 50 % -> 16 % on the pairing screen (*sim*). */

/* Every pass of a loop with the radio on: the link's work, how long the
   next idle may last, and BR_MAX's light. */
static void radioPass() {
  link::service();
  hw::idleFor(link::idleUs());
  display::setTop(hw::vbus() ? LEVEL_FULL_UNITS : RADIO_TOP_UNITS);
}

/* The radio is off: BR_MAX as drawn (radio::end() put the idle back). */
static void radioDone() { display::setTop(LEVEL_FULL_UNITS); }

static void flushTimed() {
  uint32_t t0 = micros();
  display::flush();
  TwoStats& s = board.stats;
  s.flushUs = micros() - t0;
  if (s.flushUs > s.flushMaxUs) s.flushMaxUs = s.flushUs;
}

/* The game's picture (twoDraw), then the redraw: both in a gap. */
static void drawTimed() {
  if (!twoDraw) return;
  uint32_t t0 = micros();
  twoCur = &board;
  twoDraw();
  twoCur = nullptr;
  TwoStats& s = board.stats;
  s.drawUs = micros() - t0;
  if (s.drawUs > s.drawMaxUs) s.drawMaxUs = s.drawUs;
}

/* Off for good: BYE told to the other if in a session, then the radio off. */
static void linkOff() {
  link::end();
  uint32_t t0 = millis();
  while ((link::state() == link::LEAVING || link::state() == link::SESSION) && millis() - t0 < LEAVE_WAIT_MS) {
    input::poll();
    radioPass();
  }
  link::end();  // off, whatever the state (after the BYEs: ENDED -> OFF)
  radioDone();
}

static void leaveCue() {
  sound::stop();
  sound::cue(sound::CUE_EXIT);
  display::setFade(256);
  exitIris();  // as a one-player round's exit
}

/* ---- the pairing screen ---- */

static uint8_t barFor(int8_t rssi, int8_t near) {  // 0..12 LEDs: 12 at the pairing threshold
  int32_t n = ((int32_t)rssi - (near - 40)) * 12 / 40;
  return (uint8_t)(n < 0 ? 0 : n > 12 ? 12 : n);
}

static void drawPairing(uint32_t ms) {
  gfx::clear();
  link::State st = link::state();
  uint32_t id;
  int8_t r = 0;
  bool cand = link::candidate(id, r);
  bool chosen = st == link::CONFIRMED || st == link::JOINING;
  if (cand || chosen) {
    /* The pair's code, the same on both screens: A on both plays. Chosen,
       it blinks until the other has pressed A too. */
    uint8_t c = link::code();
    bool other = link::peerConfirmed();
    if (!chosen || other || (ms / 250) % 2) {
      gfx::digit(2, 3, c / 10, BR_HIGH);  // not BR_MAX: the radio is listening on top of this picture
      gfx::digit(7, 3, c % 10, BR_HIGH);  //
    }
    if (chosen) gfx::hline(2, 9, 10, other ? BR_MAX : BR_LOW);  // waiting for the other's A
    else if ((ms / 400) % 2) gfx::hline(5, 6, 10, BR_MID);      // press A
  } else {
    /* Searching: two KCs, a dot going between them; the strongest KC heard
       as a bar along the bottom (full = near enough to pair). */
    gfx::fillRect(0, 3, 2, 5, BR_MID);
    gfx::fillRect(10, 3, 2, 5, BR_MID);
    uint8_t t = (uint8_t)((ms / 120) % 14);
    int8_t x = (int8_t)(t <= 7 ? 2 + t : 16 - t);  // 2..9 and back: touches both KCs (x 1 and 10)
    gfx::px(x, 5, BR_MAX);
    int8_t best = -127;
    uint8_t n = link::board().peerCount();
    for (uint8_t i = 0; i < n; i++) {
      uint32_t pid;
      int8_t pr;
      uint8_t pg;
      if (link::board().peerAt(i, pid, pr, pg) && pg == twoLink.game && pr > best) best = pr;
    }
    if (best > -127) {
      uint8_t b = barFor(best, twoLink.nearDbm);
      if (b) gfx::hline(0, (int8_t)(b - 1), 10, BR_LOW);
    }
  }
}

enum : uint8_t { PAIR_SESSION, PAIR_LEFT, PAIR_GAVE_UP, PAIR_NO_RADIO };

static uint8_t pairing() {
  ui = TWO_UI_PAIR;
  link::begin(twoLink);
  if (link::state() == link::OFF) return PAIR_NO_RADIO;
  input::flush();
  uint32_t since = millis(), drawnAt = since - PAIR_FLUSH_LATEST_MS, presses = input::pressCount();
  bool dirty = true;
  uint8_t lastFrame = 0xFF;
  for (;;) {
    input::poll();
    usblink::poll();  // the USB link: "err busy" (usblink.h)
    radioPass();
    uint32_t ms = millis();
    link::State st = link::state();
    if (st == link::SESSION) return PAIR_SESSION;
    if (st == link::ENDED) link::begin(twoLink);  // the call went unanswered: search again
    if (input::exitHold() || twoLeaveAsked) return PAIR_LEFT;
    if (input::pressCount() != presses) {
      presses = input::pressCount();
      since = ms;
    }
    if (ms - since >= PAIR_GIVE_UP_MS) return PAIR_GAVE_UP;
    if (input::pressed(BTN_A) && st == link::SEARCH) {
      uint32_t id;
      int8_t r;
      if (link::candidate(id, r)) {
        link::confirm();
        sound::cue(sound::CUE_OK);
        dirty = true;
      }
    }
    if (input::pressed(BTN_B)) {
      if (st == link::CONFIRMED || st == link::JOINING) {
        link::cancel();
        sound::cue(sound::CUE_BACK);
        dirty = true;
      } else if (!input::held(BTN_A)) {  // B + A is the exit's
        return PAIR_LEFT;
      }
    }
    uint8_t f = (uint8_t)(ms / 120);  // the animation's and the blink's steps
    if (f != lastFrame) {
      lastFrame = f;
      dirty = true;
    }
    if (dirty && (linkSpares(FLUSH_SPARE_US) || ms - drawnAt >= PAIR_FLUSH_LATEST_MS)) {
      drawPairing(ms);
      flushTimed();
      drawnAt = ms;
      dirty = false;
    }
  }
}

/* ---- the session ---- */

enum : uint8_t { S_LEFT, S_LOST, S_PEER_LEFT, S_MATCH_WON, S_MATCH_LOST };

/* B + A held: the exit's ring over the game, which goes on (the edge isn't
   blanked: the paddles play there). */
static void drawExitBar(uint8_t progress) { drawExitRing(progress, false); }

static uint8_t session(const GameDef& g) {
  ui = TWO_UI_PLAY;
  board.begin(link::isHost(), link::board().peer());
  /* The game's set-up (its first picture, the intro tune) waits for a gap:
     the guest has just taken the call and answers it 0.5 ms later, the
     host's next frame is a few ms away (on the boards the set-up made the
     guest's first answer late and cost the first second ~25 % of its
     frames). A frame ticked meanwhile goes out empty. */
  uint32_t t0 = millis();
  while (!linkSpares(FLUSH_SPARE_US) && millis() - t0 < 100) {
    input::poll();
    radioPass();
    if (link::state() != link::SESSION) break;
    (void)link::tick();
  }
  score = 0;
  onLeave = nullptr;
  twoDraw = nullptr;
  gfx::clear();
  twoCur = &board;
  g.reset();
  twoCur = nullptr;
  if (g.intro) sound::music(g.intro);
  display::setFade(0);
  uint16_t fadeIn = 0;
  bool pending = true;
  uint32_t tickMs = millis();
#if KC_API
  /* An owner's game (kc.h) ends the match with win() or lose(): the frames go on a moment
     (MATCH_LINGER_MS), its number still sent, so the other board hears the news and ends too;
     the link ending meanwhile (the other done first) is no loss. */
  uint8_t matchEnd = GAME_ON;
  uint32_t matchAt = 0;
#endif
  input::flush();
  for (;;) {
    input::poll();
    usblink::poll();  // the USB link: "err busy" (usblink.h)
    radioPass();
    link::State st = link::state();
#if KC_API
    if (matchEnd != GAME_ON && (st == link::ENDED || st == link::OFF || millis() - matchAt >= MATCH_LINGER_MS)) {
      display::setFade(256);
      return matchEnd == GAME_WIN ? S_MATCH_WON : S_MATCH_LOST;
    }
#endif
    if (st == link::ENDED || st == link::OFF) {
      display::setFade(256);
      return link::endReason() == link::END_PEER_LEFT ? S_PEER_LEFT : S_LOST;
    }
    if (input::exitHold() || twoLeaveAsked) return S_LEFT;
    if (link::tick()) {
      uint8_t r = board.tick(link::board(), g, localPad());
      if (fadeIn < 256) {
        fadeIn = (uint16_t)(fadeIn + 32);
        display::setFade(fadeIn);
      }
      pending = true;
      tickMs = millis();
      if (r == GAME_LEAVE) return S_LEFT;
#if KC_API
      if ((g.flags & GF_KC) && (r == GAME_WIN || r == GAME_LOSE) && matchEnd == GAME_ON) {
        matchEnd = r;
        matchAt = millis();
      }
#endif
    }
    if (pending && (linkSpares(FLUSH_SPARE_US) || millis() - tickMs >= FLUSH_LATEST_MS)) {
      drawTimed();
      if (input::exitFrozen()) drawExitBar(input::exitProgress());
      flushTimed();
      pending = false;
    }
  }
}

static const char MSG_NO_RADIO[] PROGMEM = "NO RADIO";
static const char MSG_LOST[] PROGMEM = "LINK LOST";
static const char MSG_LEFT[] PROGMEM = "THE OTHER LEFT";

void runTwo(const GameDef& g) {
  claimPool(g);  // the sessions (a rematch too) keep the game's pool between them
#if KC_API
  /* A game file for two pairs only with a board running the same game file (by its name). */
  twoLink.game = (g.flags & GF_KC) ? kc::linkGame() : (uint8_t)(TWO_GAME_BASE + g.twoId);
#else
  twoLink.game = (uint8_t)(TWO_GAME_BASE + g.twoId);
#endif
  twoLeaveAsked = false;
  for (;;) {
    uint8_t p = pairing();
    if (p != PAIR_SESSION) {
      link::end();
      radioDone();
      ui = TWO_UI_END;
      if (p == PAIR_NO_RADIO) {
        scrollP(MSG_NO_RADIO);
      } else if (p == PAIR_GAVE_UP) {
        display::setFade(256);
        showFaceP(KeyChaininoSadFace, 700);
      } else {
        leaveCue();
      }
      twoLeaveAsked = false;
      ui = TWO_UI_NONE;
      return;
    }
    uint8_t s = session(g);
    linkOff();  // BYE (if we're the one leaving), radio off: before anything slow
    ui = TWO_UI_END;
    if (onLeave) {  // the game's save (a record), the radio off
      onLeave();
      onLeave = nullptr;
    }
    if (s == S_LEFT) {
      leaveCue();
      twoLeaveAsked = false;
      ui = TWO_UI_NONE;
      return;
    }
#if KC_API
    if (s == S_MATCH_WON || s == S_MATCH_LOST) {  // an owner's game: its tune and the face, then a rematch
      bool won = s == S_MATCH_WON;
      kc::endTune(won);
      for (uint8_t i = 0; i < 4; i++) {
        gfx::invert();
        display::flush();
        wait(110);
      }
      fadeTo(0, 300);
      gfx::clear();
      display::flush();
      display::setFade(256);
      showFaceP(won ? KeyChaininoFace : KeyChaininoSadFace, 900);
      if (won) scrollP(PSTR("YOU WIN"));
      continue;  // the pairing screen: A on both, another match; B, the menu
    }
#endif
    /* Lost, or the other left: say so, then the pairing screen again (A on
       both: a rematch; B: the menu). */
    sound::stop();
    display::setFade(256);
    scrollP(s == S_PEER_LEFT ? MSG_LEFT : MSG_LOST);
  }
}

}  // namespace engine

#endif  // KC_RADIO
