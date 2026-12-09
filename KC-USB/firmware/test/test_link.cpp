/*
 * test_link.cpp — the two-player link (link.h) between boards on the
 * simulated air (air.h): discovery, the RSSI pick, pairing, the call, the
 * session's frames, loss, bursts, clock skew, busy main loops, the end.
 *
 * Each board runs a main loop like the firmware's: it wakes at least
 * every gapMaxUs (the scan's interrupts wake WFI at least every 1 ms) and
 * at once on a radio event (the radio's interrupt), and after each
 * tick() it is busy for busyUs (the game's step and flush()). A pretend
 * game puts its frame number in the bytes it sends; the other board
 * checks each one that arrives.
 */
#include "air.h"
#include "link.h"
#include "tests.h"

namespace {

struct Sb {
  air::Board* phy = nullptr;
  link::Core core;
  uint64_t nextLoop = 0, busyUntil = 0;
  uint32_t busyUs = 1200;
  uint32_t gapMaxUs = 1000;
  bool autoConfirm = false;
  bool sleeps = false;  // the loop idles to the link's deadline (Core::idleUs), as the radio's loops on the chip
  uint32_t passes = 0;
  int code = -1;
  uint32_t ticks = 0, tickRepeats = 0;
  uint16_t lastTick = 0;
  bool anyTick = false;
  uint32_t ins = 0, badIns = 0, backIns = 0;
  uint16_t lastIn = 0;
  bool anyIn = false;
  uint8_t chMin = 255, chMax = 0;  // the channels its radio used in a session
  bool usedAdvAa = false;
};

Sb sb[6];
int nb;
uint32_t lr = 1;
air::Board* phone;  // a listener that runs no link: its loop only listens again (rphy_service)

uint32_t lrnd(uint32_t m) {
  lr ^= lr << 13;
  lr ^= lr >> 17;
  lr ^= lr << 5;
  return m ? lr % m : 0;
}

link::Config cfg() {
  link::Config c;
  c.game = 7;
  return c;
}

void setup(int n, uint32_t seed) {
  air::reset(seed);
  phone = nullptr;
  lr = seed * 2654435761u + 1;
  nb = n;
  for (int i = 0; i < n; i++) {
    sb[i] = Sb();
    sb[i].phy = air::add(seed * 16 + (uint32_t)i + 1);
    sb[i].phy->offsetUs = lrnd(1000000000);
  }
}

void beginAll(const link::Config& c, bool autoConfirm = true) {
  for (int i = 0; i < nb; i++) {
    air::use(sb[i].phy);
    sb[i].core.begin(c);
    sb[i].autoConfirm = autoConfirm;
  }
}

void loopOnce(Sb& b, uint64_t now) {
  air::use(b.phy);
  b.core.service();
  if (b.autoConfirm && b.core.state() == link::SEARCH) {
    uint32_t id;
    int8_t r;
    if (b.core.candidate(id, r)) {
      b.code = b.core.code();
      b.core.confirm();
    }
  }
  link::State st = b.core.state();
  if (st == link::SESSION && b.phy->state == RPHY_RX) {
    if (b.phy->channel < b.chMin) b.chMin = b.phy->channel;
    if (b.phy->channel > b.chMax) b.chMax = b.phy->channel;
    if (b.phy->aa == radio::ADV_AA) b.usedAdvAa = true;
  }
  if (b.core.tick()) {
    uint16_t f = b.core.frame();
    if (b.anyTick && (int16_t)(f - b.lastTick) <= 0) b.tickRepeats++;
    b.anyTick = true;
    b.lastTick = f;
    b.ticks++;
    uint8_t out[link::PAYLOAD_MAX];
    for (uint8_t i = 0; i < sizeof(out); i++) out[i] = (uint8_t)(f * 31 + i * 7 + (b.core.isHost() ? 1 : 2));
    out[0] = (uint8_t)f;
    out[1] = b.core.isHost() ? 0xAA : 0xBB;
    b.core.setOut(out, sizeof(out));
    b.busyUntil = now + b.busyUs;
  }
  uint8_t in[link::PAYLOAD_MAX];
  uint8_t len;
  uint16_t from;
  if (b.core.takeIn(in, len, from)) {
    b.ins++;
    if (b.anyIn && (int16_t)(from - b.lastIn) <= 0) b.backIns++;
    b.anyIn = true;
    b.lastIn = from;
    if (len == link::PAYLOAD_MAX) {
      bool hostSent = !b.core.isHost();  // what the other board is
      uint8_t f = in[0];
      bool ok = in[1] == (hostSent ? 0xAA : 0xBB);
      for (uint8_t i = 2; i < len; i++) ok = ok && in[i] == (uint8_t)(f * 31 + i * 7 + (hostSent ? 1 : 2));
      /* The host's bytes from its tick for frame n go out in frame n; the
         guest's from its tick for frame k in its answer to frame k + 1 or
         later. */
      uint8_t lag = (uint8_t)((uint8_t)from - f);
      if (hostSent) ok = ok && lag == 0;
      else ok = ok && lag >= 1 && lag <= 5;
      if (!ok) b.badIns++;
    }
  }
}

void runFor(uint64_t us) {
  uint64_t until = air::now() + us;
  while (air::now() < until) {
    uint64_t t = until;
    for (int i = 0; i < nb; i++) {
      Sb& b = sb[i];
      uint64_t due = b.nextLoop;
      if (b.phy->wakeAt < due) due = b.phy->wakeAt;
      if (due < b.busyUntil) due = b.busyUntil;
      if (due < t) t = due;
    }
    uint64_t e = air::nextEvent();
    if (e < t) t = e;
    if (phone && phone->wakeAt < t) t = phone->wakeAt;
    if (t < air::now()) t = air::now();
    air::advanceTo(t);
    uint64_t now = air::now();
    if (phone && phone->wakeAt <= now) {
      phone->wakeAt = air::NEVER;
      air::use(phone);
      rphy_service();
    }
    for (int i = 0; i < nb; i++) {
      Sb& b = sb[i];
      if (now < b.busyUntil) continue;
      if (b.nextLoop > now && b.phy->wakeAt > now) continue;
      b.phy->wakeAt = air::NEVER;
      loopOnce(b, now);
      b.passes++;
      uint32_t wait = 0;
      if (b.sleeps) {  // idleFor(idleUs()): the first interrupt after it, up to gapMaxUs later
        air::use(b.phy);
        wait = b.core.idleUs();
      }
      b.nextLoop = now + wait + 20 + lrnd(b.gapMaxUs);
    }
  }
}

bool all(link::State s) {
  for (int i = 0; i < nb; i++)
    if (sb[i].core.state() != s) return false;
  return true;
}

/* Run until every board is in s, at most maxUs; returns the time taken. */
uint64_t runUntil(link::State s, uint64_t maxUs) {
  uint64_t t0 = air::now();
  while (!all(s) && air::now() - t0 < maxUs) runFor(10000);
  return air::now() - t0;
}

/* A board's Core, with its radio in use: what reads the radio's clock
   (peerCount, peerConfirmed, quietMs, clearStats) must read that board's. */
link::Core& on(int i) {
  air::use(sb[i].phy);
  return sb[i].core;
}

void clearCounters() {
  for (int i = 0; i < nb; i++) {
    on(i).clearStats();  // reads that board's radio clock (a listen still on counts from now)
    sb[i].ticks = sb[i].ins = sb[i].badIns = sb[i].backIns = sb[i].tickRepeats = sb[i].passes = 0;
    sb[i].phy->rxOnUs = sb[i].phy->txOnUs = 0;
    sb[i].chMin = 255;
    sb[i].chMax = 0;
    sb[i].usedAdvAa = false;
  }
}

double lossPct(const Sb& b) {
  const link::Stats& s = b.core.stats();
  return s.frames ? 100.0 * s.missed / s.frames : 100.0;
}

int hostOf() {
  for (int i = 0; i < nb; i++)
    if (sb[i].core.isHost()) return i;
  return -1;
}

}  // namespace

