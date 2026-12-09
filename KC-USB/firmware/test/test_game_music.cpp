/*
 * test_game_music.cpp — MUSIC: the held tone in the sound engine, the
 * picker, PLAY's note ring, REC then LISTEN, METRONOME, MORSE.
 */
#include <math.h>

#include <vector>

#include "tests.h"
#include "text.h"

namespace music {
uint8_t testScreen();  // 0 picker, 1 PLAY, 2 REC, 3 LISTEN, 4 METRONOME, 5 MORSE, 6 "no take"
uint8_t testSel();
int8_t testOctShift();
uint8_t testTakeN();
uint8_t testTakeMax();
void testTake(uint8_t i, uint8_t& p, uint8_t& rest, uint16_t& dur);
uint8_t testTakeBase();
uint16_t testBeats();
uint8_t testBeatNo();
uint8_t testBpm();
uint8_t testBeatsPerBar();
bool testRunning();
char testShown();
char testTarget();
bool testSending();
uint8_t testWpm();
void testClear();
}  // namespace music

enum { SC_PICK, SC_PLAY, SC_REC, SC_LISTEN, SC_METRO, SC_MORSE, SC_NOTAKE };
enum { M_PLAY, M_REC, M_LISTEN, M_METRO, M_MORSE };

/* The half period (TMR1 ticks at 16 MHz) of a MIDI note. */
static double mHalf(int midi) { return 8e6 / (440.0 * pow(2.0, (midi - 69) / 12.0)); }
static bool isNote(uint32_t half, int midi) { return half && fabs((double)half - mHalf(midi)) < mHalf(midi) * 0.005; }

static const GameDef& mg() { return gameNamed("MUSIC"); }

/* A fresh card in the picker, as when the cell goes in. */
static void mFresh(uint32_t seed = 1) {
  music::testClear();
  start(mg(), seed);
  sound::setVolume(VOL_HIGH);
  run(mg(), 3 * FRAME_MS);
}

/* From the picker: Left/Right to the mode, A to enter it. */
static void mPick(int mode) {
  for (int i = 0; i < 10 && music::testSel() != mode; i++) tap(mg(), BTN_RIGHT, 60, 40);
  CHECK(music::testSel() == mode, "the picker reached mode %d", mode);
  tap(mg(), BTN_A, 60, 40);
  sound::stop();  // the picker's clicks: the host's timer runs only when a test drains it, so one would sound on
}

static uint32_t mHalfNow() { return sound::halfPeriod(); }

/* ---------------------------------------------------------------- *
 *  The held tone                                                    *
 * ---------------------------------------------------------------- */

KC_TEST(music_sound_hold_release_retune) {
  boot();
  sound::setVolume(VOL_HIGH);
  CHECK(!sound::holding(), "nothing held at first");
  sound::hold(C6);
  CHECK(sound::holding() && isNote(mHalfNow(), C6), "hold(C6) sounds C6 (%u)", mHalfNow());
  sound::hold(G6);
  CHECK(isNote(mHalfNow(), G6), "hold(G6) retunes at once (%u)", mHalfNow());
  sound::hold(G6);
  CHECK(isNote(mHalfNow(), G6), "the same pitch again changes nothing");
  uint64_t t = drainSound(200);
  CHECK(t > 0, "the timer runs while it is held");
  CHECK(sound::holding() && mHalfNow() != 0, "a held tone does not run out");
  sound::release();
  CHECK(!sound::holding() && mHalfNow() == 0, "release() is silent");
  CHECK(R8_TMR1_INTER_EN == 0, "...and stops the timer");
  sound::release();  // nothing held: harmless
  sound::hold(C7);
  CHECK(isNote(mHalfNow(), C7), "hold again after a release");
  sound::stop();
  CHECK(!sound::holding() && mHalfNow() == 0, "stop() ends a held tone");
}

KC_TEST(music_sound_hold_over_music_and_effects) {
  boot();
  sound::setVolume(VOL_HIGH);
  static const uint8_t TUNE[] PROGMEM = {TEMPO(100), NT(C7, 8), NT(E7, 8), TUNE_END};
  sound::music(TUNE);
  sound::hold(A6);
  CHECK(isNote(mHalfNow(), A6), "the held tone is over the music");
  sound::tone(2000, 100);
  CHECK(isNote(mHalfNow(), A6), "...and over an effect");
  sound::release();
  CHECK(sound::busy(), "the tune and the effect are still going underneath");
  CHECK(mHalfNow() != 0 && !isNote(mHalfNow(), A6), "release hands the sound back (%u)", mHalfNow());
  sound::stop();
}

KC_TEST(music_sound_pause_drops_a_held_tone) {
  boot();
  sound::setVolume(VOL_HIGH);
  sound::hold(D6);
  sound::pauseMusic(true);
  CHECK(!sound::holding() && mHalfNow() == 0, "the engine's pause silences a held tone");
  sound::hold(D6);
  CHECK(isNote(mHalfNow(), D6), "and the player can hold again (the next frame does)");
  sound::pauseMusic(false);
  sound::stop();
}

