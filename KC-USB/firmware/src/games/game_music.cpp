/*
 * MUSIC — a card of five small tools for the piezo. Opening it shows a
 * picker: one icon per mode and the mode's name scrolling once it has been
 * on for 0.7 s; Left / Right choose, A enters. Up / Down on PLAY's icon set
 * the octave (5, 6 or 7; 6 at first: the piezo is quiet below ~1 kHz; three
 * pips on the right edge). A small cross in the corner says the volume is
 * OFF. The picker opens on the last mode used. The way out of the card is
 * the engine's B + A hold; B alone leaves a mode only where B has no other
 * job (LISTEN, METRONOME while stopped).
 *
 *  PLAY      the instrument. The D-pad picks the note, A sounds it while
 *            held, B sounds it a semitone up while held. No direction = C,
 *            Up = D, Up + Right = E, Right = F, Down + Right = G, Down = A,
 *            Down + Left = B, Left = the high C, Up + Left = the high D.
 *            A change of direction while a button is held slides to the
 *            new note with no gap (and one that lasted a single frame is
 *            ignored: a diagonal's two switches never close together).
 *            A and B together are the exit gesture: silent, never a note.
 *            The picture is a piano roll scrolling left (a column every
 *            80 ms): each note a bar at the row of its pitch, the sounding
 *            one BR_MAX at the right edge, the past BR_MID; silent, the
 *            note the D-pad points at waits at the right edge, BR_LOW.
 *  REC       the same instrument, writing a take: each note's pitch, the
 *            rest before it and its length, in frames (20 ms), 3 bytes a
 *            note, up to TAKE_MAX notes, in RAM (kept through sleep and
 *            across the other cards, lost with the cell; not the engine's
 *            saved state: that is LANTERN's). It starts at the first
 *            note (the old take goes then) and stops after 4 s without
 *            a note or when the memory is full, and goes to LISTEN. A dot
 *            in the top left corner (row 0 never holds a note): dim until
 *            the first note, then blinking at BR_HIGH. Left with B + A
 *            mid-take, the take keeps its notes but not the one the
 *            gesture itself started (a note under 120 ms old when both
 *            buttons are down).
 *  LISTEN    plays the take back, in a loop, with the roll; A pauses and
 *            resumes (the roll stops and the dot on row 0, which shows
 *            where in the take it is, blinks), B goes back to the picker.
 *            With no take it says NO TAKE and returns to the picker.
 *  METRONOME Up / Down tempo 40-208 bpm (the step grows to 5 after 1.2 s
 *            held), Left / Right beats a bar (1, 2, 3, 4, 6), A starts and
 *            stops, B (stopped) is back. A high click on beat 1 and a
 *            lower one on the others, each with a pulse: a 6 x 6 block at
 *            BR_HIGH on the downbeat, a 4 x 4 one at BR_MID on the others,
 *            fading in 0.2 s; the beat's pip on row 10 is lit. Stopped:
 *            the tempo in the 3x5 digits and the beats as pips. The beats
 *            ride an accumulator of frame time (bpm x 20 per frame against
 *            60000), so the tempo never drifts.
 *  MORSE     A is the key: the piezo sounds (B6, ~2 kHz) while it is held;
 *            a press under 2 dots is a dot, longer a dash (a dot is 1200 /
 *            wpm ms); 3 dots of silence end the letter, which is shown big
 *            (A-Z, 0-9; any other pattern gives ?). The pattern so far is
 *            on row 11 (a dot 1 pixel, a dash 2). Up / Down: speed 5-20
 *            wpm (10 at first; the number shows for a second). B: the board
 *            sends a random letter (its dots and dashes sounding and blinking in
 *            the middle, a dash is 3 dots, then a dim ? for your turn); key
 *            it back: right = a chime, wrong = a low buzz and the letter
 *            shown. B again: another letter.
 *
 * Levels: the picker's icons BR_HIGH (the menu's BR_MAX would draw several
 * times as much, for a keyboard), its bar BR_MAX / BR_LOW; the roll BR_MAX / BR_MID; the pulse BR_HIGH, BR_MID, BR_LOW; digits
 * BR_HIGH; the letter BR_HIGH; the pips BR_MID / BR_HIGH. Nothing big above BR_MID.
 *
 * Sound: the volume is the menu's, never changed here. The instrument and
 * the key use sound::hold() (a tone for as long as it is held, retuned at
 * once); the metronome's clicks and the Morse answers are effects.
 *
 * No score. RAM: statics only (TAKE_MAX notes of 3 bytes is nearly all of it).
 */
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"
#include "text.h"