KC_TEST(link_pairs_and_plays) {
  setup(2, 1);
  beginAll(cfg());
  uint64_t took = runUntil(link::SESSION, 5000000);
  CHECK(all(link::SESSION), "both in a session (states %d, %d)", on(0).state(), on(1).state());
  CHECK(took < 3000000, "paired in %llu ms", (unsigned long long)(took / 1000));
  CHECK(sb[0].code == sb[1].code && sb[0].code >= 0 && sb[0].code <= 99, "the same code on both: %d, %d", sb[0].code,
        sb[1].code);
  int h = hostOf();
  CHECK(h >= 0 && on(1 - h).isHost() == false, "exactly one host");
  if (h < 0) return;
  CHECK(on(h).myId() > on(1 - h).myId(), "the larger id hosts");
  CHECK(on(h).peer() == on(1 - h).myId() && on(1 - h).peer() == on(h).myId(), "each names the other");

  clearCounters();
  runFor(10000000);
  for (int i = 0; i < 2; i++) {
    const link::Stats& s = on(i).stats();
    CHECK(sb[i].ticks >= 495 && sb[i].ticks <= 505, "board %d: %u ticks in 10 s at 50 Hz", i, sb[i].ticks);
    CHECK(s.missed == 0, "board %d: %u frames missed on a clean air", i, s.missed);
    CHECK(sb[i].ins >= 490 && sb[i].badIns == 0 && sb[i].backIns == 0, "board %d: %u bytes in, %u bad, %u backwards", i,
          sb[i].ins, sb[i].badIns, sb[i].backIns);
    CHECK(sb[i].tickRepeats == 0, "board %d: a frame ticked twice", i);
    CHECK(s.rssi >= -43 && s.rssi <= -37 && s.peerRssi >= -43 && s.peerRssi <= -37, "board %d: rssi %d / %d", i, s.rssi,
          s.peerRssi);
  }
  const link::Stats& hs = on(h).stats();
  uint32_t rtt = hs.rttN ? hs.rttSum / hs.rttN : 0;
  /* both sends' start-up (0.4 ms each), two frames on air, the guest's 0.5
     ms and its main loop's lateness */
  CHECK(rtt >= 1700 && rtt <= 3000 && hs.rttMax < 3500, "round trip %u us average, %u max", rtt, hs.rttMax);
  CHECK(sb[0].chMin >= 10 && sb[0].chMax <= 36 && !sb[0].usedAdvAa, "PLAN_DATA: data channels %u-%u, own address",
        sb[0].chMin, sb[0].chMax);
}