KC_TEST(music_sound_hold_volume_off_is_silent_pins) {
  boot();
  sound::setVolume(VOL_OFF);
  sound::hold(C6);
  CHECK(sound::holding(), "the tone is held (the volume only mutes the pins)");
  sound::release();
  sound::setVolume(VOL_HIGH);
}

/* ---------------------------------------------------------------- *
 *  The picker                                                       *
 * ---------------------------------------------------------------- */

KC_TEST(music_picker_registry_and_card) {
  const GameDef& g = mg();
  CHECK(strcmp(g.name, "MUSIC") == 0, "its name");
  CHECK((g.flags & GF_SCORELESS) && (g.flags & GF_PATIENT), "scoreless and patient");
  CHECK(g.intro != NULL, "an intro jingle");
  int8_t i = gameIndex("MUSIC");
  CHECK(i >= 0 && (g.flags & GF_TOOL), "MUSIC is a tool (%d)", i);
  int lit = 0;
  for (int y = 0; y < 12; y++) lit += __builtin_popcount(g.icon[y]);
  CHECK(lit > 10 && g.icon[11] == 0, "an icon (%d pixels), row 11 empty", lit);
}

KC_TEST(music_picker_choose_enter_and_remember) {
  mFresh();
  CHECK(music::testScreen() == SC_PICK && music::testSel() == M_PLAY, "opens on PLAY the first time");
  int order[5];
  for (int i = 0; i < 5; i++) {
    order[i] = music::testSel();
    tap(mg(), BTN_RIGHT, 60, 40);
  }
  CHECK(order[0] == 0 && order[1] == 1 && order[2] == 2 && order[3] == 3 && order[4] == 4, "Right steps through the five modes");
  CHECK(music::testSel() == 0, "...and wraps");
  tap(mg(), BTN_LEFT, 60, 40);
  CHECK(music::testSel() == M_MORSE, "Left wraps the other way");
  tap(mg(), BTN_LEFT, 60, 40);
  CHECK(music::testSel() == M_METRO, "Left");
  tap(mg(), BTN_A, 60, 40);
  CHECK(music::testScreen() == SC_METRO, "A enters METRONOME");
  /* the card is opened again (the engine's reset) */
  mg().reset();
  CHECK(music::testScreen() == SC_PICK && music::testSel() == M_METRO, "re-opened on the last mode used (%u)", music::testSel());
  tap(mg(), BTN_A, 60, 40);
  tap(mg(), BTN_B, 60, 40);
  CHECK(music::testScreen() == SC_PICK, "B alone leaves METRONOME while stopped");
}

KC_TEST(music_picker_name_scrolls_when_settled) {
  mFresh();
  run(mg(), 400);
  CHECK(!text::active(), "no name yet");
  run(mg(), 500);
  CHECK(text::active(), "the name scrolls after 0.7 s on a mode");
  tap(mg(), BTN_RIGHT, 60, 40);
  CHECK(!text::active(), "choosing another stops it");
}

KC_TEST(music_picker_mute_mark_and_octave) {
  mFresh();
  run(mg(), 2 * FRAME_MS);
  CHECK(gfx::get(10, 1) == 0, "no mark with the sound on");
  sound::setVolume(VOL_OFF);
  run(mg(), 2 * FRAME_MS);
  CHECK(gfx::get(10, 1) == BR_HIGH && gfx::get(9, 0) == BR_HIGH, "a cross in the corner when the volume is OFF");
  sound::setVolume(VOL_LOW);
  run(mg(), 2 * FRAME_MS);
  CHECK(gfx::get(10, 1) == 0, "gone at LOW");
  sound::setVolume(VOL_HIGH);
  CHECK(music::testOctShift() == 0, "octave 6 to start");
  tap(mg(), BTN_UP, 60, 40);
  CHECK(music::testOctShift() == 1, "Up on PLAY: octave 7");
  tap(mg(), BTN_UP, 60, 40);
  CHECK(music::testOctShift() == 1, "no higher");
  tap(mg(), BTN_DOWN, 60, 40);
  tap(mg(), BTN_DOWN, 60, 40);
  tap(mg(), BTN_DOWN, 60, 40);
  CHECK(music::testOctShift() == -1, "Down twice: octave 5, no lower");
  tap(mg(), BTN_RIGHT, 60, 40);
  tap(mg(), BTN_UP, 60, 40);
  CHECK(music::testOctShift() == -1, "Up changes nothing on the other modes");
}

/* ---------------------------------------------------------------- *
 *  PLAY                                                             *
 * ---------------------------------------------------------------- */

struct Dir {
  uint8_t b;
  int semis;
};
static const Dir RING[9] = {{0, 0},
                            {BTN_UP, 2},
                            {BTN_UP | BTN_RIGHT, 4},
                            {BTN_RIGHT, 5},
                            {BTN_DOWN | BTN_RIGHT, 7},
                            {BTN_DOWN, 9},
                            {BTN_DOWN | BTN_LEFT, 11},
                            {BTN_LEFT, 12},
                            {BTN_UP | BTN_LEFT, 14}};