namespace music {

#define TAKE_MAX 92        // notes a take holds: 276 bytes
#define ROLL_FRAMES 4      // a roll column is 80 ms
#define STOP_FRAMES 200    // 4 s without a note ends a take
#define GESTURE_FRAMES 6   // a note this young when B + A are both down was the gesture's
#define LEAD_FRAMES 8      // LISTEN's silence before the first note
#define LOOP_FRAMES 30     // ... and after the last one, before the take starts again
#define NAME_SETTLE 35     // frames (700 ms) on a mode before its name scrolls
#define BPM_MIN 40
#define BPM_MAX 208
#define WPM_MIN 5
#define WPM_MAX 20
#define SPEED_SHOW_MS 1000
#define LETTER_SHOW_MS 1500
#define MORSE_PITCH B6     // 1976 Hz

enum Mode : uint8_t { M_PLAY, M_REC, M_LISTEN, M_METRO, M_MORSE, N_MODES };
/* The screens: the picker, one per mode (mode + 1), and LISTEN's "no take". */
enum Screen : uint8_t { S_PICK, S_PLAY, S_REC, S_LISTEN, S_METRO, S_MORSE, S_NOTAKE };

/* ---- sound ---- */
const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(60), GAP(8), NT(E6, 1), NT(G6, 1), NT(C7, 1), NT(B6, 1), NT(D7, 1), NT(G6, 1), NT(E7, 2),
    NT(D7, 1), NT(C7, 4), TUNE_END};

