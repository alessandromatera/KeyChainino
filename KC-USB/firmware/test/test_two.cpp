/*
 * test_two.cpp — two players over the simulated air (air.h): TENNIS FOR
 * TWO between two boards, each with its own link::Core, engine::TwoSession
 * and game state, played by the game's bot (tennis_two.h); then the
 * engine's runTwo() itself on one board (the pairing screen, the session,
 * link lost and the rematch, the way back to the menu) against a second
 * board run from input::passHook.
 *
 * Each board runs a main loop like the firmware's (test_link.cpp's): it
 * wakes at least every gapMaxUs and at once on a radio event, and after a
 * tick it is busy busyUs (the game's step and the redraw).
 */
#include <string>
#include <vector>

#include "air.h"
#include "link.h"
#include "tennis_two.h"
#include "tests.h"

extern const GameDef GAME_TENNIS2;

namespace {

struct Tb {
  air::Board* phy = nullptr;
  link::Core core;
  engine::TwoSession sess;
  std::vector<uint8_t> game;   // its TENNIS FOR TWO state
  std::vector<uint8_t> fb;     // its picture after its last frame
  bool started = false, autoConfirm = true, bot = true;
  int32_t researchMs = -1;     // after an end: search again this long after (-1: never)
  uint64_t nextLoop = 0, busyUntil = 0, endedAt = 0;
  uint32_t gapMaxUs = 1000, busyUs = 1200;
  uint8_t prevMask = 0, extra = 0;
  uint32_t sessions = 0, ends = 0;
  link::End lastEnd = link::END_NONE;
  uint8_t hostFb[16][144];     // the host: its picture per frame (low 4 bits), for the guest to be compared with
  uint8_t hostFbFrame[16];
};

Tb tb[2];
uint32_t tr = 1;

uint32_t trnd(uint32_t m) {
  tr ^= tr << 13;
  tr ^= tr >> 17;
  tr ^= tr << 5;
  return m ? tr % m : 0;
}

link::Config twoCfg() {
  link::Config c;
  c.game = 0x40 + TENNIS2_LINK_ID;
  return c;
}

/* With this board's radio and game state in use. */
struct Use {
  explicit Use(Tb& b) {
    air::use(b.phy);
    tennis::twoUseState(b.game.data());
  }
  ~Use() { tennis::twoUseState(nullptr); }
};

void setup(uint32_t seed) {
  boot();
  air::reset(seed);
  tr = seed * 2654435761u + 7;
  for (int i = 0; i < 2; i++) {
    tb[i] = Tb();
    tb[i].phy = air::add(seed * 16 + (uint32_t)i + 1);
    tb[i].phy->offsetUs = trnd(1000000000);
    tb[i].game.assign(tennis::twoStateSize(), 0);
    tb[i].fb.assign(144, 0);
    Use u(tb[i]);
    tb[i].core.begin(twoCfg());
  }
}

void pass(Tb& b, uint64_t now) {
  Use u(b);
  b.core.service();
  link::State st = b.core.state();
  if (st == link::SEARCH && b.autoConfirm) {
    uint32_t id;
    int8_t r;
    if (b.core.candidate(id, r)) b.core.confirm();
  }
  if (st == link::SESSION && !b.started) {
    b.started = true;
    b.sessions++;
    b.sess.begin(b.core.isHost(), b.core.peer());
    tennis::twoBot(b.bot);
    engine::twoCur = &b.sess;
    GAME_TENNIS2.reset();
    engine::twoCur = nullptr;
    b.prevMask = 0;
  }
  if (b.started && (st == link::ENDED || st == link::OFF)) {
    if (engine::onLeave) engine::onLeave();  // the game's save, as runTwo() does after a session
    b.started = false;
    b.ends++;
    b.lastEnd = b.core.endReason();
    b.endedAt = now;
  }
  if (st == link::ENDED && b.researchMs >= 0 && now - b.endedAt >= (uint64_t)b.researchMs * 1000) b.core.begin(twoCfg());
  if (b.started && b.core.tick()) {
    uint8_t m = (uint8_t)(tennis::twoBotButtons() | b.extra);
    engine::Pad p = {m, (uint8_t)(m & ~b.prevMask)};
    b.prevMask = m;
    b.sess.tick(b.core, GAME_TENNIS2, p);
    engine::twoCur = &b.sess;
    if (engine::twoDraw) engine::twoDraw();  // (the engine does it in the link's next gap)
    engine::twoCur = nullptr;
    memcpy(b.fb.data(), display::fb, 144);
    if (b.sess.isHost) {
      uint8_t f = (uint8_t)b.core.frame();
      memcpy(b.hostFb[f & 15], display::fb, 144);
      b.hostFbFrame[f & 15] = f;
    }
    b.busyUntil = now + b.busyUs;
  }
}

void runFor(uint64_t us) {
  uint64_t until = air::now() + us;
  while (air::now() < until) {
    uint64_t t = until;
    for (Tb& b : tb) {
      uint64_t due = b.nextLoop;
      if (b.phy->wakeAt < due) due = b.phy->wakeAt;
      if (due < b.busyUntil) due = b.busyUntil;
      if (due < t) t = due;
    }
    uint64_t e = air::nextEvent();
    if (e < t) t = e;
    if (t < air::now()) t = air::now();
    air::advanceTo(t);
    uint64_t now = air::now();
    for (Tb& b : tb) {
      if (now < b.busyUntil) continue;
      if (b.nextLoop > now && b.phy->wakeAt > now) continue;
      b.phy->wakeAt = air::NEVER;
      pass(b, now);
      b.nextLoop = now + 20 + trnd(b.gapMaxUs);
    }
  }
}

bool bothPlaying() { return tb[0].started && tb[1].started; }

uint64_t runUntilPlaying(uint64_t maxUs) {
  uint64_t t0 = air::now();
  while (!bothPlaying() && air::now() - t0 < maxUs) runFor(10000);
  return air::now() - t0;
}

int hostOf() { return tb[0].sess.isHost ? 0 : tb[1].sess.isHost ? 1 : -1; }

tennis::TwoInfo info(Tb& b) {
  Use u(b);
  tennis::TwoInfo i;
  tennis::twoInfo(i);
  return i;
}

/* Run until the host has finished n matches (at most maxUs). */
bool runMatches(uint32_t n, uint64_t maxUs) {
  uint64_t t0 = air::now();
  int h = hostOf();
  while (air::now() - t0 < maxUs) {
    runFor(100000);
    h = hostOf();
    if (h >= 0 && info(tb[h]).matches >= n) return true;
  }
  return false;
}

void cleanUp() {
  tennis::twoUseState(nullptr);
  engine::twoCur = nullptr;
  air::reset();
}

}  // namespace