KC_TEST(music_play_ring_a_and_b) {
  mFresh();
  mPick(M_PLAY);
  CHECK(music::testScreen() == SC_PLAY, "in PLAY");
  run(mg(), 5 * FRAME_MS);
  CHECK(mHalfNow() == 0, "silent at first");
  for (const Dir& d : RING) {
    thumb = d.b;
    run(mg(), 6 * FRAME_MS);
    CHECK(mHalfNow() == 0, "a direction alone is silent (%02x)", d.b);
    thumb = d.b | BTN_A;
    run(mg(), 6 * FRAME_MS);
    CHECK(isNote(mHalfNow(), C6 + d.semis), "A with %02x sounds C6 + %d (half %u)", d.b, d.semis, mHalfNow());
    thumb = d.b;
    run(mg(), 6 * FRAME_MS);
    CHECK(mHalfNow() == 0, "letting go of A is silent");
    thumb = d.b | BTN_B;
    run(mg(), 6 * FRAME_MS);
    CHECK(isNote(mHalfNow(), C6 + d.semis + 1), "B with %02x sounds a semitone up, C6 + %d (half %u)", d.b, d.semis + 1, mHalfNow());
    thumb = 0;
    run(mg(), 6 * FRAME_MS);
  }
  thumb = BTN_A | BTN_B;
  run(mg(), 4 * FRAME_MS);
  CHECK(mHalfNow() == 0, "B and A together (the exit) is silent");
  thumb = 0;
  run(mg(), 4 * FRAME_MS);
}

KC_TEST(music_play_octave_from_the_picker) {
  for (int o = -1; o <= 1; o++) {
    mFresh();
    if (o) {
      for (int i = 0; i < 2; i++) tap(mg(), o > 0 ? BTN_UP : BTN_DOWN, 60, 40);
    }
    CHECK(music::testOctShift() == o, "octave set (%d)", music::testOctShift());
    mPick(M_PLAY);
    thumb = BTN_A;
    run(mg(), 6 * FRAME_MS);
    CHECK(isNote(mHalfNow(), C6 + 12 * o), "octave %d: A sounds C%d (half %u)", 6 + o, 6 + o, mHalfNow());
    thumb = BTN_UP | BTN_LEFT | BTN_B;
    run(mg(), 6 * FRAME_MS);
    CHECK(isNote(mHalfNow(), C6 + 12 * o + 15), "...and the top, D# a ninth up (%u)", mHalfNow());
    thumb = 0;
    run(mg(), 4 * FRAME_MS);
  }
}

KC_TEST(music_play_legato_slide_and_release) {
  mFresh();
  mPick(M_PLAY);
  thumb = BTN_A | BTN_UP;
  run(mg(), 6 * FRAME_MS);
  CHECK(isNote(mHalfNow(), D6), "D6");
  thumb = BTN_A | BTN_RIGHT;  // the direction changes with A held: slides straight to F6
  int gaps = 0, f = 0;
  for (int i = 0; i < 8; i++) {
    run(mg(), FRAME_MS);
    if (!mHalfNow()) gaps++;
    if (isNote(mHalfNow(), F6)) f++;
  }
  CHECK(gaps == 0, "no gap in the slide (%d)", gaps);
  CHECK(f >= 5, "it arrives on F6 (%d frames of 8)", f);
  thumb = BTN_A | BTN_RIGHT | BTN_UP;  // a diagonal's two switches: the passing state lasts under a frame
  run(mg(), 25);
  thumb = BTN_A | BTN_RIGHT;
  run(mg(), 6 * FRAME_MS);
  CHECK(isNote(mHalfNow(), F6), "a blip of a diagonal does not move the note (%u)", mHalfNow());
  thumb = BTN_RIGHT;
  run(mg(), 3 * FRAME_MS);
  CHECK(mHalfNow() == 0 && !sound::holding(), "release silences");
  thumb = 0;
}

KC_TEST(music_play_roll_draws_the_sounding_note) {
  mFresh();
  mPick(M_PLAY);
  thumb = BTN_A;  // C: the bottom row
  run(mg(), 10 * FRAME_MS);
  CHECK(gfx::get(11, 11) == BR_MAX, "the sounding note is BR_MAX at the right edge, on its row");
  CHECK(gfx::get(9, 11) == BR_MID, "older bars are BR_MID");
  thumb = BTN_A | BTN_UP | BTN_LEFT;
  run(mg(), 6 * FRAME_MS);
  CHECK(gfx::get(11, 1) == BR_MAX, "the highest note is row 1");
  thumb = 0;
  run(mg(), 14 * 4 * FRAME_MS);
  Box b = box(1);
  CHECK(b.n == 1 && gfx::get(11, 11) == BR_LOW, "the roll empties when nothing sounds, but for the note the D-pad points at, dim (%d lit)", b.n);
  thumb = BTN_UP;  // D: a row up, still silent
  run(mg(), 2 * FRAME_MS);
  CHECK(gfx::get(11, 10) == BR_LOW && box(1).n == 1, "Up points at D: the dim pixel moves up a row");
  thumb = 0;
}