KC_TEST(link_picks_the_nearest) {
  /* A and B held together, C a neighbour's KC across the table. */
  setup(3, 2);
  air::setRssi(sb[0].phy, sb[1].phy, -40);
  air::setRssi(sb[0].phy, sb[2].phy, -58);
  air::setRssi(sb[1].phy, sb[2].phy, -57);
  beginAll(cfg(), false);
  runFor(3000000);
  uint32_t id;
  int8_t r;
  CHECK(on(0).candidate(id, r) && id == on(1).myId(), "A picks B");
  CHECK(r >= -42 && r <= -38, "at about -40 dBm, the mean of 4: %d", r);
  CHECK(on(1).candidate(id, r) && id == on(0).myId(), "B picks A");
  CHECK(!on(2).candidate(id, r), "C, 17 dB further, picks nobody");
  CHECK(on(0).peerCount() == 2, "A hears both: %u", on(0).peerCount());
  CHECK(on(0).code() == on(1).code(), "A and B show the same code");

  /* Two KCs about as close: nobody is picked until one moves away. */
  setup(3, 3);
  air::setRssi(sb[0].phy, sb[1].phy, -40);
  air::setRssi(sb[0].phy, sb[2].phy, -43);
  air::setRssi(sb[1].phy, sb[2].phy, -60);
  beginAll(cfg(), false);
  uint32_t picks = 0;
  for (int i = 0; i < 300; i++) {
    runFor(10000);
    if (on(0).candidate(id, r)) picks++;
  }
  CHECK(picks == 0, "3 dB apart: A picked someone %u times in 3 s", picks);
  air::setRssi(sb[0].phy, sb[2].phy, -60);
  runFor(3000000);
  CHECK(on(0).candidate(id, r) && id == on(1).myId(), "C moved away: A picks B");

  /* A KC of another game is never picked. */
  setup(2, 4);
  link::Config other = cfg();
  other.game = 8;
  air::use(sb[0].phy);
  on(0).begin(cfg());
  air::use(sb[1].phy);
  on(1).begin(other);
  runFor(3000000);
  CHECK(!on(0).candidate(id, r) && !on(1).candidate(id, r), "different games: no candidate");
  CHECK(on(0).peerCount() == 1, "but it is heard");
}

KC_TEST(link_far_kc_never_paired) {
  setup(2, 5);
  air::setRssi(sb[0].phy, sb[1].phy, -80);  // under nearDbm (-70 since 2026-11-20)
  beginAll(cfg());
  runFor(5000000);
  CHECK(all(link::SEARCH), "-80 dBm: still searching (%d, %d)", on(0).state(), on(1).state());
  uint32_t id;
  int8_t r;
  CHECK(!on(0).candidate(id, r), "no candidate");
  air::use(sb[0].phy);
  on(0).confirm();
  CHECK(on(0).state() == link::SEARCH, "confirm() with no candidate does nothing");
}