KC_TEST(two_tennis_slot) {
  /* its menu place moves as games come and go; its record slot never does */
  uint8_t gi = engine::gameOfSlot(TENNIS2_SLOT);
  const GameDef& g = engine::game(gi);
  CHECK(&g == &GAME_TENNIS2, "TENNIS FOR TWO is the entry with slot TENNIS2_SLOT");
  CHECK(!(g.flags & GF_TOOL), "a main card, not a tool");
  CHECK(engine::saveSlot(gi) == TENNIS2_SLOT, "its record slot is TENNIS2_SLOT (%u)", TENNIS2_SLOT);
  CHECK((g.flags & GF_TWO) && (g.flags & GF_SCORELESS), "flags: two players, no record");
  CHECK(strcmp(g.name, "TENNIS FOR TWO") == 0, "its name");
    /* The link id is the game's own, not its slot: 0x40 + 28 as when it was the 28th card (so boards with
     older firmware still pair, and the pair records keep their tag). */
  CHECK(0x40 + g.twoId == 92, "TENNIS FOR TWO's link game id is 92 (%u)", 0x40 + g.twoId);
}

KC_TEST(two_tennis_a_match) {
  setup(101);
  uint64_t took = runUntilPlaying(5000000);
  CHECK(bothPlaying(), "a session on both");
  CHECK(took < 3000000, "paired in %llu ms", (unsigned long long)(took / 1000));
  int h = hostOf();
  if (h < 0) return cleanUp();
  int g = 1 - h;
  CHECK(!tb[g].sess.isHost, "one host, one guest");
  uint64_t m0 = air::now();
  bool done = runMatches(1, 8u * 60 * 1000000);
  CHECK(done, "bot against bot: a match finished within 8 virtual minutes");
  tennis::TwoInfo hi = info(tb[h]), gi = info(tb[g]);
  printf("  (a match: %u-%u in %u points, %.0f virtual s; guest checked %u, host echoes %u, lag %.2f frames)\n", hi.pts[0],
         hi.pts[1], hi.points, (air::now() - m0) / 1e6, tb[g].sess.stats.checked, tb[h].sess.stats.echoOk,
         tb[h].sess.stats.echoOk ? (double)tb[h].sess.stats.lagSum / tb[h].sess.stats.echoOk : 0.0);
  CHECK(hi.points >= 5 && (hi.pts[0] == 5 || hi.pts[1] == 5 || hi.match == 1),
        "the score: %u-%u after %u points (match %u)", hi.pts[0], hi.pts[1], hi.points, hi.match);
  const engine::TwoStats& hs = tb[h].sess.stats;
  const engine::TwoStats& gs = tb[g].sess.stats;
  CHECK(gs.checked > 1000 && gs.desyncs == 0, "the guest checked %u snapshots, %u desyncs", gs.checked, gs.desyncs);
  CHECK(hs.echoOk > 1000 && hs.echoBad == 0, "the host: %u echoes right, %u wrong", hs.echoOk, hs.echoBad);
  uint32_t n = hs.echoOk + hs.echoBad;
  CHECK(n && hs.lagSum * 10 / n >= 15 && hs.lagSum * 10 / n <= 30 && hs.lagMax <= 4,
        "the guest's echo comes %u.%u frames after the host's frame (max %u)", n ? hs.lagSum * 10 / n / 10 : 0,
        n ? hs.lagSum * 10 / n % 10 : 0, hs.lagMax);
  CHECK(gi.pts[0] == hi.pts[0] && gi.pts[1] == hi.pts[1] && gi.match == hi.match, "the guest shows the same score");
  CHECK(tb[h].ends == 0 && tb[g].ends == 0, "the session never ended");
  cleanUp();
}