/* ---------------------------------------------------------------- *
 *  REC and LISTEN                                                   *
 * ---------------------------------------------------------------- */

struct Seg1 {
  int start, len;
  uint32_t half;
};

/* Frames with a note sounding, from the per-frame half periods. */
static std::vector<Seg1> segs(const std::vector<uint32_t>& h) {
  std::vector<Seg1> s;
  for (size_t i = 0; i < h.size(); i++) {
    if (!h[i]) continue;
    if (i && h[i - 1] == h[i]) {
      s.back().len++;
    } else {
      s.push_back({(int)i, 1, h[i]});
    }
  }
  return s;
}

static void frames(std::vector<uint32_t>& out, uint8_t held, int n) {
  thumb = held;
  for (int i = 0; i < n; i++) {
    run(mg(), FRAME_MS);
    out.push_back(mHalfNow());
  }
}

KC_TEST(music_rec_then_listen_reproduces_the_take) {
  mFresh();
  mPick(M_REC);
  CHECK(music::testScreen() == SC_REC, "in REC");
  std::vector<uint32_t> played;
  frames(played, 0, 30);  // nothing yet: recording waits for the first note
  CHECK(music::testScreen() == SC_REC, "REC waits for the first note");
  CHECK(gfx::get(0, 0) == BR_LOW, "armed: a dim dot in the corner");
  played.clear();
  frames(played, BTN_A | BTN_UP, 10);
  frames(played, 0, 5);
  frames(played, BTN_A | BTN_RIGHT, 17);
  frames(played, 0, 8);
  frames(played, BTN_B | BTN_LEFT, 6);  // high C#
  frames(played, BTN_B | BTN_DOWN, 4);  // a slide: no rest between
  int silent = 0;
  for (; music::testScreen() == SC_REC && silent < 300; silent++) frames(played, 0, 1);
  CHECK(music::testScreen() == SC_LISTEN, "REC goes to LISTEN by itself");
  CHECK(silent >= 196 && silent <= 204, "...after 4 s without a note (%d frames)", silent);
  CHECK(music::testTakeN() == 4, "four notes in the take (%u)", music::testTakeN());
  uint8_t p, rest;
  uint16_t dur;
  music::testTake(0, p, rest, dur);
  CHECK(p == 2 && rest == 0 && dur >= 9 && dur <= 11, "note 1: D, no rest, 10 frames (%u %u %u)", p, rest, dur);
  music::testTake(1, p, rest, dur);
  CHECK(p == 5 && rest >= 4 && rest <= 6 && dur >= 16 && dur <= 18, "note 2: F, a rest of 5, 17 frames (%u %u %u)", p, rest, dur);
  music::testTake(3, p, rest, dur);
  CHECK(p == 10 && rest == 0, "note 4 slid from note 3 with no rest (%u %u)", p, rest);

  /* the playback: the same notes at the same distances (a frame either way) */
  std::vector<uint32_t> heard;
  frames(heard, 0, 90);
  std::vector<Seg1> a = segs(played), b = segs(heard);

  while (a.size() > 4) a.pop_back();  // the REC run's tail is silence
  CHECK(b.size() >= 4, "LISTEN plays the notes (%zu segments)", b.size());
  if (a.size() >= 4 && b.size() >= 4) {
    for (int i = 0; i < 4; i++) {
      int da = a[i].start - a[0].start, db = b[i].start - b[0].start;
      CHECK(abs(da - db) <= 1, "note %d starts %d frames after the first in the take, %d in LISTEN", i + 1, da, db);
      CHECK(abs(a[i].len - b[i].len) <= 1, "note %d lasts %d frames in the take, %d in LISTEN", i + 1, a[i].len, b[i].len);
      CHECK(a[i].half == b[i].half, "note %d: the same pitch (%u, %u)", i + 1, a[i].half, b[i].half);
    }
  }
  /* it loops */
  std::vector<uint32_t> again;
  frames(again, 0, 200);
  CHECK(segs(again).size() >= 4, "it plays again (%zu notes in the next 4 s)", segs(again).size());
  thumb = 0;
}

KC_TEST(music_rec_blinks_while_recording) {
  mFresh();
  mPick(M_REC);
  thumb = BTN_A;
  run(mg(), 3 * FRAME_MS);
  thumb = 0;
  int on = 0, off = 0;
  for (int i = 0; i < 60; i++) {
    run(mg(), FRAME_MS);
    if (gfx::get(0, 0) == BR_HIGH) on++;
    else if (gfx::get(0, 0) == 0) off++;
    for (int x = 0; x < 12; x++)
      for (int y = 1; y < 12; y++) CHECK(gfx::get(x, y) != BR_HIGH, "no note is at the blink's light");
  }
  CHECK(on >= 15 && off >= 15, "the corner dot blinks (%d on, %d off in 60 frames)", on, off);
}