KC_TEST(link_needs_both_confirmations) {
  setup(2, 6);
  beginAll(cfg(), false);
  sb[0].autoConfirm = true;
  runFor(3000000);
  CHECK(on(0).state() == link::CONFIRMED && on(1).state() == link::SEARCH, "A waits, B searches (%d, %d)",
        on(0).state(), on(1).state());
  air::use(sb[1].phy);
  CHECK(on(1).peerConfirmed(), "B knows A chose it");
  CHECK(!on(0).peerConfirmed(), "A knows B hasn't");
  sb[1].autoConfirm = true;
  uint64_t took = runUntil(link::SESSION, 3000000);
  CHECK(all(link::SESSION), "B pressed A too: session");
  CHECK(took < 1500000, "within %llu ms of B's press", (unsigned long long)(took / 1000));

  /* cancel() goes back to the search. */
  setup(2, 7);
  beginAll(cfg(), false);
  sb[0].autoConfirm = true;
  runFor(3000000);
  air::use(sb[0].phy);
  on(0).cancel();
  sb[0].autoConfirm = false;
  runFor(500000);
  CHECK(on(0).state() == link::SEARCH, "cancelled: searching again");
  air::use(sb[1].phy);
  CHECK(!on(1).peerConfirmed(), "and B sees it no longer chosen");
}

KC_TEST(link_survives_loss) {
  setup(2, 8);
  air::setLoss(200);
  beginAll(cfg());
  runUntil(link::SESSION, 8000000);
  CHECK(all(link::SESSION), "paired with 20%% of packets lost");
  clearCounters();
  runFor(20000000);
  CHECK(all(link::SESSION), "still in the session after 20 s (%d, %d)", on(0).state(), on(1).state());
  int h = hostOf();
  if (h < 0) return;
  double hl = lossPct(sb[h]), gl = lossPct(sb[1 - h]);
  /* The guest misses a frame when the host's packet is lost (20 %); the
     host when either packet is (1 - 0.8 x 0.8 = 36 %). */
  CHECK(gl > 15 && gl < 25, "guest's frames missed %.1f%%", gl);
  CHECK(hl > 29 && hl < 43, "host's frames missed %.1f%%", hl);
  for (int i = 0; i < 2; i++) {
    CHECK(sb[i].ticks >= 995 && sb[i].ticks <= 1005, "board %d: %u ticks in 20 s, lost frames or not", i, sb[i].ticks);
    CHECK(sb[i].badIns == 0 && sb[i].backIns == 0 && sb[i].tickRepeats == 0, "board %d: %u bad, %u backwards, %u repeats", i,
          sb[i].badIns, sb[i].backIns, sb[i].tickRepeats);
  }
  air::setLoss(0);
}

KC_TEST(link_bursts_and_lost) {
  setup(2, 9);
  beginAll(cfg());
  runUntil(link::SESSION, 5000000);
  CHECK(all(link::SESSION), "paired");
  uint64_t t0 = air::now();
  air::blackout(t0 + 100000, t0 + 700000);  // 0.6 s of nothing
  runFor(2000000);
  CHECK(all(link::SESSION), "a 0.6 s blackout: the session goes on");
  clearCounters();
  runFor(1000000);
  CHECK(on(0).stats().missed == 0 && on(1).stats().missed == 0, "and is clean again after it");

  t0 = air::now();
  air::blackout(t0 + 100000, t0 + 3000000);  // 2.9 s
  uint64_t lostAt[2] = {0, 0};
  while (air::now() - t0 < 2500000) {
    runFor(5000);
    for (int i = 0; i < 2; i++)
      if (!lostAt[i] && on(i).state() == link::ENDED) lostAt[i] = air::now() - t0 - 100000;
  }
  for (int i = 0; i < 2; i++) {
    CHECK(on(i).state() == link::ENDED && on(i).endReason() == link::END_LOST, "board %d: link lost (%d, %d)", i,
          on(i).state(), on(i).endReason());
    CHECK(lostAt[i] >= 950000 && lostAt[i] <= 1150000, "board %d: noticed %llu ms into the silence", i,
          (unsigned long long)(lostAt[i] / 1000));
    CHECK(sb[i].phy->state == RPHY_OFF, "board %d: radio off", i);
  }
}

KC_TEST(link_clock_skew) {
  setup(2, 10);
  sb[0].phy->skewPpm = 150;
  sb[1].phy->skewPpm = -150;
  beginAll(cfg());
  runUntil(link::SESSION, 5000000);
  CHECK(all(link::SESSION), "paired with clocks 300 ppm apart");
  clearCounters();
  runFor(30000000);
  for (int i = 0; i < 2; i++)
    CHECK(on(i).stats().missed == 0, "board %d: %u frames missed in 30 s", i, on(i).stats().missed);
  int h = hostOf();
  if (h >= 0)
    CHECK(sb[h].ticks >= 1495 && sb[h].ticks <= 1505 && sb[1 - h].ticks + 2 >= sb[h].ticks, "ticks %u / %u", sb[h].ticks,
          sb[1 - h].ticks);
}