KC_TEST(two_tennis_sides) {
  /* Each board draws from its own side: the guest's picture is the host's
     of the same frame turned round, with the two paddles' lights swapped
     (yours bright at the bottom, the other's at the top). */
  setup(102);
  runUntilPlaying(5000000);
  runFor(8000000);
  int h = hostOf();
  if (h < 0) return cleanUp();
  int g = 1 - h;
  uint32_t compared = 0, wrong = 0;
  for (int k = 0; k < 400; k++) {
    runFor(20000);
    tennis::TwoInfo gi = info(tb[g]);
    if (gi.phase > 1) continue;  // the score's digits aren't turned round
    uint8_t f = tb[g].sess.echoFrame;
    if (!tb[g].sess.echoValid || tb[h].hostFbFrame[f & 15] != f) continue;
    const uint8_t* hf = tb[h].hostFb[f & 15];
    const uint8_t* gf = tb[g].fb.data();
    compared++;
    bool ok = true;
    for (int x = 0; x < 12; x++) {
      for (int y = 0; y < 12; y++) {
        uint8_t a = hf[x * 12 + y], b = gf[(11 - x) * 12 + (11 - y)];
        if (y == 11 && a == BR_MAX) ok = ok && b == BR_MID;      // the host's paddle: the guest's other
        else if (y == 0 && a == BR_MID) ok = ok && b == BR_MAX;  // the guest's own
        else if (a == BR_MID || a == BR_LOW) ok = ok && (b == BR_MID || b == BR_LOW);  // a swing's marks
        else ok = ok && a == b;
      }
    }
    if (!ok) wrong++;
  }
  CHECK(compared > 200, "pictures compared: %u", compared);
  CHECK(wrong == 0, "%u of %u guest pictures not the host's turned round", wrong, compared);
  /* Each sees its own paddle bright on the bottom row. */
  int bottomH = 0, bottomG = 0;
  for (int x = 0; x < 12; x++) {
    bottomH += tb[h].fb[x * 12 + 11] == BR_MAX;
    bottomG += tb[g].fb[x * 12 + 11] == BR_MAX;
  }
  tennis::TwoInfo gi = info(tb[g]);
  CHECK(gi.phase > 1 || (bottomH == 3 && bottomG == 3), "your paddle, bright, at the bottom: host %d, guest %d px",
        bottomH, bottomG);
  cleanUp();
}

KC_TEST(two_tennis_controls_from_each_side) {
  /* The guest's Left is its own left: on the host's court the guest's
     paddle (row 0) goes to larger x. */
  setup(103);
  tb[0].bot = tb[1].bot = false;
  runUntilPlaying(5000000);
  int h = hostOf();
  if (h < 0) return cleanUp();
  int g = 1 - h;
  for (int i = 0; i < 100 && info(tb[h]).phase > 1; i++) runFor(100000);  // the record and the coin first
  CHECK(info(tb[h]).phase <= 1, "playing after the record and the coin (phase %u)", info(tb[h]).phase);
  tennis::TwoInfo a = info(tb[h]);
  tb[g].extra = BTN_LEFT;
  tb[h].extra = BTN_LEFT;
  runFor(300000);
  tb[g].extra = tb[h].extra = 0;
  runFor(200000);
  tennis::TwoInfo b = info(tb[h]);
  CHECK(b.pad[1] > a.pad[1], "the guest's Left: its paddle %u -> %u on the host's court (up)", a.pad[1], b.pad[1]);
  CHECK(b.pad[0] < a.pad[0], "the host's Left: %u -> %u (down)", a.pad[0], b.pad[0]);
  /* On the guest's own screen its paddle moved to its left. */
  int gx = -1;
  for (int x = 0; x < 12 && gx < 0; x++)
    if (tb[g].fb[x * 12 + 11] == BR_MAX) gx = x;
  CHECK(gx >= 0 && gx < (12 - 3) / 2, "on the guest's screen its paddle is left of the middle: x %d", gx);
  cleanUp();
}

KC_TEST(two_tennis_middle_never_keeps_it_straight) {
  /* Two players who keep their paddle's
     middle under the ball and never aim: the middle pixel used to send every ball straight on, so after the
     first return the ball went straight from paddle to paddle for ever. Now a straight ball met by the middle
     goes off at an angle (an angled one comes back straight): never two straight crossings in a row. */
  setup(111);
  tb[0].bot = tb[1].bot = false;
  runUntilPlaying(5000000);
  int h = hostOf();
  if (h < 0) return cleanUp();
  int g = 1 - h;
  uint32_t crossings = 0, straight = 0, run = 0, maxRun = 0, points = 0;
  bool open = false;
  uint8_t lastRally = 0, lo = 0, hi = 0;
  for (int k = 0; k < 4000; k++) {  // 80 virtual s
    tennis::TwoInfo i = info(tb[h]);
    /* each paddle's middle under the ball (the guest's Left is +x on the host's court) */
    int8_t want = (int8_t)i.ballX - 1;
    if (want < 0) want = 0;
    if (want > 12 - 3) want = 12 - 3;
    tb[h].extra = i.pad[0] > want ? BTN_LEFT : i.pad[0] < want ? BTN_RIGHT : 0;
    tb[g].extra = i.pad[1] < want ? BTN_LEFT : i.pad[1] > want ? BTN_RIGHT : 0;
    if (i.phase == 3 && (k / 5) % 2) tb[h].extra = tb[g].extra = BTN_A;  // a match over: A on both, a rematch
    if (i.phase != 1 || i.rally < lastRally) {  // no rally (a point, the score, the coin): the run starts again
      if (open && i.phase == 2) points++;
      open = false;
      run = 0;
    } else if (i.rally > lastRally) {  // a return: the crossing since the last one ends here
      if (open) {
        crossings++;
        if (lo == hi) {
          straight++;
          if (++run > maxRun) maxRun = run;
        } else {
          run = 0;
        }
      }
      open = true;
      lo = hi = i.ballX;
    } else if (open) {
      if (i.ballX < lo) lo = i.ballX;
      if (i.ballX > hi) hi = i.ballX;
    }
    lastRally = i.phase == 1 ? i.rally : 0;
    runFor(20000);
  }
  printf("  (%u crossings between paddles, %u straight, at most %u straight in a row, %u points)\n", crossings,
         straight, maxRun, points);
  CHECK(crossings >= 40, "the paddles kept the ball going: %u crossings", crossings);
  CHECK(straight > 0, "some crossings straight (%u): the middle still returns an angled ball straight", straight);
  CHECK(maxRun <= 1, "never two straight crossings in a row: %u in a row", maxRun);
  cleanUp();
}