KC_TEST(music_rec_stops_when_the_memory_is_full) {
  mFresh();
  mPick(M_REC);
  int n = 0;
  while (music::testScreen() == SC_REC && n < 300) {
    thumb = BTN_A | ((n & 1) ? BTN_UP : BTN_RIGHT);
    run(mg(), 3 * FRAME_MS);
    thumb = 0;
    run(mg(), 2 * FRAME_MS);
    n++;
  }
  CHECK(music::testScreen() == SC_LISTEN, "a full memory ends the take");
  CHECK(music::testTakeN() == music::testTakeMax(), "the take is full (%u of %u)", music::testTakeN(), music::testTakeMax());
  CHECK(n == music::testTakeMax() || n == music::testTakeMax() + 1, "at once, not after 4 s (%d notes played)", n);
}

KC_TEST(music_rec_with_b_and_a_drops_the_gestures_notes) {
  music::testClear();
  boot();
  host::deadlineMs = 30000;
  host::buttonScript = nullptr;
  int idx = gameIndex("MUSIC");
  script({{300, 360, BTN_RIGHT},                    // REC
          {600, 660, BTN_A},                        // enter it
          {1000, 1200, BTN_A | BTN_UP},             // note 1
          {1400, 1640, BTN_A | BTN_RIGHT},          // note 2
          {2000, 2040, BTN_B},                      // the gesture: B first, a note of two frames
          {2040, 3700, BTN_B | BTN_A}});            // then A: held to the exit
  hw::watchdogEnable(true);
  randomSeed(1);
  engine::runGame((uint8_t)idx);
  CHECK(host::nowMs() < 6000, "the card was left with B + A (%u ms)", host::nowMs());
  CHECK(music::testScreen() == SC_REC, "...from REC (screen %u)", music::testScreen());
  CHECK(music::testTakeN() == 2, "the take keeps its two notes but not the gesture's (%u)", music::testTakeN());
  CHECK(!sound::holding(), "no tone held after");
  drainSound();
  CHECK(sound::halfPeriod() == 0, "silent after");
  host::buttonScript = nullptr;
  host::deadlineMs = 0;
}

KC_TEST(music_take_survives_leaving_the_card) {
  mFresh();
  mPick(M_REC);
  thumb = BTN_A;
  run(mg(), 8 * FRAME_MS);
  thumb = 0;
  run(mg(), 210 * FRAME_MS);
  CHECK(music::testTakeN() == 1, "a one-note take");
  uint8_t p, rest;
  uint16_t dur;
  music::testTake(0, p, rest, dur);
  /* another card runs, then this one again: the take is still there */
  const GameDef& d = gameNamed("DICE");
  start(d, 3);
  run(d, 500);
  start(mg(), 2);
  CHECK(music::testTakeN() == 1, "the take stays across other cards and a re-open");
  uint8_t p2, rest2;
  uint16_t dur2;
  music::testTake(0, p2, rest2, dur2);
  CHECK(p == p2 && rest == rest2 && dur == dur2, "...unchanged");
  mPick(M_LISTEN);
  run(mg(), 30 * FRAME_MS);
  CHECK(music::testScreen() == SC_LISTEN, "LISTEN opens on it");
}

KC_TEST(music_listen_pause_resume_back) {
  mFresh();
  mPick(M_REC);
  std::vector<uint32_t> sink;
  frames(sink, BTN_A, 20);  // a long note: 0.4 s
  thumb = 0;
  run(mg(), 210 * FRAME_MS);
  CHECK(music::testScreen() == SC_LISTEN, "REC ended in LISTEN");
  run(mg(), 14 * FRAME_MS);
  CHECK(mHalfNow() != 0, "the note sounds");
  tap(mg(), BTN_A, 60, 100);
  CHECK(mHalfNow() == 0, "A pauses: silent");
  run(mg(), 40 * FRAME_MS);
  CHECK(mHalfNow() == 0, "...and stays silent");
  tap(mg(), BTN_A, 60, 20);
  int voiced = 0;
  for (int i = 0; i < 100; i++) {
    run(mg(), FRAME_MS);
    voiced += mHalfNow() != 0;
  }
  CHECK(voiced > 5, "A again plays on (%d frames sounding)", voiced);
  tap(mg(), BTN_B, 60, 40);
  CHECK(music::testScreen() == SC_PICK, "B goes back to the picker");
  CHECK(music::testSel() == M_LISTEN, "...on LISTEN");
  CHECK(mHalfNow() == 0, "silent");
}

KC_TEST(music_listen_without_a_take_says_so) {
  mFresh();
  mPick(M_LISTEN);
  CHECK(music::testScreen() == SC_NOTAKE, "no take: a word");
  run(mg(), 300);
  CHECK(text::active(), "the word scrolls");
  Box b = box(1);
  int t = 0;
  while (music::testScreen() == SC_NOTAKE && t < 8000) {
    run(mg(), FRAME_MS);
    t += FRAME_MS;
  }
  CHECK(music::testScreen() == SC_PICK, "then back to the picker (%d ms)", t);
  CHECK(t < 4000, "briefly (%d ms)", t);
  (void)b;
}

/* ---------------------------------------------------------------- *
 *  METRONOME                                                        *
 * ---------------------------------------------------------------- */