KC_TEST(link_loops_sleep_to_the_deadlines) {
  /* 2026-11-20: the radio's loops idle to the link's next deadline
     (Core::idleUs()) and wake at once only for the radio, instead of at
     every scan interrupt; each still wakes up to 1 ms past its time. The
     link must keep every frame, on a clean air and with a heavy game. */
  for (uint32_t busy : {1200u, 2600u}) {
    setup(2, 31 + busy);
    for (int i = 0; i < 2; i++) {
      sb[i].sleeps = true;
      sb[i].busyUs = busy;
    }
    beginAll(cfg());
    uint64_t took = runUntil(link::SESSION, 5000000);
    CHECK(all(link::SESSION), "paired (step %u us)", busy);
    CHECK(took < 3000000, "in %llu ms", (unsigned long long)(took / 1000));
    clearCounters();
    runFor(10000000);
    int h = hostOf();
    if (h < 0) return;
    for (int i = 0; i < 2; i++) {
      const link::Stats& s = on(i).stats();
      CHECK(sb[i].ticks >= 495 && sb[i].ticks <= 505, "board %d: %u ticks in 10 s", i, sb[i].ticks);
      CHECK(s.missed == 0, "board %d: %u frames missed (step %u us)", i, s.missed, busy);
      CHECK(sb[i].ins >= 490 && sb[i].badIns == 0 && sb[i].backIns == 0, "board %d: %u in, %u bad", i, sb[i].ins,
            sb[i].badIns);
      CHECK(sb[i].passes < 10000, "board %d: %u passes in 10 s (the loop idles)", i, sb[i].passes);
    }
    const link::Stats& hs = on(h).stats();
    const link::Stats& gs = on(1 - h).stats();
    CHECK(hs.lateMax < 1500 && hs.lateSkips == 0, "the host's sends at most %u us late, %u skipped", hs.lateMax,
          hs.lateSkips);
    CHECK(gs.replyLate == 0 && gs.replyDelayMax < 1600, "the guest's answers in time (%u late, %u us at most)",
          gs.replyLate, gs.replyDelayMax);
    uint32_t rtt = hs.rttN ? hs.rttSum / hs.rttN : 0;
    CHECK(rtt >= 1700 && rtt <= 3000 && hs.rttMax < 3500, "round trip %u us, %u max", rtt, hs.rttMax);
    printf("  (step %u us: passes a second host %u, guest %u; host late %u us at most, guest answers %u us)\n", busy,
           sb[h].passes / 10, sb[1 - h].passes / 10, hs.lateMax, gs.replyDelayMax);
  }
}

KC_TEST(link_busy_main_loops) {
  setup(2, 11);
  sb[0].busyUs = sb[1].busyUs = 2600;  // a heavy game step after each tick
  beginAll(cfg());
  runUntil(link::SESSION, 5000000);
  CHECK(all(link::SESSION), "paired");
  clearCounters();
  runFor(10000000);
  for (int i = 0; i < 2; i++)
    CHECK(lossPct(sb[i]) < 1.0, "board %d: %.2f%% missed with a 2.6 ms game step", i, lossPct(sb[i]));
  int h = hostOf();
  if (h >= 0) {
    const link::Stats& s = on(h).stats();
    CHECK(s.lateMax < 1500, "the host's sends at most %u us late", s.lateMax);
    CHECK(s.lateSkips == 0, "none skipped");
  }
  /* Now one 3 ms stall every 100 ms on top: a few frames, never the link. */
  for (int k = 0; k < 50; k++) {
    runFor(97000);
    sb[k & 1].busyUntil = air::now() + 3000;
  }
  CHECK(all(link::SESSION), "stalls don't end the session");
}

KC_TEST(link_end_tells_the_other) {
  for (int who = 0; who < 2; who++) {
    setup(2, 12 + (uint32_t)who);
    beginAll(cfg());
    runUntil(link::SESSION, 5000000);
    CHECK(all(link::SESSION), "paired");
    int h = hostOf();
    if (h < 0) return;
    int ender = who == 0 ? h : 1 - h, other = 1 - ender;
    air::use(sb[ender].phy);
    on(ender).end();
    CHECK(on(ender).state() == link::LEAVING, "%s leaving", who ? "guest" : "host");
    runFor(150000);
    CHECK(on(ender).state() == link::ENDED && on(ender).endReason() == link::END_LOCAL, "%s ended (%d, %d)",
          who ? "guest" : "host", on(ender).state(), on(ender).endReason());
    CHECK(on(other).state() == link::ENDED && on(other).endReason() == link::END_PEER_LEFT,
          "the other heard it left (%d, %d)", on(other).state(), on(other).endReason());
    CHECK(sb[0].phy->state == RPHY_OFF && sb[1].phy->state == RPHY_OFF, "both radios off");
  }
}