KC_TEST(two_tennis_20_percent_loss) {
  setup(104);
  runUntilPlaying(5000000);
  air::setLoss(200);
  int h = hostOf();
  if (h < 0) return cleanUp();
  int g = 1 - h;
  tennis::TwoInfo a = info(tb[h]);
  runFor(60000000);
  tennis::TwoInfo b = info(tb[h]);
  const engine::TwoStats& gs = tb[g].sess.stats;
  const engine::TwoStats& hs = tb[h].sess.stats;
  printf("  (20 %% loss, a minute: guest took in %u, host heard %u, %u points)\n", gs.checked, hs.fresh, b.points - a.points);
  CHECK(tb[0].ends == 0 && tb[1].ends == 0, "20 %% loss: the session holds a minute");
  CHECK(gs.desyncs == 0 && hs.echoBad == 0, "no desync: guest %u of %u, host %u bad echoes", gs.desyncs, gs.checked,
        hs.echoBad);
  CHECK(gs.checked >= 2200 && gs.checked <= 2700, "the guest took in %u snapshots of ~3000 frames", gs.checked);
  CHECK(hs.fresh >= 1500 && hs.fresh <= 2200, "the host heard the guest in %u frames (~64 %%)", hs.fresh);
  CHECK(b.points >= a.points + 2, "the match goes on: %u points in the minute (the record and the coin first)",
        b.points - a.points);
  tennis::TwoInfo gi = info(tb[g]);
  CHECK(gi.pts[0] == b.pts[0] && gi.pts[1] == b.pts[1], "the guest still shows the score (%u-%u)", gi.pts[0], gi.pts[1]);
  air::setLoss(0);
  cleanUp();
}

KC_TEST(two_tennis_blackouts) {
  setup(105);
  runUntilPlaying(5000000);
  runFor(3000000);
  int h = hostOf();
  if (h < 0) return cleanUp();
  int g = 1 - h;
  uint64_t t = air::now();
  air::blackout(t, t + 600000);
  runFor(3000000);
  CHECK(tb[0].ends == 0 && tb[1].ends == 0, "0.6 s of nothing: the session holds");
  CHECK(tb[g].sess.stats.desyncs == 0 && tb[h].sess.stats.echoBad == 0, "and nothing out of step after it");
  t = air::now();
  air::blackout(t, t + 2900000);
  uint64_t endH = 0, endG = 0;
  for (int i = 0; i < 300 && !(endH && endG); i++) {
    runFor(10000);
    if (!endH && tb[h].ends) endH = air::now() - t;
    if (!endG && tb[g].ends) endG = air::now() - t;
  }
  CHECK(endH >= 1000000 && endH <= 1200000 && endG >= 1000000 && endG <= 1200000,
        "2.9 s of nothing: both end within 1.0-1.2 s (host %llu ms, guest %llu ms)", (unsigned long long)(endH / 1000),
        (unsigned long long)(endG / 1000));
  CHECK(tb[h].lastEnd == link::END_LOST && tb[g].lastEnd == link::END_LOST, "as lost (%d, %d)", tb[h].lastEnd,
        tb[g].lastEnd);
  cleanUp();
}

KC_TEST(two_tennis_lost_then_rematch) {
  /* After a lost link both search again (the engine's pairing screen,
     A on both): a new session, a new match from 0-0. */
  setup(106);
  tb[0].researchMs = tb[1].researchMs = 2000;
  runUntilPlaying(5000000);
  runFor(20000000);
  int h = hostOf();
  if (h < 0) return cleanUp();
  uint64_t t = air::now();
  air::blackout(t, t + 3000000);
  runFor(3500000);
  CHECK(tb[0].ends == 1 && tb[1].ends == 1, "both lost the link once (%u, %u)", tb[0].ends, tb[1].ends);
  uint64_t took = runUntilPlaying(10000000);
  CHECK(bothPlaying() && tb[0].sessions == 2 && tb[1].sessions == 2, "a second session (%u, %u) %llu ms later",
        tb[0].sessions, tb[1].sessions, (unsigned long long)(took / 1000));
  h = hostOf();
  if (h < 0) return cleanUp();
  tennis::TwoInfo i = info(tb[h]);
  CHECK(i.points <= 1 && i.match == 0, "a new match: %u points, match %u", i.points, i.match);
  runFor(20000000);
  CHECK(tb[1 - h].sess.stats.desyncs == 0 && tb[h].sess.stats.echoBad == 0 && tb[1 - h].sess.stats.checked > 800,
        "the rematch in step (%u checked)", tb[1 - h].sess.stats.checked);
  cleanUp();
}