static void mSetTempo(int bpm) {
  int guard = 0;
  while (music::testBpm() != bpm && guard++ < 1500) {
    thumb = music::testBpm() < bpm ? BTN_UP : BTN_DOWN;
    run(mg(), FRAME_MS);
    if (abs((int)music::testBpm() - bpm) <= 1) thumb = 0;
  }
  thumb = 0;
  run(mg(), 4 * FRAME_MS);
  if (music::testBpm() != bpm) {  // single steps to land exactly
    for (int i = 0; i < 12 && music::testBpm() != bpm; i++) tap(mg(), music::testBpm() < bpm ? BTN_UP : BTN_DOWN, 60, 40);
  }
  CHECK(music::testBpm() == bpm, "tempo set to %d (%u)", bpm, music::testBpm());
}

KC_TEST(music_metro_tempo_range_and_beats_per_bar) {
  mFresh();
  mPick(M_METRO);
  CHECK(music::testScreen() == SC_METRO && !music::testRunning(), "stopped in METRONOME");
  CHECK(music::testBpm() == 120 && music::testBeatsPerBar() == 4, "120 bpm, 4 beats a bar to start");
  tap(mg(), BTN_UP, 60, 40);
  CHECK(music::testBpm() == 121, "Up: +1");
  tap(mg(), BTN_DOWN, 60, 40);
  tap(mg(), BTN_DOWN, 60, 40);
  CHECK(music::testBpm() == 119, "Down: -1");
  thumb = BTN_DOWN;
  run(mg(), 20000);
  thumb = 0;
  CHECK(music::testBpm() == 40, "held Down stops at 40 (%u)", music::testBpm());
  thumb = BTN_UP;
  run(mg(), 20000);
  thumb = 0;
  CHECK(music::testBpm() == 208, "held Up stops at 208 (%u)", music::testBpm());
  const uint8_t want[] = {6, 1, 2, 3, 4};
  for (int i = 0; i < 5; i++) {
    tap(mg(), BTN_RIGHT, 60, 40);
    CHECK(music::testBeatsPerBar() == want[i], "Right: %u beats a bar (want %u)", music::testBeatsPerBar(), want[i]);
  }
  tap(mg(), BTN_LEFT, 60, 40);
  CHECK(music::testBeatsPerBar() == 3, "Left goes back (%u)", music::testBeatsPerBar());
  /* stopped: the tempo as digits */
  run(mg(), 2 * FRAME_MS);
  Box b = box(BR_HIGH, BR_HIGH, 2, 6);
  CHECK(b.n > 12 && b.x0 >= 1 && b.x1 <= 11, "the tempo is on the screen in digits (%d px)", b.n);
}

KC_TEST(music_metro_keeps_time_at_40_120_208) {
  const int rates[3] = {40, 120, 208};
  for (int r = 0; r < 3; r++) {
    int bpm = rates[r];
    mFresh();
    mPick(M_METRO);
    mSetTempo(bpm);
    tap(mg(), BTN_A, 60, 0);
    CHECK(music::testRunning(), "A starts it");
    uint32_t t0 = host::nowMs();
    uint16_t b0 = music::testBeats();
    uint32_t minutes = 12;
    host::deadlineMs = 4000000;
    run(mg(), minutes * 60000);
    uint32_t dt = host::nowMs() - t0;
    double beats = music::testBeats() - b0;
    double want = bpm * (dt / 60000.0);
    CHECK(fabs(beats - want) <= want * 0.005, "%d bpm: %.0f beats in %.1f min, want %.1f (within 0.5%%)", bpm, beats, dt / 60000.0, want);
    tap(mg(), BTN_A, 60, 40);
    CHECK(!music::testRunning(), "A stops it");
    run(mg(), 2000);
    uint16_t stopped = music::testBeats();
    run(mg(), 2000);
    CHECK(music::testBeats() == stopped, "no beats while stopped");
  }
}

KC_TEST(music_metro_accent_and_pulse) {
  mFresh();
  mPick(M_METRO);
  mSetTempo(120);
  uint16_t last = music::testBeats();
  thumb = BTN_A;  // start: the first beat is on the first frame that sees A
  int seen = 0;
  uint8_t order[12];
  uint32_t hi = 0, lo = 0;
  int downPx = 0, offPx = 0;
  for (int i = 0; i < 400 && seen < 12; i++) {
    run(mg(), FRAME_MS);
    if (i == 3) thumb = 0;
    if (music::testBeats() != last) {
      last = music::testBeats();
      order[seen++] = music::testBeatNo();
      uint32_t h = mHalfNow();
      Box b = box(BR_MID, BR_MAX, 0, 8);
      if (music::testBeatNo() == 0) {
        hi = h;
        downPx = b.n;
        CHECK(gfx::get(5, 3) == BR_HIGH, "the downbeat's pulse is BR_HIGH");
      } else {
        lo = h;
        offPx = b.n;
        CHECK(gfx::get(5, 3) == BR_MID, "the other beats' pulse is BR_MID");
      }
    }
  }
  CHECK(seen == 12, "twelve beats seen");
  for (int i = 0; i < seen; i++) CHECK(order[i] == i % 4, "beat %d is %u in the bar", i, order[i]);
  CHECK(abs((int)hi - 2000) < 20, "a high click on beat 1 (half period %u, 4 kHz)", hi);
  CHECK(abs((int)lo - 3333) < 40, "a lower one on the others (half period %u, 2.4 kHz)", lo);
  CHECK(downPx > offPx, "the downbeat's pulse is bigger (%d vs %d px)", downPx, offPx);
  run(mg(), 400);
  Box b = box(BR_MID, BR_MAX, 0, 8);
  CHECK(b.n == 0, "the pulse fades between beats (%d px lit)", b.n);
  thumb = 0;
}