KC_TEST(link_call_survives_loss) {
  /* The call and its answer cross a lossy air; the guest may move to the
     session's channels while the host never heard it. */
  int ok = 0;
  for (uint32_t seed = 20; seed < 30; seed++) {
    setup(2, seed);
    air::setLoss(400);
    beginAll(cfg());
    runUntil(link::SESSION, 10000000);
    if (all(link::SESSION)) ok++;
  }
  CHECK(ok == 10, "with 40%% loss, %d of 10 pairs got into a session within 10 s", ok);
  air::setLoss(0);
}

KC_TEST(link_plan_adv_and_25hz) {
  setup(2, 31);
  link::Config c = cfg();
  c.plan = link::PLAN_ADV;
  c.periodUs = 40000;
  beginAll(c);
  runUntil(link::SESSION, 5000000);
  CHECK(all(link::SESSION), "paired on the advertising channels");
  clearCounters();
  runFor(10000000);
  for (int i = 0; i < 2; i++) {
    CHECK(on(i).stats().missed == 0, "board %d: %u missed", i, on(i).stats().missed);
    CHECK(sb[i].ticks >= 248 && sb[i].ticks <= 252, "board %d: %u ticks in 10 s at 25 Hz", i, sb[i].ticks);
    CHECK(sb[i].chMin >= 37 && sb[i].chMax <= 39 && sb[i].usedAdvAa, "board %d: channels %u-%u", i, sb[i].chMin,
          sb[i].chMax);
  }
}

KC_TEST(link_off_and_again) {
  setup(2, 32);
  beginAll(cfg(), false);
  runFor(1000000);
  air::use(sb[0].phy);
  on(0).end();
  CHECK(on(0).state() == link::OFF && sb[0].phy->state == RPHY_OFF, "end() while searching: off at once");
  runFor(500000);
  on(0).begin(cfg());
  sb[0].autoConfirm = sb[1].autoConfirm = true;
  runUntil(link::SESSION, 5000000);
  CHECK(all(link::SESSION), "begin() again: pairs as before");
}

KC_TEST(link_two_pairs_side_by_side) {
  setup(4, 33);
  air::setRssi(sb[0].phy, sb[1].phy, -39);
  air::setRssi(sb[2].phy, sb[3].phy, -41);
  for (int a = 0; a < 2; a++)
    for (int b = 2; b < 4; b++) air::setRssi(sb[a].phy, sb[b].phy, -60);
  beginAll(cfg());
  runUntil(link::SESSION, 6000000);
  CHECK(all(link::SESSION), "both pairs in a session");
  CHECK(on(0).peer() == on(1).myId() && on(2).peer() == on(3).myId(), "with the right partners");
  clearCounters();
  runFor(10000000);
  for (int i = 0; i < 4; i++) CHECK(lossPct(sb[i]) < 8, "board %d: %.1f%% missed next to another pair", i, lossPct(sb[i]));
  CHECK(all(link::SESSION), "both still on");
}

KC_TEST(link_phone_sees_discovery_not_the_session) {
  setup(3, 34);  // board 2 plays a phone listening on 37
  phone = sb[2].phy;
  air::use(phone);
  rphy_on(0);
  rphy_rx(37, radio::ADV_AA, radio::PHY_1M);
  nb = 2;  // the phone runs no link, only its listening
  beginAll(cfg(), false);
  runFor(1000000);
  uint32_t heardSearching = sb[2].phy->stats.frames + sb[2].phy->stats.overflow;  // nobody drains its ring
  CHECK(heardSearching >= 10, "a phone on 37 hears the HELLOs: %u in 1 s", heardSearching);
  sb[0].autoConfirm = sb[1].autoConfirm = true;
  runUntil(link::SESSION, 5000000);
  runFor(500000);
  uint32_t before = sb[2].phy->stats.frames + sb[2].phy->stats.overflow;
  runFor(5000000);
  uint32_t after = sb[2].phy->stats.frames + sb[2].phy->stats.overflow;
  CHECK(after == before, "nothing of the session on 37 (%u packets)", after - before);
}