KC_TEST(two_tennis_desync_counted) {
  /* A snapshot spoiled after the air (one byte, as a decoding bug would):
     the guest counts each, the host sees each wrong echo. */
  setup(107);
  runUntilPlaying(5000000);
  runFor(2000000);
  int h = hostOf();
  if (h < 0) return cleanUp();
  int g = 1 - h;
  CHECK(tb[g].sess.stats.desyncs == 0 && tb[h].sess.stats.echoBad == 0, "none before");
  tb[g].sess.corrupt = 5;
  runFor(2000000);
  CHECK(tb[g].sess.stats.desyncs == 5, "the guest counted %u desyncs of 5", tb[g].sess.stats.desyncs);
  CHECK(tb[h].sess.stats.echoBad == 5, "the host counted %u wrong echoes of 5", tb[h].sess.stats.echoBad);
  uint32_t ok = tb[h].sess.stats.echoOk;
  runFor(2000000);
  CHECK(tb[g].sess.stats.desyncs == 5 && tb[h].sess.stats.echoOk > ok + 80, "and in step again after them");
  cleanUp();
}

KC_TEST(two_tennis_rematch_in_session) {
  /* After a match, A on both plays again in the same session: the bots ask
     for it a second after; B would leave instead. */
  setup(108);
  runUntilPlaying(5000000);
  bool done = runMatches(2, 12u * 60 * 1000000);
  int h = hostOf();
  CHECK(done, "two matches in one session");
  if (h < 0) return cleanUp();
  tennis::TwoInfo i = info(tb[h]);
  CHECK(i.match >= 1 && tb[0].ends == 0 && tb[1].ends == 0, "match %u, no end of the session", i.match);
  cleanUp();
}

namespace {

/* Board b's screen: is (x, y) lit at this level? */
bool lit(Tb& b, int x, int y, uint8_t v) { return b.fb[x * 12 + y] == v; }

/* The record as board b shows it: its own wins, then the other's. */
void recordOf(Tb& b, uint8_t& mine, uint8_t& theirs) {
  tennis::TwoInfo i = info(b);
  mine = i.wins[i.host ? 0 : 1];
  theirs = i.wins[i.host ? 1 : 0];
}

/* Wait (at most maxUs) until board b shows phase p. */
bool waitPhase(Tb& b, uint8_t p, uint64_t maxUs) {
  uint64_t t0 = air::now();
  while (air::now() - t0 < maxUs) {
    if (info(b).any && info(b).phase == p) return true;
    runFor(20000);
  }
  return false;
}

/* The session ends (a blackout: lost on both, each saves), then both
   search again and pair: a new session. */
void nextSession() {
  tb[0].researchMs = tb[1].researchMs = 2000;
  uint64_t t = air::now();
  air::blackout(t, t + 3000000);
  runFor(3500000);
  runUntilPlaying(10000000);
}

}  // namespace

KC_TEST(two_tennis_coin_on_both_screens) {
  /* Before the first match: the record, then the coin on both screens; it
     rolls to the same player on both (the host's pick, at random), whose
     serve then starts the match. */
  int firsts[2] = {0, 0};
  for (uint32_t seed = 111; seed < 119; seed++) {
    setup(seed);
    runUntilPlaying(5000000);
    int h = hostOf();
    if (h < 0) return cleanUp();
    int g = 1 - h;
    CHECK(info(tb[h]).phase == 5, "seed %u: the session starts with the record (phase %u)", seed, info(tb[h]).phase);
    CHECK(waitPhase(tb[g], 4, 3000000), "seed %u: the guest shows the coin", seed);
    /* The token at the server's paddle: frames 103..122 of the coin. */
    bool seen = false;
    for (int i = 0; i < 200 && !seen; i++) {
      runFor(20000);
      tennis::TwoInfo hi = info(tb[h]), gi = info(tb[g]);
      if (hi.phase != 4 || gi.phase != 4 || gi.clock < 108 || hi.clock > 121) continue;
      seen = true;
      CHECK(hi.first == gi.first, "seed %u: the same coin on both (%u, %u)", seed, hi.first, gi.first);
      Tb& server = tb[hi.first ? g : h];
      Tb& other = tb[hi.first ? h : g];
      bool near = lit(server, 5, 9, BR_MAX) && lit(server, 6, 9, BR_MAX) && lit(server, 5, 10, BR_MAX) &&
                  lit(server, 6, 10, BR_MAX);
      bool far = lit(other, 5, 1, BR_MAX) && lit(other, 6, 1, BR_MAX) && lit(other, 5, 2, BR_MAX) &&
                 lit(other, 6, 2, BR_MAX);
      CHECK(near && far, "seed %u: the token at the server's paddle on both screens (server's %d, other's %d)", seed,
            near, far);
      firsts[hi.first]++;
    }
    CHECK(seen, "seed %u: the token seen on both", seed);
    bool served = waitPhase(tb[h], 0, 2000000);
    tennis::TwoInfo hi = info(tb[h]);
    CHECK(served && hi.ballY == (hi.first ? 5 : 6), "seed %u: the first serve from the coin's player (row %u, first %u)",
          seed, hi.ballY, hi.first);
    CHECK(tb[g].sess.stats.desyncs == 0 && tb[h].sess.stats.echoBad == 0, "seed %u: in step", seed);
    cleanUp();
  }
  CHECK(firsts[0] >= 1 && firsts[1] >= 1, "the coin falls both ways (host %d, guest %d of 8)", firsts[0], firsts[1]);
}