KC_TEST(music_metro_two_beats_a_bar_and_six) {
  for (int k = 0; k < 2; k++) {
    mFresh();
    mPick(M_METRO);
    mSetTempo(180);
    tap(mg(), k ? BTN_RIGHT : BTN_LEFT, 60, 40);  // 6 / 3
    tap(mg(), k ? BTN_RIGHT : BTN_LEFT, 60, 40);  // 1 / 2
    int bar = music::testBeatsPerBar();
    tap(mg(), BTN_A, 60, 0);
    uint16_t last = music::testBeats();
    int downs = 0, beats = 0;
    for (int i = 0; i < 1500 && beats < 24; i++) {
      run(mg(), FRAME_MS);
      if (music::testBeats() != last) {
        last = music::testBeats();
        beats++;
        downs += music::testBeatNo() == 0;
      }
    }
    CHECK(downs == (24 + bar - 1) / bar, "%d beats a bar: %d accents in 24 beats", bar, downs);
  }
}

/* ---------------------------------------------------------------- *
 *  MORSE                                                            *
 * ---------------------------------------------------------------- */

static const char* const MORSE_TBL[26] = {".-",   "-...", "-.-.", "-..",  ".",   "..-.", "--.",  "....", "..",
                                          ".---", "-.-",  ".-..", "--",   "-.",  "---",  ".--.", "--.-", ".-.",
                                          "...",  "-",    "..-",  "...-", ".--", "-..-", "-.--", "--.."};

/* Key a pattern: a dot is `dot` ms down, a dash `dash`; a dot's gap between, then a pause long enough to end the letter. */
static void mKey(const char* pat, int dot, int dash, int after = 1000) {
  for (const char* c = pat; *c; c++) {
    thumb = BTN_A;
    run(mg(), *c == '-' ? dash : dot);
    thumb = 0;
    run(mg(), 100);
  }
  run(mg(), after);
}

static void mSetWpm(int w) {
  int guard = 0;
  while (music::testWpm() != w && guard++ < 400) tap(mg(), music::testWpm() < w ? BTN_UP : BTN_DOWN, 60, 40);
  CHECK(music::testWpm() == w, "speed %d wpm (%u)", w, music::testWpm());
}

KC_TEST(music_morse_decodes_letters_and_digits) {
  mFresh();
  mPick(M_MORSE);
  CHECK(music::testScreen() == SC_MORSE && music::testWpm() == 10, "MORSE at 10 wpm");
  /* at 10 wpm a dot is 120 ms: a dash is a press of 240 ms or more */
  mKey(".-", 80, 400);
  CHECK(music::testShown() == 'A', "'.-' is A (%c)", music::testShown());
  Box b = box(BR_HIGH, BR_HIGH, 2, 8);
  CHECK(b.n > 8, "the letter is shown big (%d px)", b.n);
  mKey("...", 80, 400);
  CHECK(music::testShown() == 'S', "'...' is S (%c)", music::testShown());
  mKey("-----", 80, 400);
  CHECK(music::testShown() == '0', "'-----' is 0 (%c)", music::testShown());
  mKey("....-", 80, 400);
  CHECK(music::testShown() == '4', "'....-' is 4 (%c)", music::testShown());
  for (int i = 0; i < 26; i++) {
    mKey(MORSE_TBL[i], 80, 400, 700);
    CHECK(music::testShown() == 'A' + i, "%s is %c (%c)", MORSE_TBL[i], 'A' + i, music::testShown());
  }
  mKey(".-.-.-", 80, 400);
  CHECK(music::testShown() == '?', "an unknown pattern (a period) gives ? (%c)", music::testShown());
  b = box(BR_HIGH, BR_HIGH, 2, 8);
  CHECK(b.n > 5, "the ? is drawn (%d px)", b.n);
  mKey("-.-.-.-", 80, 400);
  CHECK(music::testShown() == '?', "a seven-element pattern gives ? (%c)", music::testShown());
}

KC_TEST(music_morse_key_sounds_while_held) {
  mFresh();
  mPick(M_MORSE);
  thumb = BTN_A;
  run(mg(), 4 * FRAME_MS);
  CHECK(isNote(mHalfNow(), B6), "A sounds about 2 kHz (%u)", mHalfNow());
  thumb = 0;
  run(mg(), 4 * FRAME_MS);
  CHECK(mHalfNow() == 0, "silent when let go");
  run(mg(), 1500);
}