KC_TEST(link_radio_time_for_the_current) {
  setup(2, 35);
  beginAll(cfg(), false);
  runFor(500000);
  for (int i = 0; i < 2; i++) sb[i].phy->rxOnUs = sb[i].phy->txOnUs = 0;
  runFor(5000000);
  double searchDuty = (sb[0].phy->rxOnUs + sb[0].phy->txOnUs) / 50000.0;
  /* A search listens all the time, as a confirmed board does (since 2026-11-13: the 50 ms deaf
     time of each period made the LEDs flash on a coin cell). */
  CHECK(searchDuty > 95 && searchDuty < 102, "searching: radio on %.0f%% of the time", searchDuty);
  sb[0].autoConfirm = sb[1].autoConfirm = true;
  runUntil(link::SESSION, 5000000);
  clearCounters();
  runFor(10000000);
  int h = hostOf();
  if (h < 0) return;
  double hd = (sb[h].phy->rxOnUs + sb[h].phy->txOnUs) / 100000.0;
  double gd = (sb[1 - h].phy->rxOnUs + sb[1 - h].phy->txOnUs) / 100000.0;
  /* Measured here 12 % (host) and 14 % (guest) at 50 Hz,
     with main loops that wake at most 1 ms late and a send that takes 0.4 ms
     to start (as on the chip). */
  CHECK(hd < 14, "session host: radio on %.1f%% (%.2f mA at 7.3 mA)", hd, hd * 0.073);
  CHECK(gd < 17, "session guest: radio on %.1f%% (%.2f mA at 7.3 mA)", gd, gd * 0.073);
  const link::Stats& gs = on(1 - h).stats();
  CHECK(gs.earlyN > 400, "the guest's listening before each frame is measured");
  if (getenv("KC_LINK_DUTY"))
    printf("  duty: search %.1f%%, host %.1f%%, guest %.1f%%, guest early %u us avg\n", searchDuty, hd, gd,
           gs.earlyN ? gs.earlySum / gs.earlyN : 0);
}

KC_TEST(link_one_close_reading_isnt_near) {
  /* Two boards, 2026-11-12: at 1 m most HELLOs read -55..-61 dBm, one -50; a
     single reading made a candidate. Now the mean of the last 4 decides.
     Since 2026-11-20 the threshold is -70: a KC 10 dB under it, one odd
     reading 25 dB stronger. */
  const int8_t far = (int8_t)(cfg().nearDbm - 10), odd = (int8_t)(cfg().nearDbm + 15);
  setup(2, 36);
  air::setRssi(sb[0].phy, sb[1].phy, far);
  beginAll(cfg(), false);
  uint32_t picks = 0;
  for (int k = 0; k < 10; k++) {
    runFor(470000);
    air::setRssi(sb[0].phy, sb[1].phy, odd);  // one burst heard close
    runFor(30000);
    air::setRssi(sb[0].phy, sb[1].phy, far);
    for (int i = 0; i < 2; i++) {
      uint32_t id;
      int8_t r;
      if (on(i).candidate(id, r)) picks++;
    }
  }
  CHECK(picks == 0, "a KC under the threshold with an odd close reading: picked %u times", picks);
  air::setRssi(sb[0].phy, sb[1].phy, -40);
  runFor(1500000);
  uint32_t id;
  int8_t r;
  CHECK(on(0).candidate(id, r) && on(1).candidate(id, r), "held together: picked");
}

/* The radio's ring (radio_phy.h, RPHY_RING): the radio hears one frame a listen and listens again only from the
   loop, which takes every frame the ring holds in the pass that listens again (link::Core::service()), so frames
   don't pile up. Here a pass takes no time, so one waits at most; on the chip a second can end while the scan's
   interrupt holds the pass (0.3-0.4 ms), rarely (tennis_pair.mjs --crowd: about once in 10,000 HELLOs), and
   three slots hold two. A loop that took frames less often than it listens would leave two here (tried: every
   other pass). Checked on the busiest scenes the link has: six boards searching in one room, then a session
   with heavy game steps, late timestamps and 25 ms stalls (a flash write). */
KC_TEST(link_ring_one_frame_waits_at_most) {
  setup(6, 41);
  air::setJitter(120, 30);
  beginAll(cfg(), false);  // nobody confirms: six searching, every HELLO heard by five
  runFor(3000000);
  for (int i = 0; i < 6; i++)
    CHECK(sb[i].phy->stats.frames > 50 && sb[i].phy->stats.overflow == 0 && sb[i].phy->ringMost <= 1,
          "searching: board %d heard %u, at most %u waiting, %u dropped", i, sb[i].phy->stats.frames, sb[i].phy->ringMost,
          sb[i].phy->stats.overflow);

  setup(2, 43);
  air::setJitter(120, 30);
  sb[0].busyUs = sb[1].busyUs = 2600;
  beginAll(cfg());
  runUntil(link::SESSION, 5000000);
  CHECK(all(link::SESSION), "paired");
  for (int k = 0; k < 20; k++) {
    runFor(250000);
    sb[k & 1].busyUntil = air::now() + 25000;
  }
  for (int i = 0; i < 2; i++)
    CHECK(sb[i].phy->stats.overflow == 0 && sb[i].phy->ringMost <= 1, "session: board %d at most %u waiting, %u dropped", i,
          sb[i].phy->ringMost, sb[i].phy->stats.overflow);
}