KC_TEST(two_tennis_record_kept_and_weighed) {
  setup(121);
  runUntilPlaying(5000000);
  int h = hostOf();
  if (h < 0) return cleanUp();
  int g = 1 - h;
  uint8_t m0, t0;
  recordOf(tb[h], m0, t0);
  CHECK(m0 == 0 && t0 == 0, "a new pair: 0-0 (%u-%u)", m0, t0);
  CHECK(runMatches(1, 8u * 60 * 1000000), "a match");
  tennis::TwoInfo hi = info(tb[h]);
  CHECK(hi.phase == 3, "the match over (phase %u)", hi.phase);
  bool hostWon = hi.pts[0] > hi.pts[1];
  for (int i = 0; i < 200 && !(info(tb[h]).phase == 3 && info(tb[h]).clock >= 130); i++) runFor(20000);
  CHECK(info(tb[h]).phase == 3 && info(tb[g]).phase == 3, "the record shown after the score, before a rematch");
  uint8_t hm, ht, gm, gt;
  recordOf(tb[h], hm, ht);
  recordOf(tb[g], gm, gt);
  CHECK(hm + ht == 1 && hm == (hostWon ? 1 : 0), "the host's record after its %s: %u-%u", hostWon ? "win" : "loss", hm,
        ht);
  CHECK(gm == ht && gt == hm, "the guest's is the same, from its side: %u-%u", gm, gt);
  /* Each board saved it at the session's end: the next session shows it. */
  nextSession();
  CHECK(bothPlaying() && tb[0].sessions == 2, "a second session");
  if (hostOf() != h) return cleanUp();
  waitPhase(tb[g], 5, 1000000);
  uint8_t a, b, c, d;
  recordOf(tb[h], a, b);
  recordOf(tb[g], c, d);
  CHECK(a == hm && b == ht && c == gm && d == gt, "kept: host %u-%u, guest %u-%u", a, b, c, d);
  /* The host forgets it (another pair took its place, say): the guest's
     larger record is taken, on both. */
  engine::twoCur = &tb[h].sess;
  uint16_t tagH = engine::twoVersusTag();
  engine::twoCur = nullptr;
  nextSession();
  save::setVersus(tagH, 0, 0);
  nextSession();
  CHECK(bothPlaying() && tb[0].sessions == 4, "a fourth session (%u)", tb[0].sessions);
  waitPhase(tb[g], 5, 1000000);
  runFor(200000);
  recordOf(tb[h], a, b);
  recordOf(tb[g], c, d);
  CHECK(a == hm && b == ht && c == gm && d == gt, "the guest's record taken: host %u-%u, guest %u-%u", a, b, c, d);
  cleanUp();
}

namespace {
engine::Pad seenPad;
void recReset() {}
uint8_t recFrame() {
  seenPad = engine::twoPad(0);
  return GAME_ON;
}
}  // namespace

KC_TEST(two_engine_host_buttons_as_late_as_the_guests) {
  /* The host's own buttons reach its game TWO_HOST_DELAY (2) frames late,
     as the guest's do over the link (fair to both);
     a press is never lost on the way. The guest's own reach its game (for
     what only concerns that board) at once. */
  static const GameDef rec = {recReset, recFrame, "", "", nullptr, nullptr, nullptr, nullptr, GF_TWO};
  link::Core c;
  engine::TwoSession s;
  s.begin(true, 1);
  const engine::Pad left = {BTN_LEFT, BTN_LEFT}, none = {0, 0}, a = {0, BTN_A};
  uint8_t held[6], pressed[6];
  const engine::Pad in[6] = {left, none, a, none, none, none};
  for (int i = 0; i < 6; i++) {
    s.tick(c, rec, in[i]);
    held[i] = seenPad.held;
    pressed[i] = seenPad.pressed;
  }
  CHECK(TWO_HOST_DELAY == 2, "two frames, as the guest's");
  CHECK(held[0] == 0 && held[1] == 0 && held[2] == BTN_LEFT && pressed[2] == BTN_LEFT,
        "the host's Left: seen in its third frame (%02x %02x %02x)", held[0], held[1], held[2]);
  CHECK(pressed[3] == 0 && pressed[4] == BTN_A && pressed[5] == 0, "the host's A two frames later, once (%02x %02x %02x)",
        pressed[3], pressed[4], pressed[5]);
  s.begin(false, 1);
  s.tick(c, rec, left);
  CHECK(seenPad.held == BTN_LEFT, "the guest's own: at once (%02x)", seenPad.held);
}

/* ---------------------------------------------------------------- *
 *  The engine's runTwo() on board A (the real loop, input, display) *
 * ---------------------------------------------------------------- */