KC_TEST(music_morse_speed_sets_the_dot_dash_threshold) {
  mFresh();
  mPick(M_MORSE);
  mKey(".", 150, 150);
  CHECK(music::testShown() == 'E', "at 10 wpm a 150 ms press is a dot: E (%c)", music::testShown());
  mSetWpm(20);
  mKey(".", 150, 150);
  CHECK(music::testShown() == 'T', "at 20 wpm (dot 60 ms) it is a dash: T (%c)", music::testShown());
  tap(mg(), BTN_UP, 60, 40);
  CHECK(music::testWpm() == 20, "20 is the top");
  mSetWpm(5);
  mKey("-", 150, 400);
  CHECK(music::testShown() == 'E', "at 5 wpm (dot 240 ms, a dash from 480) 400 ms is still a dot (%c)", music::testShown());
  mKey("-", 150, 520);
  CHECK(music::testShown() == 'T', "...and 520 ms is a dash (%c)", music::testShown());
  mKey(".", 150, 150);
  CHECK(music::testShown() == 'E', "a 150 ms press is a dot");
  tap(mg(), BTN_DOWN, 60, 40);
  CHECK(music::testWpm() == 5, "5 is the bottom");
  /* the gap that ends a letter is 3 dots: at 5 wpm (720 ms) a pause of 500 ms does not end it */
  thumb = BTN_A;
  run(mg(), 150);
  thumb = 0;
  run(mg(), 500);
  CHECK(music::testShown() == 'E' || music::testShown() == 0, "still waiting inside the gap");
  thumb = BTN_A;
  run(mg(), 150);
  thumb = 0;
  run(mg(), 1000);
  CHECK(music::testShown() == 'I', "two dots 500 ms apart at 5 wpm are I (%c)", music::testShown());
}

KC_TEST(music_morse_challenge_right_and_wrong) {
  mFresh(3);
  mPick(M_MORSE);
  /* right */
  tap(mg(), BTN_B, 60, 40);
  CHECK(music::testSending(), "B: the board sends a letter");
  char target = music::testTarget();
  CHECK(target >= 'A' && target <= 'Z', "a letter A-Z (%c)", target);
  int tones = 0, lit = 0;
  bool was = false;
  for (int i = 0; i < 1000 && music::testSending(); i++) {
    run(mg(), FRAME_MS);
    bool now = mHalfNow() != 0;
    if (now && !was) tones++;
    if (now && isNote(mHalfNow(), B6)) lit += box(BR_HIGH, BR_HIGH).n > 0;
    was = now;
  }
  CHECK(!music::testSending(), "the sending ends");
  CHECK(tones == (int)strlen(MORSE_TBL[target - 'A']), "%zu elements sounded for %c (%d)", strlen(MORSE_TBL[target - 'A']), target, tones);
  CHECK(lit > 0, "its elements blink on the screen");
  CHECK(music::testTarget() == target, "it waits for the answer");
  mKey(MORSE_TBL[target - 'A'], 80, 400, 0);
  bool right = false;
  uint32_t half = 0;
  for (int i = 0; i < 100; i++) {
    run(mg(), FRAME_MS);
    if (!music::testTarget()) {
      half = mHalfNow();
      right = true;
      break;
    }
  }
  CHECK(right, "the right answer is taken");
  CHECK(half && half < 4000, "a chime (half period %u)", half);
  CHECK(music::testShown() == target, "the letter is shown (%c)", music::testShown());
  run(mg(), 1500);

  /* wrong */
  tap(mg(), BTN_B, 60, 40);
  target = music::testTarget();
  CHECK(target >= 'A' && target <= 'Z', "another letter (%c)", target);
  for (int i = 0; i < 1000 && music::testSending(); i++) run(mg(), FRAME_MS);
  const char* wrong = strcmp(MORSE_TBL[target - 'A'], "...") ? "..." : "---";
  mKey(wrong, 80, 400, 0);
  half = 0;
  for (int i = 0; i < 100; i++) {
    run(mg(), FRAME_MS);
    if (!music::testTarget()) {
      half = mHalfNow();
      break;
    }
  }
  CHECK(half > 4000, "a wrong answer is a low buzz (half period %u)", half);
  CHECK(music::testShown() == target, "...and the letter is shown (%c, wanted %c)", music::testShown(), target);
  run(mg(), 1500);
  thumb = 0;
}

/* ---------------------------------------------------------------- *
 *  All modes through the engine                                     *
 * ---------------------------------------------------------------- */

KC_TEST(music_every_mode_draws_inside_the_levels) {
  for (int m = 0; m < 5; m++) {
    mFresh();
    mPick(m);
    uint8_t held[6] = {BTN_A, BTN_UP, BTN_A | BTN_RIGHT, BTN_B | BTN_LEFT, BTN_DOWN, BTN_A};
    for (int i = 0; i < 60; i++) {
      thumb = held[i % 6];
      run(mg(), 3 * FRAME_MS);
      for (int j = 0; j < 144; j++) CHECK(display::fb[j] < BR_LEVELS, "mode %d: a pixel above BR_MAX", m);
    }
    thumb = 0;
    run(mg(), FRAME_MS);
    sound::stop();
  }
}