static const Sfx FX_BEAT_HI[] PROGMEM = {{4000, 4000, 14, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_BEAT_LO[] PROGMEM = {{2400, 2400, 9, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_RIGHT[] PROGMEM = {{2600, 2600, 50, SFX_TONE}, {0, 0, 15, 0}, {3900, 3900, 110, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_WRONG[] PROGMEM = {{800, 400, 250, SFX_NOISE}, {0, 0, 0, 0}};

/* ---- the state ----
   These stay plain statics, outside the game pool (struct Pool below): the
   last mode, the settings and the take are kept across the other cards
   (and through sleep), which the pool isn't (engine.h, "The game pool"). */

static uint8_t sel;         // the mode under the picker's cursor: the last one used
static int8_t octShift;     // -1, 0, +1: octave 5, 6, 7 (0 at first = 6)
static uint8_t bpm;         // 0 = not yet set (120)
static uint8_t beatsIdx;    // 0..4 steps from the default 4 beats a bar, round 1, 2, 3, 4, 6
static uint8_t wpm;         // 0 = not yet set (10)

static uint8_t takeN, takeBase;  // the take: its notes, the MIDI note its pitch 0 is
static uint8_t take[TAKE_MAX * 3];

struct Pick { uint8_t settle, acc; };
struct Inst {                    // PLAY and REC
  uint8_t cur, lastD, pitch;     // direction's semitone (kept), as of the last frame, the note now
  bool on, started;              // a note is sounding; REC has begun (the first note came)
  uint8_t restCnt;               // frames since the last note ended (REC; stands still in a note)
  uint16_t durCnt;               // frames the note has sounded
  uint8_t blink;
};
struct Listen { uint8_t idx, phase; uint16_t left; bool paused; uint8_t blink; };
struct Metro { bool running; uint8_t beat, age; uint32_t acc; uint16_t beatsTotal; };
struct Morse {
  uint8_t bits;                  // the pattern keyed: 1, then 0 = dot / 1 = dash for each element (255: too long)
  bool keying;
  uint16_t keyMs, gapMs;
  char target, shown;            // the letter asked for (0: none), the one on the screen (0: none)
  uint16_t showMs;
  bool showNum;                  // the screen shows the speed instead
  bool sending;
  uint8_t sBits, sI, sN;         // the letter being sent: its code, the element, how many
  int16_t sLeft;
  bool sTone;
};

static uint8_t beatsPerBar() {  // 1, 2, 3, 4, 6, from 4 (beatsIdx 0)
  uint8_t i = (uint8_t)((beatsIdx + 3) % 5);
  return i < 4 ? (uint8_t)(i + 1) : 6;
}
static uint8_t tempo() { return bpm ? bpm : 120; }
static uint8_t speed() { return wpm ? wpm : 10; }
static uint8_t baseNote() { return (uint8_t)(C6 + 12 * octShift); }

/* ---- icons ---- */

static const uint16_t ICON[12] PROGMEM = {
  0x000, 0x7F8, 0x7F8, 0x408, 0x408, 0x408,
  0x408, 0x60C, 0x70E, 0x70E, 0x204, 0x000
};
static const uint16_t ICON_PLAY[12] PROGMEM = {
  0x000, 0x000, 0x3FF, 0x26D, 0x26D, 0x26D,
  0x26D, 0x249, 0x249, 0x3FF, 0x000, 0x000
};
static const uint16_t ICON_REC[12] PROGMEM = {
  0x000, 0x0F0, 0x30C, 0x4F2, 0x5FA, 0x9F9,
  0x9F9, 0x5FA, 0x4F2, 0x30C, 0x0F0, 0x000
};
static const uint16_t ICON_LISTEN[12] PROGMEM = {
  0x000, 0x008, 0x08C, 0x50F, 0x24F, 0x24F,
  0x24F, 0x24F, 0x50F, 0x08C, 0x008, 0x000
};
static const uint16_t ICON_METRO[12] PROGMEM = {
  0x000, 0x030, 0x248, 0x148, 0x0C4, 0x0C4,
  0x0A4, 0x092, 0x08A, 0x3FE, 0x000, 0x000
};
static const uint16_t ICON_MORSE[12] PROGMEM = {
  0x000, 0x000, 0x3F6, 0x3F6, 0x000, 0x000,
  0x5BF, 0x5BF, 0x000, 0x000, 0xFDA, 0x000
};
static const uint16_t* const ICONS[N_MODES] PROGMEM = {ICON_PLAY, ICON_REC, ICON_LISTEN, ICON_METRO, ICON_MORSE};

/* The five names and the "no take" word in one string: an object of 8 bytes
   or less is put in RAM on this chip (-msmall-data-limit), and a card's
   RAM is counted. */
static const char WORDS[] PROGMEM = "PLAY\0REC\0LISTEN\0METRONOME\0MORSE\0NO TAKE";
#define W_NOTAKE N_MODES
static const char* word(uint8_t i) {
  const char* p = WORDS;
  while (i--) {
    while (pgm_read_byte(p++)) {}
  }
  return p;
}

/* ---- the take ---- */

/* A note: pitch 0..15 (semitones over the take's base), rest 0..255 and
   length 1..4095 frames, in 24 bits. */
static void takeAdd(uint8_t p, uint8_t rest, uint16_t dur) {
  if (takeN >= TAKE_MAX) return;
  uint32_t v = (uint32_t)p | ((uint32_t)rest << 4) | ((uint32_t)dur << 12);
  uint8_t* t = take + takeN * 3;
  t[0] = (uint8_t)v;
  t[1] = (uint8_t)(v >> 8);
  t[2] = (uint8_t)(v >> 16);
  takeN++;
}

static void takeGet(uint8_t i, uint8_t& p, uint8_t& rest, uint16_t& dur) {
  const uint8_t* t = take + i * 3;
  uint32_t v = (uint32_t)t[0] | ((uint32_t)t[1] << 8) | ((uint32_t)t[2] << 16);
  p = (uint8_t)(v & 15);
  rest = (uint8_t)((v >> 4) & 255);
  dur = (uint16_t)(v >> 12);
}

/* ---- screens ---- */

/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  uint8_t screen;
  uint8_t roll[MATRIX_W];   // the piano roll: 0 = nothing, else row + 1
  uint8_t rollAcc;
  union {
    Pick pick;
    Inst inst;
    Listen listen;
    Metro metro;
    Morse morse;
  } u;
};
GAME_POOL(Pool);

static void enter(uint8_t s) {
  sound::release();
  input::flush();  // the A that chose this screen must be lifted first
  text::stop();
  memset(&P.u, 0, sizeof(P.u));
  memset(P.roll, 0, sizeof(P.roll));
  P.rollAcc = 0;
  P.screen = s;
  if (s >= S_PLAY && s <= S_MORSE) sel = (uint8_t)(s - 1);
  gfx::clear();
}

/* The card's way out (engine::onLeave): a take cut short keeps its notes. */
static void leave() {
  if (P.screen == S_REC && P.u.inst.on) {
    bool both = (input::buttons() & EXIT_BUTTONS) == EXIT_BUTTONS;
    if (!both && P.u.inst.durCnt > GESTURE_FRAMES) takeAdd(P.u.inst.pitch, P.u.inst.restCnt, P.u.inst.durCnt);
    P.u.inst.on = false;
    sound::release();
  }
}

void reset() {
  engine::onLeave = leave;
  enter(S_PICK);
  P.u.pick.settle = 0;
}

/* ---- the piano roll ---- */

/* Rows of the 16 pitches (semitones over the base, C D E F G A B high C and D with the
   semitone up on each): row 0 is the lowest (drawn at y = 11), 10 the
   highest (y = 1); a sharp shares the row of its natural but D# and G#. */
static const uint8_t ROWS[16] PROGMEM = {0, 0, 1, 2, 3, 4, 4, 5, 6, 7, 7, 8, 9, 9, 10, 10};

static void rollTick(bool live, uint8_t pitch) {
  if (++P.rollAcc >= ROLL_FRAMES) {
    P.rollAcc = 0;
    memmove(P.roll, P.roll + 1, MATRIX_W - 1);
    P.roll[MATRIX_W - 1] = 0;
  }
  if (live) P.roll[MATRIX_W - 1] = (uint8_t)(pgm_read_byte(&ROWS[pitch]) + 1);
}

static void rollDraw(bool live) {
  for (uint8_t c = 0; c < MATRIX_W; c++) {
    if (!P.roll[c]) continue;
    gfx::px((int8_t)c, (int8_t)(12 - P.roll[c]), (c == MATRIX_W - 1 && live) ? BR_MAX : BR_MID);
  }
}

/* ---- PLAY and REC ---- */

/* The note ring, by (dx + 1) * 3 + (dy + 1): Up is dy -1. */
static const uint8_t RING[9] PROGMEM = {14, 12, 11, 2, 0, 9, 4, 5, 7};

/* LISTEN: the take from its start, or, with none, a word and back to the picker. */
static void goListen() {
  if (!takeN) {
    enter(S_NOTAKE);
    sel = M_LISTEN;
    text::startP(word(W_NOTAKE));
    return;
  }
  enter(S_LISTEN);
  uint8_t p, rest;
  uint16_t dur;
  takeGet(0, p, rest, dur);
  P.u.listen.left = (uint16_t)(LEAD_FRAMES + rest);
}

/* REC is over (4 s of silence, or the memory is full): back to the take. */
static bool recFull(bool rec) {
  if (!rec || takeN < TAKE_MAX) return false;
  goListen();
  return true;
}

/* A note ended (REC): it goes in the take. */
static void closeNote(bool rec) {
  Inst& s = P.u.inst;
  if (rec && s.started) {
    takeAdd(s.pitch, s.restCnt, s.durCnt);
    s.restCnt = 0;
  }
  s.on = false;
}

static void instrument(bool rec) {
  Inst& s = P.u.inst;
  uint8_t b = input::buttons();
  bool a = b & BTN_A, bb = b & BTN_B;
  uint8_t d = pgm_read_byte(&RING[(input::dx() + 1) * 3 + (input::dy() + 1)]);
  if (a && bb) {  // B + A: the exit gesture, silent
    if (s.on) {
      bool young = rec && s.durCnt <= GESTURE_FRAMES;
      if (young) {  // started by the gesture: dropped, its rest still counts
        s.restCnt = (uint8_t)(s.restCnt + s.durCnt > 255 ? 255 : s.restCnt + s.durCnt);
        s.on = false;
        if (!takeN) s.started = false;
      } else {
        closeNote(rec);
      }
    }
    s.lastD = d;
    sound::release();
    if (recFull(rec)) return;
    if (rec && s.started && s.restCnt < 255) s.restCnt++;
    if (rec && s.started && s.restCnt >= STOP_FRAMES) goListen();
    return;
  }
  if (a || bb) {
    if (!s.on || d == s.lastD) s.cur = d;  // a new direction counts once it has lasted a frame
    uint8_t p = (uint8_t)(s.cur + (bb ? 1 : 0));
    if (s.on && p != s.pitch) {
      closeNote(rec);
      if (recFull(rec)) return;
    }
    if (!s.on) {
      if (rec && !s.started) {
        s.started = true;
        takeN = 0;
        takeBase = baseNote();
        s.restCnt = 0;
      }
      s.on = true;
      s.pitch = p;
      s.durCnt = 0;
    }
    if (s.durCnt < 4095) s.durCnt++;
    sound::hold((uint8_t)(baseNote() + p));
    s.lastD = d;
    return;
  }
  s.lastD = d;
  sound::release();
  if (s.on) {
    closeNote(rec);
    if (recFull(rec)) return;  // the memory is full: that is the take
  }
  if (rec && s.started && s.restCnt < 255) s.restCnt++;
  if (rec && s.started && s.restCnt >= STOP_FRAMES) goListen();
}

static void drawInst(bool rec) {
  Inst& s = P.u.inst;
  rollTick(s.on, s.pitch);
  gfx::clear();
  rollDraw(s.on);
  if (!s.on) {  // silent: the note the D-pad points at waits at the right edge, dim (A sounds it)
    /* (until 2026-11-22 PLAY opened on a dark screen and a newcomer had nothing to go by: found
       playing the tools on the simulator) */
    uint8_t d = pgm_read_byte(&RING[(input::dx() + 1) * 3 + (input::dy() + 1)]);
    gfx::px(MATRIX_W - 1, (int8_t)(11 - pgm_read_byte(&ROWS[d])), BR_LOW);
  }
  if (rec) {
    s.blink++;
    if (!s.started) gfx::px(0, 0, BR_LOW);
    else if ((s.blink / 12) & 1) gfx::px(0, 0, BR_HIGH);
  }
}

/* ---- LISTEN ---- */

enum { L_REST, L_NOTE };

static void listen() {
  Listen& s = P.u.listen;
  if (input::pressed(BTN_B)) {
    enter(S_PICK);
    return;
  }
  if (input::pressed(BTN_A)) s.paused = !s.paused;
  bool live = false;
  uint8_t pitch = 0;
  if (!s.paused) {
    uint8_t p, rest;
    uint16_t dur;
    while (s.left == 0) {
      if (s.phase == L_REST) {
        s.phase = L_NOTE;
        takeGet(s.idx, p, rest, dur);
        s.left = dur;
      } else {
        s.phase = L_REST;
        if (++s.idx >= takeN) {  // the end: a breath, and again
          s.idx = 0;
          takeGet(0, p, rest, dur);
          s.left = (uint16_t)(LOOP_FRAMES + rest);
        } else {
          takeGet(s.idx, p, rest, dur);
          s.left = rest;
        }
      }
    }
    s.left--;
    if (s.phase == L_NOTE) {
      takeGet(s.idx, pitch, rest, dur);
      live = true;
      sound::hold((uint8_t)(takeBase + pitch));
    } else {
      sound::release();
    }
    rollTick(live, pitch);
    s.blink = 0;
  } else {
    sound::release();
    s.blink++;
  }
  gfx::clear();
  rollDraw(live);
  if (!s.paused || ((s.blink / 12) & 1)) gfx::px((int8_t)((uint16_t)s.idx * (MATRIX_W - 1) / takeN), 0, BR_MID);
}

static void noTake() {
  Pick& s = P.u.pick;
  if (input::pressed(BTN_B)) {
    enter(S_PICK);
    return;
  }
  s.acc = (uint8_t)(s.acc + FRAME_MS);
  while (s.acc >= TEXT_STEP_MS) {
    s.acc = (uint8_t)(s.acc - TEXT_STEP_MS);
    if (!text::step()) {
      enter(S_PICK);
      return;
    }
  }
}

/* ---- METRONOME ---- */

static void beat() {
  Metro& m = P.u.metro;
  m.age = 0;
  m.beat = (uint8_t)(m.beatsTotal % beatsPerBar());
  m.beatsTotal++;
  sound::sfx(m.beat == 0 ? FX_BEAT_HI : FX_BEAT_LO);
}

static void drawPips(int8_t y, int8_t lit, uint8_t on, uint8_t off) {
  uint8_t n = beatsPerBar();
  int8_t x0 = (int8_t)((MATRIX_W - (2 * n - 1)) / 2);
  for (uint8_t i = 0; i < n; i++) gfx::px((int8_t)(x0 + 2 * i), y, (int8_t)i == lit ? on : off);
}

static void metro() {
  Metro& m = P.u.metro;
  if (input::pressed(BTN_A)) {
    m.running = !m.running;
    if (m.running) {
      m.acc = 60000;  // the first beat is now
      m.beatsTotal = 0;
      m.age = 255;
    }
  } else if (!m.running && input::pressed(BTN_B)) {
    enter(S_PICK);
    return;
  }
  uint8_t t = tempo();
  uint8_t step = (input::heldMs(BTN_UP) > 1200 || input::heldMs(BTN_DOWN) > 1200) ? 5 : 1;
  if (input::repeated(BTN_UP)) t = (uint8_t)(t + step > BPM_MAX ? BPM_MAX : t + step);
  if (input::repeated(BTN_DOWN)) t = (uint8_t)(t < BPM_MIN + step ? BPM_MIN : t - step);
  bpm = t;
  if (input::repeated(BTN_RIGHT)) beatsIdx = (uint8_t)((beatsIdx + 1) % 5);
  if (input::repeated(BTN_LEFT)) beatsIdx = (uint8_t)((beatsIdx + 4) % 5);

  if (m.running) {
    if (m.age < 255) m.age++;
    if (m.acc >= 60000) {
      m.acc -= 60000;
      beat();
    }
    m.acc += (uint32_t)FRAME_MS * t;
  }

  gfx::clear();
  if (!m.running) {
    gfx::number(t >= 100 ? 11 : 8, 2, t, BR_HIGH);
    drawPips(10, -1, BR_MID, BR_MID);
    return;
  }
  bool down = m.beat == 0;
  uint8_t a = m.age;
  if (down) {
    uint8_t v = a < 3 ? BR_HIGH : a < 6 ? BR_MID : a < 9 ? BR_LOW : BR_OFF;
    if (v) gfx::fillRect(3, 1, 6, 6, v);
  } else {
    uint8_t v = a < 3 ? BR_MID : a < 6 ? BR_LOW : BR_OFF;
    if (v) gfx::fillRect(4, 2, 4, 4, v);
  }
  drawPips(10, m.beat, BR_HIGH, BR_LOW);
}

/* ---- MORSE ---- */

/* A code: 1, then a 0 for each dot and a 1 for each dash. */
static constexpr uint8_t enc(const char* s) {
  uint8_t v = 1;
  while (*s) v = (uint8_t)((v << 1) | (*s++ == '-'));
  return v;
}

/* A-Z, then 0-9. */
static const uint8_t CODES[36] PROGMEM = {
    enc(".-"),    enc("-..."),  enc("-.-."),  enc("-.."),   enc("."),     enc("..-."),  enc("--."),
    enc("...."),  enc(".."),    enc(".---"),  enc("-.-"),   enc(".-.."),  enc("--"),    enc("-."),
    enc("---"),   enc(".--."),  enc("--.-"),  enc(".-."),   enc("..."),   enc("-"),     enc("..-"),
    enc("...-"),  enc(".--"),   enc("-..-"),  enc("-.--"),  enc("--.."),  enc("-----"), enc(".----"),
    enc("..---"), enc("...--"), enc("....-"), enc("....."), enc("-...."), enc("--..."), enc("---.."),
    enc("----."),
};

static char decode(uint8_t bits) {
  for (uint8_t i = 0; i < 36; i++) {
    if (pgm_read_byte(&CODES[i]) == bits) return (char)(i < 26 ? 'A' + i : '0' + i - 26);
  }
  return '?';
}

static uint8_t codeOf(char c) {
  uint8_t i = (uint8_t)(c >= 'A' ? c - 'A' : 26 + c - '0');
  return pgm_read_byte(&CODES[i]);
}

static void morseElement(bool dash) {
  Morse& m = P.u.morse;
  if (m.bits == 255) return;
  if (!m.bits) m.bits = 1;
  if (m.bits >= 64) {  // a seventh element: no letter has that many
    m.bits = 255;
    return;
  }
  m.bits = (uint8_t)((m.bits << 1) | (dash ? 1 : 0));
}

/* The pattern so far, on row 11: a dot is a pixel, a dash two, a blank between; only the last that fit. */
static void drawPattern(uint8_t bits) {
  if (bits < 2 || bits == 255) return;
  uint8_t n = 0;
  for (uint8_t v = bits; v > 1; v >>= 1) n++;
  int8_t x = 0;
  /* the width of the elements from the first shown to the last: drop the oldest until it fits */
  uint8_t first = 0;
  for (;;) {
    int8_t w = -1;
    for (uint8_t i = first; i < n; i++) w = (int8_t)(w + 1 + ((bits >> (n - 1 - i)) & 1 ? 2 : 1) + 0);
    if (w <= MATRIX_W) break;
    first++;
  }
  for (uint8_t i = first; i < n; i++) {
    bool dash = (bits >> (n - 1 - i)) & 1;
    gfx::px(x, 11, BR_MID);
    if (dash) gfx::px((int8_t)(x + 1), 11, BR_MID);
    x = (int8_t)(x + (dash ? 3 : 2));
  }
}

static void sendStart(char c) {
  Morse& m = P.u.morse;
  uint8_t code = codeOf(c);
  m.target = c;
  m.sBits = code;
  m.sN = 0;
  for (uint8_t v = code; v > 1; v >>= 1) m.sN++;
  m.sI = 0;
  m.sending = true;
  m.sTone = false;
  m.sLeft = 15 * FRAME_MS;  // a breath before it
}

static void judge(char got) {
  Morse& m = P.u.morse;
  if (m.target && got != m.target) {
    sound::sfx(FX_WRONG);
    m.shown = m.target;  // it shows the right one
    m.target = 0;
  } else if (m.target) {
    sound::sfx(FX_RIGHT);
    m.shown = got;
    m.target = 0;
  } else {
    m.shown = got;
  }
  m.showMs = LETTER_SHOW_MS;
  m.showNum = false;
}

static void morse() {
  Morse& m = P.u.morse;
  uint16_t dot = (uint16_t)(1200 / speed());
  bool a = input::held(BTN_A);

  bool up = input::repeated(BTN_UP), down = input::repeated(BTN_DOWN);
  if ((up && speed() < WPM_MAX) || (down && speed() > WPM_MIN)) {
    wpm = (uint8_t)(speed() + (up ? 1 : -1));
    m.showMs = SPEED_SHOW_MS;
    m.showNum = true;
  }
  if (input::pressed(BTN_B) && !m.sending && !m.keying && m.bits == 0) {
    char c = (char)('A' + random(26));
    sendStart(c);
    m.shown = 0;
    m.showMs = 0;
  }

  if (m.sending) {  // the board keys a letter
    if (m.sLeft > 0) m.sLeft = (int16_t)(m.sLeft - FRAME_MS);
    if (m.sLeft <= 0) {
      if (m.sTone) {  // an element ends: the gap of a dot
        m.sTone = false;
        m.sLeft = (int16_t)dot;
        m.sI++;
      } else if (m.sI >= m.sN) {  // done: your turn
        m.sending = false;
        m.bits = 0;
        m.keyMs = m.gapMs = 0;
        input::flush();  // an A held through it must be lifted first
      } else {
        bool dash = (m.sBits >> (m.sN - 1 - m.sI)) & 1;
        m.sTone = true;
        m.sLeft = (int16_t)(dash ? 3 * dot : dot);
      }
    }
    if (m.sending && m.sTone) sound::hold(MORSE_PITCH);
    else sound::release();
    gfx::clear();
    if (m.sending && m.sTone) {
      bool dash = (m.sBits >> (m.sN - 1 - m.sI)) & 1;
      if (dash) gfx::fillRect(3, 5, 6, 2, BR_HIGH);
      else gfx::fillRect(5, 5, 2, 2, BR_HIGH);
    }
    return;
  }

  /* the key */
  if (a) {
    sound::hold(MORSE_PITCH);
    if (!m.keying) {
      m.keying = true;
      m.keyMs = 0;
      m.shown = 0;
      m.showMs = 0;
    }
    if (m.keyMs < 60000) m.keyMs = (uint16_t)(m.keyMs + FRAME_MS);
    m.gapMs = 0;
  } else {
    sound::release();
    if (m.keying) {  // a press ends: dot or dash
      m.keying = false;
      morseElement(m.keyMs >= 2 * dot);
    } else if (m.bits) {
      m.gapMs = (uint16_t)(m.gapMs + FRAME_MS);
      if (m.gapMs >= 3 * dot) {  // 3 dots of silence: the letter
        judge(m.bits == 255 ? '?' : decode(m.bits));
        m.bits = 0;
        m.gapMs = 0;
      }
    }
  }
  if (m.showMs) m.showMs = (uint16_t)(m.showMs > FRAME_MS ? m.showMs - FRAME_MS : 0);

  gfx::clear();
  if (m.keying) {
    gfx::fillRect(4, 3, 4, 4, BR_HIGH);
  } else if (m.showMs && m.showNum) {
    gfx::number(speed() >= 10 ? 8 : 6, 3, speed(), BR_MID);
  } else if (m.showMs && m.shown) {
    text::drawChar(m.shown, BR_HIGH);
  } else if (m.target) {
    text::drawChar('?', BR_LOW);  // asked: your turn
  }
  drawPattern(m.bits);
}

/* ---- the picker ---- */

static void drawPick() {
  gfx::clear();
  gfx::drawIconP((const uint16_t*)pgm_read_ptr(&ICONS[sel]), BR_HIGH);  // not BR_MAX: 40 pixels of it would draw several times as much
  int8_t at = (int8_t)((sel * 5) / 2);
  gfx::hline(0, MATRIX_W - 1, 11, BR_LOW);
  gfx::hline(at, (int8_t)(at + 1), 11, BR_MAX);
  if (sel == M_PLAY) {  // the octave: three pips on the right edge, the lit ones the octaves up to this
    for (int8_t k = 0; k < 3; k++) gfx::px(11, (int8_t)(10 - k), k <= octShift + 1 ? BR_HIGH : BR_LOW);
  }
  if (sound::volume() == VOL_OFF) {  // muted: a small cross in the corner
    gfx::fillRect(9, 0, 3, 3, BR_OFF);
    gfx::px(9, 0, BR_HIGH);
    gfx::px(11, 0, BR_HIGH);
    gfx::px(10, 1, BR_HIGH);
    gfx::px(9, 2, BR_HIGH);
    gfx::px(11, 2, BR_HIGH);
  }
}

static void pick() {
  Pick& p = P.u.pick;
  if (input::pressed(BTN_A)) {
    if (sel == M_LISTEN) goListen();
    else enter((uint8_t)(1 + sel));
    return;
  }
  int8_t d = input::repeated(BTN_RIGHT) ? 1 : input::repeated(BTN_LEFT) ? -1 : 0;
  if (d) {
    sel = (uint8_t)((sel + N_MODES + d) % N_MODES);
    sound::cue(sound::CUE_CLICK);
    text::stop();
    p.settle = 0;
    p.acc = 0;
  }
  if (sel == M_PLAY) {
    int8_t o = octShift;
    if (input::pressed(BTN_UP) && o < 1) o++;
    if (input::pressed(BTN_DOWN) && o > -1) o--;
    if (o != octShift) {
      octShift = o;
      sound::tone((uint16_t)(1047 << (o + 1) >> 1), 60);  // C of the octave, to hear it
      p.settle = 0;
      text::stop();
    }
  }
  if (text::active()) {
    p.acc = (uint8_t)(p.acc + FRAME_MS);
    while (p.acc >= TEXT_STEP_MS) {
      p.acc = (uint8_t)(p.acc - TEXT_STEP_MS);
      if (!text::step()) break;
    }
    return;
  }
  drawPick();
  if (p.settle < NAME_SETTLE) {
    p.settle++;
  } else if (p.settle == NAME_SETTLE) {  // settled: the name scrolls, once
    p.settle = 255;
    p.acc = 0;
    text::startP(word(sel));
  }
}

uint8_t frame() {
  switch (P.screen) {
    case S_PICK: pick(); break;
    case S_PLAY:
      instrument(false);
      if (P.screen == S_PLAY) drawInst(false);
      break;
    case S_REC:
      instrument(true);
      if (P.screen == S_REC) drawInst(true);
      break;
    case S_LISTEN: listen(); break;
    case S_NOTAKE: noTake(); break;
    case S_METRO: metro(); break;
    case S_MORSE: morse(); break;
  }
  return GAME_ON;
}

/* For the tests. */
uint8_t testScreen() { return P.screen; }
uint8_t testSel() { return sel; }
int8_t testOctShift() { return octShift; }
uint8_t testTakeN() { return takeN; }
uint8_t testTakeMax() { return TAKE_MAX; }
void testTake(uint8_t i, uint8_t& p, uint8_t& rest, uint16_t& dur) { takeGet(i, p, rest, dur); }
uint8_t testTakeBase() { return takeBase; }
uint16_t testBeats() { return P.u.metro.beatsTotal; }
uint8_t testBeatNo() { return P.u.metro.beat; }
uint8_t testBpm() { return tempo(); }
uint8_t testBeatsPerBar() { return beatsPerBar(); }
bool testRunning() { return P.u.metro.running; }
char testShown() { return P.u.morse.shown; }
char testTarget() { return P.u.morse.target; }
bool testSending() { return P.u.morse.sending; }
uint8_t testWpm() { return speed(); }
void testClear() {  // a card as it is when the cell goes in
  P.screen = sel = 0;
  octShift = 0;
  bpm = beatsIdx = wpm = 0;
  takeN = takeBase = 0;
  memset(take, 0, sizeof(take));
}

}  // namespace music

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "MUSIC";
static const char LABEL[] PROGMEM = "SCORE ";

extern const GameDef GAME_MUSIC = {music::reset, music::frame, NAME, LABEL, music::ICON,
                                   music::TUNE_INTRO, NULL, NULL, GF_SCORELESS | GF_PATIENT | GF_TOOL, 0};