namespace {

Tb* peerB;
air::Board* phyA;
uint64_t airBase, hostBase;
bool aAutoA;          // press A on A's pairing screen when it shows a candidate
uint32_t aPressUntil, aNextTry;
uint8_t aHeld;        // A's buttons held by the test
uint32_t aSessions, flashOpsInSession, flashOpsBefore;
bool aWasPlaying;
uint32_t blackoutAtMs, exitAtMs;  // virtual ms of A when to black out the air / hold B + A
uint32_t codeShown;   // passes where A's screen showed the pairing code
uint32_t aPlayPasses, aPairPasses;  // A's passes in a session, on the pairing screen
uint32_t aPlayMs, aPairMs, aLastHookMs;  // and the time spent there

uint64_t hostUs() { return (uint64_t)hw::ticks() / HW_TICKS_PER_US; }

/* The air up to A's time, B's passes on the way. */
void e2eAir() {
  uint64_t target = airBase + (hostUs() - hostBase);
  while (air::now() < target) {
    uint64_t t = target;
    if (peerB) {
      uint64_t due = peerB->nextLoop;
      if (peerB->phy->wakeAt < due) due = peerB->phy->wakeAt;
      if (due < peerB->busyUntil) due = peerB->busyUntil;
      if (due < t) t = due;
    }
    uint64_t e = air::nextEvent();
    if (e < t) t = e;
    if (t < air::now()) t = air::now();
    air::advanceTo(t);
    uint64_t now = air::now();
    if (peerB && now >= peerB->busyUntil && (peerB->nextLoop <= now || peerB->phy->wakeAt <= now)) {
      peerB->phy->wakeAt = air::NEVER;
      engine::TwoSession* was = engine::twoCur;
      pass(*peerB, now);
      engine::twoCur = was;
      peerB->nextLoop = now + 20 + trnd(peerB->gapMaxUs);
    }
    if (t >= target) break;
  }
  air::use(phyA);
  tennis::twoUseState(nullptr);
}

/* During one of A's long waits (hw::idleFor, the radio's loops): the world
   moves on, and A's radio event ends the wait, as on the chip. */
bool e2eIdleTick() {
  e2eAir();
  if (phyA->wakeAt > air::now()) return false;
  phyA->wakeAt = air::NEVER;
  return true;
}

/* Every pass of A's loops. */
void e2eHook() {
  e2eAir();
  uint32_t ms = host::nowMs();
  engine::TwoUi u = engine::twoUi();
  bool playing = u == engine::TWO_UI_PLAY;
  if (playing && !aWasPlaying) {
    aSessions++;
    flashOpsBefore = host::flashErases + host::flashWrites;
  }
  if (playing) {
    uint32_t ops = host::flashErases + host::flashWrites;
    flashOpsInSession += ops - flashOpsBefore;
    flashOpsBefore = ops;
  }
  aWasPlaying = playing;
  if (playing) {
    aPlayPasses++;
    aPlayMs += ms - aLastHookMs;
  } else if (u == engine::TWO_UI_PAIR) {
    aPairPasses++;
    aPairMs += ms - aLastHookMs;
  }
  aLastHookMs = ms;
  if (u == engine::TWO_UI_PAIR) {
    uint32_t id;
    int8_t r;
    if (link::board().candidate(id, r)) {
      bool digits = false;
      for (int i = 0; i < 144; i++) digits = digits || display::fb[i] == BR_MAX;
      if (digits) codeShown++;
      if (aAutoA && link::state() == link::SEARCH && (int32_t)(ms - aNextTry) >= 0) {
        aPressUntil = ms + 80;
        aNextTry = ms + 1500;
      }
    }
  }
  if (blackoutAtMs && ms >= blackoutAtMs) {
    air::blackout(air::now(), air::now() + 3000000);
    blackoutAtMs = 0;
  }
  uint8_t held = aHeld;
  if ((int32_t)(aPressUntil - ms) > 0) held |= BTN_A;
  if (playing) held |= tennis::twoBotButtons();
  if (exitAtMs && ms >= exitAtMs) held = EXIT_BUTTONS;
  input::inject(held);
}

void e2eSetup(uint32_t seed, bool withPeer) {
  boot();
  air::reset(seed);
  tr = seed * 2654435761u + 9;
  phyA = air::add(seed * 16 + 1);
  phyA->offsetUs = trnd(1000000000);
  peerB = nullptr;
  if (withPeer) {
    tb[1] = Tb();
    peerB = &tb[1];
    peerB->phy = air::add(seed * 16 + 2);
    peerB->phy->offsetUs = trnd(1000000000);
    peerB->game.assign(tennis::twoStateSize(), 0);
    peerB->fb.assign(144, 0);
    peerB->researchMs = 1500;
    Use u(*peerB);
    peerB->core.begin(twoCfg());
  }
  air::use(phyA);
  tennis::twoUseState(nullptr);
  engine::claimPool(GAME_TENNIS2);  // board A's game is in the pool: claimed before the bot is set, as runTwo() will
  tennis::twoBot(true);
  airBase = air::now();
  hostBase = hostUs();
  aAutoA = true;
  aPressUntil = aNextTry = 0;
  aHeld = 0;
  aSessions = 0;
  aWasPlaying = false;
  flashOpsInSession = 0;
  blackoutAtMs = exitAtMs = 0;
  codeShown = 0;
  aPlayPasses = aPairPasses = 0;
  aPlayMs = aPairMs = aLastHookMs = 0;
  engine::twoLink = link::Config();
  input::passHook = e2eHook;
  host::idleTick = e2eIdleTick;
  hw::watchdogEnable(true);
}

void e2eDone() {
  input::passHook = nullptr;
  host::idleTick = nullptr;
  input::inject(0);
  tennis::twoBot(false);
  peerB = nullptr;
  cleanUp();
}

}  // namespace