KC_TEST(link_survives_usb_like_stalls) {
  /* The first radio test firmware held its main loop 20-30 ms for each USB
     packet (the Mac takes one about every 20-30 ms): the host skipped most
     frames. The test firmware no longer waits; the link must still live
     through such a stall now and then (a game's flash write is one). */
  setup(2, 37);
  beginAll(cfg());
  runUntil(link::SESSION, 5000000);
  CHECK(all(link::SESSION), "paired");
  clearCounters();
  for (int k = 0; k < 20; k++) {
    runFor(500000);
    sb[k & 1].busyUntil = air::now() + 25000;  // one board away 25 ms, every half second
  }
  CHECK(all(link::SESSION), "25 ms stalls twice a second: the session goes on");
  for (int i = 0; i < 2; i++) CHECK(lossPct(sb[i]) < 10, "board %d: %.1f%% missed", i, lossPct(sb[i]));
}

KC_TEST(link_guest_fallback_ends_when_the_host_gave_up) {
  /* Two boards, 2026-11-12: the guest answered the call, the host never heard
     it (its loop was away) and gave up; the guest, back in CONFIRMED to
     listen for the call again, stayed there for minutes, its wait kept
     alive by the HELLOs of the host searching again (not confirmed), and
     the pair never formed again. Now the host's first such HELLO ends the
     guest's wait (LOST); a call that never comes again ends it after
     JOIN_TIMEOUT_US. */
  for (int part = 0; part < 2; part++) {
    bool ok = false;
    for (uint32_t seed = 40; seed < 60 && !ok; seed++) {
      setup(2, seed);
      beginAll(cfg());
      /* Until the guest has taken the call (SESSION) and the host hasn't heard its answer yet (JOINING). */
      int h = -1;
      for (int k = 0; k < 100000; k++) {
        runFor(100);
        h = hostOf();
        if (h >= 0 && on(1 - h).state() == link::SESSION) break;
      }
      if (h < 0 || on(1 - h).state() != link::SESSION || on(h).state() != link::JOINING) continue;
      ok = true;
      int g = 1 - h;
      on(h).end();  // the host gives the call up: off, no BYE
      sb[h].autoConfirm = sb[g].autoConfirm = false;
      runFor(400000);
      CHECK(on(g).state() == link::CONFIRMED, "part %d: the guest heard nothing more: back to listening for the call (%d)",
            part, on(g).state());
      if (part == 0) {
        on(h).begin(cfg());  // the host searches again (the radio test does so 3 s after an end)
        runFor(800000);
        CHECK(on(h).state() == link::SEARCH, "the host searches (%d)", on(h).state());
        CHECK(on(g).state() == link::ENDED && on(g).endReason() == link::END_LOST,
              "its first HELLOs end the guest's wait (state %d, why %d)", on(g).state(), on(g).endReason());
        on(g).begin(cfg());
        sb[h].autoConfirm = sb[g].autoConfirm = true;
        runUntil(link::SESSION, 5000000);
        CHECK(all(link::SESSION), "both press again: the pair forms again (%d, %d)", on(0).state(), on(1).state());
      } else {
        runFor(5200000);  // no host any more
        CHECK(on(g).state() == link::ENDED && on(g).endReason() == link::END_LOST,
              "no call for JOIN_TIMEOUT_US: the guest's wait ends (state %d, why %d)", on(g).state(), on(g).endReason());
        CHECK(sb[g].phy->state == RPHY_OFF, "its radio off");
      }
    }
    CHECK(ok, "part %d: a seed where the guest took the call before the host heard its answer", part);
  }
}

KC_TEST(link_radio_time_counts_open_listens) {
  /* Confirmed, a board listens nearly all the time: the radio time of a
     stretch (radioUs(), cleared each "second") stays at or under 100 %,
     however the listens fall across the clears (92-107 % on a board,
     2026-11-12, when a listen counted only at its end). */
  setup(2, 61);
  beginAll(cfg(), false);
  sb[0].autoConfirm = true;
  runFor(2000000);
  CHECK(on(0).state() == link::CONFIRMED, "A confirmed, B searching");
  uint32_t maxPct = 0, minPct = 1000;
  for (int k = 0; k < 20; k++) {
    on(0).clearStats();
    runFor(250000 + (uint64_t)k * 7919);  // stretches of different lengths
    uint32_t len = 250000 + (uint32_t)k * 7919;
    uint32_t pct = (uint32_t)((uint64_t)on(0).radioUs() * 100 / len);
    if (pct > maxPct) maxPct = pct;
    if (pct < minPct) minPct = pct;
  }
  CHECK(maxPct <= 100 && minPct >= 85, "confirmed: radio on %u-%u %% of each stretch", minPct, maxPct);
}