KC_TEST(two_engine_pair_play_lost_rematch_leave) {
  e2eSetup(201, true);
  blackoutAtMs = 25000;  // a session from ~2 s, the air gone at 25 s for 3 s
  exitAtMs = 70000;      // the second session left with B + A at 70 s
  uint32_t sleeps = host::sleeps;
  engine::runTwo(GAME_TENNIS2);
  uint32_t t = host::nowMs();
  printf("  (runTwo: back at %.1f s, %u sessions, second one %u frames; A's loop %.0f passes a second playing, %.0f pairing)\n",
         t / 1000.0, aSessions, engine::twoBoard().stats.ticks, aPlayPasses * 1000.0 / (aPlayMs ? aPlayMs : 1),
         aPairPasses * 1000.0 / (aPairMs ? aPairMs : 1));
  CHECK(t >= 71000 && t < 76000, "runTwo returned at %u ms (B + A held from 70 s)", t);
  CHECK(aSessions == 2, "two sessions: before and after the lost link (%u)", aSessions);
  CHECK(codeShown > 0, "the pairing code was on the screen");
  CHECK(peerB->sessions == 2 && peerB->ends == 2, "the other board: %u sessions, %u ends", peerB->sessions,
        peerB->ends);
  CHECK(peerB->lastEnd == link::END_PEER_LEFT, "it was told we left (%d)", peerB->lastEnd);
  CHECK(link::state() == link::OFF, "the radio off on the way out (%d)", link::state());
  CHECK(host::sleeps == sleeps, "no sleep in or around a session");
  CHECK(flashOpsInSession == 0, "no flash write in a session (%u)", flashOpsInSession);
  CHECK(host::worstFeedGapMs < 500, "the watchdog fed (gap %u ms)", host::worstFeedGapMs);
  const engine::TwoStats& s = engine::twoBoard().stats;
  CHECK(s.ticks > 1500, "the second session ran %u frames", s.ticks);
  CHECK(s.desyncs == 0 && s.echoBad == 0, "in step: %u desyncs, %u wrong echoes", s.desyncs, s.echoBad);
  CHECK(peerB->sess.stats.desyncs == 0 && peerB->sess.stats.echoBad == 0, "the other board too");
  CHECK(engine::twoUi() == engine::TWO_UI_NONE, "runTwo's screens are over");
  /* The loop sleeps to the link's deadlines (hw::idleFor, 2026-11-20): at
     every 0.25 ms interrupt it would make 4000 passes a second. */
  CHECK(aPlayPasses * 1000.0 / aPlayMs < 1500, "A's loop idles in a session (%.0f passes a second)",
        aPlayPasses * 1000.0 / aPlayMs);
  CHECK(aPairPasses * 1000.0 / aPairMs < 1000, "and while pairing (%.0f a second)", aPairPasses * 1000.0 / aPairMs);
  CHECK(display::top() == LEVEL_FULL_UNITS, "BR_MAX as drawn again once the radio is off (%u)", display::top());
  e2eDone();
}

KC_TEST(two_engine_gives_up_and_b_leaves) {
  /* Nobody near: the search gives up after a minute with no press. */
  e2eSetup(202, false);
  uint32_t sleeps = host::sleeps;
  engine::runTwo(GAME_TENNIS2);
  uint32_t t = host::nowMs();
  CHECK(t >= 60000 && t < 63000, "gave up at %u ms", t);
  CHECK(link::state() == link::OFF, "radio off");
  CHECK(host::sleeps == sleeps && aSessions == 0, "no sleep, no session");
  e2eDone();

  /* B on the pairing screen: back at once. */
  e2eSetup(203, false);
  aHeld = 0;
  host::buttonScript = [](uint32_t ms) -> uint8_t { return ms >= 3000 && ms < 3100 ? BTN_B : 0; };
  engine::runTwo(GAME_TENNIS2);
  t = host::nowMs();
  CHECK(t >= 3000 && t < 4000, "B: back to the menu at %u ms", t);
  CHECK(link::state() == link::OFF, "radio off");
  e2eDone();
}

KC_TEST(two_engine_b_after_a_match_leaves) {
  /* After a match B on the board leaves the session; the other is told. */
  e2eSetup(204, true);
  peerB->researchMs = -1;
  /* A's player: the bot plays; once a match is over, B instead of A. */
  host::buttonScript = [](uint32_t) -> uint8_t {
    tennis::TwoInfo i;
    tennis::twoInfo(i);
    return engine::twoUi() == engine::TWO_UI_PLAY && i.phase == 3 ? BTN_B : 0;
  };
  host::deadlineMs = 15u * 60 * 1000;
  engine::runTwo(GAME_TENNIS2);
  CHECK(aSessions == 1, "one session (%u)", aSessions);
  CHECK(peerB->ends == 1 && peerB->lastEnd == link::END_PEER_LEFT, "the other was told (%u, %d)", peerB->ends,
        peerB->lastEnd);
  CHECK(link::state() == link::OFF, "radio off");
  e2eDone();
}

