/*
 * sound.cpp — the piezo's two channels (see sound.h). TMR1 belongs here.
 *
 * TMR1 runs in timing mode: it counts to CNT_END, restarts by itself and
 * interrupts. Each interrupt is one half period of whatever sounds: the
 * ISR toggles the pins, charges the time that passed to both channels,
 * steps them, and sets the next half period. CNT_END is written at the
 * start of a fresh count, so the pitch is exact whether or not the chip
 * buffers it. When nothing sounds but a channel is still timing (a rest,
 * a gap, the music under an effect) the ISR ticks every millisecond.
 *
 * No interrupt nesting (start.S): this ISR and the scan's both
 * read-modify-write PB_OUT, which is safe only because neither can
 * preempt the other.
 */
#include "sound.h"

#include "hw.h"

namespace sound {

/* The interrupt's own work runs from RAM (2026-11-12): from flash it took
   tens of us a half period on the chip (flash is ~10x slower than RAM), thousands of times a second while anything
   sounds. In a two-player session that made the guest's answers late and
   cost 0.5-1.4 % of the frames (0 with the interrupt off; measured on
   two boards, 2026-11-12). A note's or an
   effect's next step (musicNext, effectNext) comes a few times a second
   and stays in flash. */

#define PIEZO_A_BIT PIN_BIT(PIN_PIEZO_A)
#define PIEZO_B_BIT PIN_BIT(PIN_PIEZO_B)
#define PIEZO_MASK (PIEZO_A_BIT | PIEZO_B_BIT)
#define TICKS_PER_MS 16000u     // TMR1 counts at Fsys = 16 MHz (chip.h, KC_FSYS_HZ)
#define HALF_HZ 8000000u        // half period in ticks = HALF_HZ / Hz
#define IDLE_TICKS TICKS_PER_MS // the tick while silent but timing
#define MIN_HALF 400u           // 20 kHz: nothing faster

/* Half periods of octave 4 (MIDI 60..71) at 16 MHz; other octaves shift. */
static const uint16_t OCT4_HALF[12] PROGMEM = {
    30578, 28862, 27242, 25713, 24270, 22908, 21622, 20408, 19263, 18182, 17161, 16198};

static uint32_t halfOf(uint8_t pitch) {
  uint8_t oct = pitch / 12;  // MIDI 60 = octave 5 in this count
  uint32_t h = pgm_read_word(&OCT4_HALF[pitch % 12]);
  return oct >= 5 ? h >> (oct - 5) : h << (5 - oct);
}

/* Music channel */
static const uint8_t* mP;
static volatile bool mOn;
static volatile bool mHeld;  // the music is paused (the engine's pause): silent, and its clock stands still
static int32_t mLeft;      // ticks left in this note
static int32_t mGate;      // ticks left before this note's gap
static uint32_t mHalf;     // 0 = rest
static uint8_t mTempo, mGapMs;
#if KC_API
static bool mText;      // the tune is a text melody (melody()): mP points at its characters
static uint8_t mOctave;  // the text's octave now
static uint16_t mBpm;    // and its beats a minute
#endif

/* Held tone (hold/release): sounds until released, over effects and music.
   The half period in TMR1 ticks, 0 = none. */
static volatile uint16_t hHalf;

/* Effect channel */
static const Sfx* eP;
static volatile bool eOn;
static int32_t eLeft, eLen, eDone;
static uint32_t eH0, eH1;
static uint8_t eKind;
static uint32_t lfsr = 0x1234567;

static uint8_t vol = VOL_HIGH;
static bool running, sounding;
static uint32_t period;  // the count now running
static uint32_t nowHalf;

#if KC_EARLY_EDGE
/* The early edge (sound.h edgeMask): the toggle the next edge can only be, and the one the scan's interrupt made
   early. */
volatile uint32_t edgeMask, edgeMade;
#endif

#if   KC_EARLY_EDGE
/* What the edge at the end of the half period `next` (the count now running) can only be, read off what
   service() will do there, without doing it: the piezo sounding (a silent step has no edge to make early),
     - a held tone sounds over everything: a toggle (only hold(), release(), pauseMusic() and stop() change it,
       and each arms again through kick() or clears through halt());
     - an effect with time left after that edge stays on its segment, and a sounding segment (tone, sweep or
       noise: effectHalf() is never 0 there) toggles; its last segment running out with no tune under it (the
       list's end next: no ms) clears the pins;
     - a tune's note with time left after that edge toggles while its gate is open past it, and clears the pins
       where its gap starts (the gate closing there, the note going on);
   anything else (a new note, a new segment) is left to the interrupt, at its own time. A pitch change writes
   CNT_END, which clears the count (datasheet 8.2), so the step after it starts as late as the interrupt was:
   the edge itself is on time, the one after it carries the wait (sweeps change pitch about every millisecond,
   noise every half period; a tune's note holds its pitch). */
static inline __attribute__((always_inline)) void armEdge(uint32_t next) {
  uint32_t m = 0;
  if (sounding && vol != VOL_OFF) {
    const uint32_t toggle = vol == VOL_HIGH ? PIEZO_MASK : PIEZO_A_BIT;  // LOW and EFFECTS: one end, B held low
    const int32_t n = (int32_t)next;
    if (hHalf) {
      m = toggle;
    } else if (eOn) {
      if (eLeft > n) m = toggle;
      else if ((!mOn || mHeld) && !pgm_read_byte(&eP->ms)) m = EDGE_END | PIEZO_MASK;
    } else if (mOn && !mHeld && mLeft > n) {
      m = mGate > n ? toggle : EDGE_END | PIEZO_MASK;
    }
  }
  edgeMask = m;
}
#endif

#if KC_API
static uint16_t textNumber(const char*& p) {
  uint32_t n = 0;
  while (*p >= '0' && *p <= '9') {
    n = n * 10 + (uint32_t)(*p++ - '0');
    if (n > 60000) n = 60000;
  }
  return (uint16_t)n;
}

/* The text melody's next note or rest (melody()). */
static void textNext() {
  const char* p = (const char*)mP;
  for (;;) {
    while (*p == ' ') p++;
    char c = *p;
    if (!c) {
      mOn = false;
      mP = (const uint8_t*)p;
      return;
    }
    if (c == 'T') {
      p++;
      uint16_t bpm = textNumber(p);
      if (bpm) mBpm = bpm < 30 ? 30 : bpm > 1200 ? 1200 : bpm;
    } else if (c == 'R' || (c >= 'A' && c <= 'G')) {
      uint8_t pitch = 0;
      p++;
      if (c != 'R') {
        /* C D E F G A B: semitones from C */
        int8_t semi = c == 'C' ? 0 : c == 'D' ? 2 : c == 'E' ? 4 : c == 'F' ? 5 : c == 'G' ? 7 : c == 'A' ? 9 : 11;
        if (*p == '#') semi++, p++;
        else if (*p == 'b') semi--, p++;
        if (*p >= '4' && *p <= '8') mOctave = (uint8_t)(*p++ - '0');
        pitch = (uint8_t)(12 * (mOctave + 1) + semi);  // MIDI: C4 = 60
      }
      uint16_t beats = 1;
      if (*p == ':') {
        p++;
        beats = textNumber(p);
        if (!beats) beats = 1;
      }
      if (*p && *p != ' ') {  // something stuck to it: not a note
        while (*p && *p != ' ') p++;
        continue;
      }
      int32_t t = (int32_t)((uint32_t)beats * 60000u / mBpm) * (int32_t)TICKS_PER_MS;
      int32_t gap = (int32_t)mGapMs * (int32_t)TICKS_PER_MS;
      if (gap > t / 2) gap = t / 2;
      mLeft += t;
      mGate = mLeft - gap;
      mHalf = pitch ? halfOf(pitch) : 0;
      mP = (const uint8_t*)p;
      return;
    }
    while (*p && *p != ' ') p++;  // a T without its number, or anything else: skipped
  }
}
#endif

static void musicNext() {
#if KC_API
  if (mText) {
    textNext();
    return;
  }
#endif
  for (;;) {
    uint8_t b = pgm_read_byte(mP++);
    if (b == SND_END) {
      mOn = false;
      return;
    }
    if (b == SND_TEMPO) {
      mTempo = pgm_read_byte(mP++);
      continue;
    }
    if (b == SND_GAP) {
      mGapMs = pgm_read_byte(mP++);
      continue;
    }
    uint8_t len = pgm_read_byte(mP++);
    int32_t t = (int32_t)len * mTempo * (int32_t)TICKS_PER_MS;
    int32_t gap = (int32_t)mGapMs * (int32_t)TICKS_PER_MS;
    if (gap > t / 2) gap = t / 2;
    mLeft += t;
    mGate = mLeft - gap;
    mHalf = b ? halfOf(b) : 0;
    return;
  }
}

static void effectNext() {
  Sfx s;
  memcpy_P(&s, eP, sizeof(s));
  if (!s.ms) {
    eOn = false;
    return;
  }
  eP++;
  eLen = (int32_t)s.ms * (int32_t)TICKS_PER_MS;
  eLeft += eLen;
  eDone = 0;
  eH0 = s.hz0 ? HALF_HZ / s.hz0 : 0;
  eH1 = s.hz1 ? HALF_HZ / s.hz1 : eH0;
  eKind = s.kind;
}

static inline __attribute__((always_inline)) uint32_t effectHalf() {
  if (!eH0) return 0;
  int32_t span = eLen >> 14, done = eDone >> 14;  // ~ms, keeps the product in 32 bits
  int32_t h = (int32_t)eH0;
  if (span > 0) h += ((int32_t)eH1 - (int32_t)eH0) * done / span;
  if (eKind == SFX_NOISE) {
    lfsr = lfsr * 1103515245u + 12345u;
    h = h / 2 + (int32_t)((lfsr >> 8) % (uint32_t)h);
  }
  return (uint32_t)h;
}

/* Pins low, timer off. */
static void halt() {
  R8_TMR1_INTER_EN = 0;
  R8_TMR1_CTRL_MOD = RB_TMR_ALL_CLEAR;
  R8_TMR1_INT_FLAG = RB_TMR_IF_CYC_END;
  R32_PB_CLR = PIEZO_MASK;
  running = sounding = false;
  nowHalf = 0;
#if KC_EARLY_EDGE
  edgeMask = edgeMade = 0;
#endif
}

/* Charge dt ticks to both channels, step them, drive the pins for the
   next half period and return its length (0: nothing left, halt). */
static KC_RAM uint32_t service(uint32_t dt) {
  if (mOn && !mHeld) {
    mLeft -= (int32_t)dt;
    mGate -= (int32_t)dt;
    while (mOn && mLeft <= 0) musicNext();
  }
  if (eOn) {
    eLeft -= (int32_t)dt;
    eDone += (int32_t)dt;
    while (eOn && eLeft <= 0) effectNext();
  }
  if (!hHalf && !eOn && (!mOn || mHeld)) return 0;  // a paused tune alone: the timer stops

  uint32_t half = 0;
  if (hHalf) half = hHalf;
  else if (eOn) half = effectHalf();
  else if (mGate > 0 && vol != VOL_EFFECTS) half = mHalf;  // EFFECTS: the tune keeps time, mute
  if (half && half < MIN_HALF) half = MIN_HALF;
  nowHalf = half;

#if KC_EARLY_EDGE
  uint32_t made = edgeMade;  // an early edge (the scan's wait): taken back below, then this step's pins written
  edgeMade = edgeMask = 0;
  if (made & EDGE_END) {  // the pins were cleared early: should this step sound after all, it starts afresh
    sounding = false;
    made = 0;
  }
#endif
  if (half && vol != VOL_OFF) {
    /* Both ends in one store to OUT, so they change at once: CLR then SET
       would leave 0 V across the piezo between the two (the simulator hears
       it as an extra edge). A read-modify-write of port B, safe here: nothing
       interrupts this interrupt, and kick() runs with interrupts off. The
       scan writes its lines through CLR and SET, never OUT, so neither can
       undo the other's pins. */
    uint32_t o = R32_PB_OUT;
#if KC_EARLY_EDGE
    o ^= made;  // the pins as they were before it: a right early edge writes the same value, a wrong one is put right
#endif
    if (!sounding) {
      o = (o & ~PIEZO_MASK) | PIEZO_A_BIT;  // A high, B low
    } else if (vol == VOL_HIGH) {
      o ^= PIEZO_MASK;
    } else {
      o = (o & ~PIEZO_B_BIT) ^ PIEZO_A_BIT;
    }
    R32_PB_OUT = o;
    sounding = true;
  } else {
    R32_PB_CLR = PIEZO_MASK;
    sounding = false;
  }
  return half ? half : IDLE_TICKS;
}

KC_RAM void timerStep() {
#if KC_EARLY_EDGE
  uint32_t m = edgeMask;  // an armed edge first, then the bookkeeping: every edge ~2 us after the count, as the scan's
  if (m) {
    if (m & EDGE_END) R32_PB_CLR = m & ~EDGE_END;
    else R32_PB_OUT ^= m;
    edgeMade = m;
  }
#endif
  R8_TMR1_INT_FLAG = RB_TMR_IF_CYC_END;
  uint32_t next = service(period);
  if (!next) {
    halt();
    return;
  }
  if (next != period) {
    R32_TMR1_CNT_END = next;
    period = next;
  }
#if KC_EARLY_EDGE
  armEdge(next);
#endif
}

#ifndef KC_HOST
KC_ISR __attribute__((section(".highcode"))) void TMR1_IRQHandler(void) {
  timerStep();
}
#endif

/* Interrupts off: make the channels' new state heard at once. */
static void kick() {
  uint32_t next = service(0);
  if (!next) {
    halt();
    return;
  }
  period = next;
  if (!running) {
    R8_TMR1_CTRL_MOD = RB_TMR_ALL_CLEAR;
    R32_TMR1_CNT_END = next;
    R8_TMR1_INT_FLAG = RB_TMR_IF_CYC_END;
    R8_TMR1_INTER_EN = RB_TMR_IE_CYC_END;
    R8_TMR1_CTRL_MOD = RB_TMR_COUNT_EN;
    running = true;
  } else {
    /* Start the new half period from now. */
    R8_TMR1_CTRL_MOD = RB_TMR_ALL_CLEAR;
    R32_TMR1_CNT_END = next;
    R8_TMR1_INT_FLAG = RB_TMR_IF_CYC_END;
    R8_TMR1_CTRL_MOD = RB_TMR_COUNT_EN;
  }
#if KC_EARLY_EDGE
  armEdge(next);
#endif
}

void begin() {
  hw::irqOff();
  mOn = eOn = mHeld = false;
  hHalf = 0;
  halt();
  NVIC_EnableIRQ(TMR1_IRQn);
  hw::irqOn();
}

void setVolume(uint8_t v) {
  if (v > VOL_EFFECTS) return;
  hw::irqOff();
  vol = v;
#if KC_EARLY_EDGE
  edgeMask = 0;  // armed for the old volume
#endif
  if (vol == VOL_OFF) {
    R32_PB_CLR = PIEZO_MASK;
    sounding = false;
  }
  hw::irqOn();
}

uint8_t volume() { return vol; }

static const uint8_t STEP_VOLUME[VOL_STEPS] PROGMEM = {VOL_OFF, VOL_EFFECTS, VOL_LOW, VOL_HIGH};

uint8_t stepOf(uint8_t volume) {
  for (uint8_t i = 0; i < VOL_STEPS; i++)
    if (pgm_read_byte(&STEP_VOLUME[i]) == volume) return i;
  return VOL_STEPS - 1;
}

uint8_t volumeOfStep(uint8_t step) { return pgm_read_byte(&STEP_VOLUME[step < VOL_STEPS ? step : VOL_STEPS - 1]); }

void music(const uint8_t* tune) {
  hw::irqOff();
#if KC_API
  mText = false;
#endif
  mP = tune;
  mOn = true;
  mHeld = false;
  mLeft = mGate = 0;
  mTempo = 60;
  mGapMs = 12;
  musicNext();
  kick();
  hw::irqOn();
}

#if KC_API
void melody(const char* text) {
  hw::irqOff();
  mText = true;
  mOctave = 6;
  mBpm = 240;
  mP = (const uint8_t*)text;
  mOn = true;
  mHeld = false;
  mLeft = mGate = 0;
  mTempo = 60;
  mGapMs = 12;
  musicNext();
  kick();
  hw::irqOn();
}
#endif

void pauseMusic(bool on) {
  hw::irqOff();
  mHeld = on;
  if (on) eOn = false;  // an effect in the air is dropped; later ones (a warning beep) still sound
  if (on) hHalf = 0;    // so is a held tone: its player holds it again (hold() each frame) when the pause ends
  kick();
  hw::irqOn();
}

static struct {
  const uint8_t* p;
  bool on;
  int32_t left, gate;
  uint32_t half;
  uint8_t tempo, gapMs;
#if KC_API
  bool text;
  uint8_t octave;
  uint16_t bpm;
#endif
} kept;

void keepMusic() {
  hw::irqOff();
  kept.p = mP;
  kept.on = mOn;
  kept.left = mLeft;
  kept.gate = mGate;
  kept.half = mHalf;
  kept.tempo = mTempo;
  kept.gapMs = mGapMs;
#if KC_API
  kept.text = mText;
  kept.octave = mOctave;
  kept.bpm = mBpm;
#endif
  hw::irqOn();
}

bool musicPaused() { return mHeld; }

void restoreMusic() {
  hw::irqOff();
  mP = kept.p;
  mOn = kept.on;
  mLeft = kept.left;
  mGate = kept.gate;
  mHalf = kept.half;
  mTempo = kept.tempo;
  mGapMs = kept.gapMs;
#if KC_API
  mText = kept.text;
  mOctave = kept.octave;
  mBpm = kept.bpm;
#endif
  mHeld = mOn;
  kick();
  hw::irqOn();
}

void stopMusic() {
  hw::irqOff();
  mOn = false;
  mHeld = false;
  kick();
  hw::irqOn();
}

bool musicPlaying() { return mOn; }

void sfx(const Sfx* fx) {
  hw::irqOff();
  eP = fx;
  eOn = true;
  eLeft = 0;
  effectNext();
  kick();
  hw::irqOn();
}

static Sfx single[2];

void tone(uint16_t hz, uint8_t ms) {
  hw::irqOff();
  single[0] = {hz, hz, ms, SFX_TONE};
  single[1] = {0, 0, 0, 0};
  eP = single;
  eOn = true;
  eLeft = 0;
  effectNext();
  kick();
  hw::irqOn();
}

void hold(uint8_t pitch) {
  uint32_t h = halfOf(pitch);
  if (h > 0xFFFF) h = 0xFFFF;
  if (h == hHalf) return;  // the same note again: nothing to do (and no click)
  hw::irqOff();
  hHalf = (uint16_t)h;  // a new pitch takes over at once, from now: no gap
  kick();
  hw::irqOn();
}

#if KC_API
void holdHz(uint16_t hz) {
  uint32_t h = HALF_HZ / (hz ? hz : 1);
  if (h > 0xFFFF) h = 0xFFFF;
  if (h == hHalf) return;
  hw::irqOff();
  hHalf = (uint16_t)h;
  kick();
  hw::irqOn();
}
#endif

void release() {
  if (!hHalf) return;
  hw::irqOff();
  hHalf = 0;
  kick();
  hw::irqOn();
}

bool holding() { return hHalf != 0; }

void stop() {
  hw::irqOff();
  mOn = eOn = false;
  hHalf = 0;
  mHeld = false;
  halt();
  hw::irqOn();
}

bool busy() { return mOn || eOn; }

void forget(const void* p, uint32_t len) {
  hw::irqOff();
  uintptr_t a = (uintptr_t)p;
  bool hit = false;
  if (eOn && (uintptr_t)eP - a < len) {
    eOn = false;
    hit = true;
  }
  if (mOn && (uintptr_t)mP - a < len) {
    mOn = mHeld = false;
    hit = true;
  }
  if (hit) kick();
  hw::irqOn();
}

uint32_t halfPeriod() { return nowHalf; }

/* ------------------------------------------------------------------ *
 *  Cues                                                               *
 * ------------------------------------------------------------------ */

static const Sfx FX_CLICK[] PROGMEM = {{3800, 3800, 5, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_BACK[] PROGMEM = {{3000, 2000, 40, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_OK[] PROGMEM = {{2600, 2600, 30, SFX_TONE}, {0, 0, 15, 0},
                                    {3900, 3900, 50, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_EXIT[] PROGMEM = {{3200, 1200, 160, SFX_TONE}, {0, 0, 0, 0}};

static const uint8_t TUNE_LAUNCH[] PROGMEM = {
    TEMPO(40), GAP(4), NT(G6, 1), NT(C7, 1), NT(E7, 1), NT(G7, 3), TUNE_END};
static const uint8_t TUNE_WIN[] PROGMEM = {
    TEMPO(90), NT(C7, 1), NT(E7, 1), NT(G7, 1), NT(C8, 3), RS(1), NT(G7, 1), NT(C8, 4), TUNE_END};
static const uint8_t TUNE_LOSE[] PROGMEM = {
    TEMPO(110), NT(G6, 1), NT(FS6, 1), NT(F6, 1), NT(E6, 4), TUNE_END};
static const uint8_t TUNE_RECORD[] PROGMEM = {
    TEMPO(75), GAP(15), NT(E7, 1), NT(G7, 1), NT(E7, 1), NT(C8, 2), RS(1),
    NT(B7, 1), NT(C8, 1), NT(D8, 5), TUNE_END};

void cue(Cue c) {
#if KC_SOUND_CUES
  switch (c) {
    case CUE_CLICK: sfx(FX_CLICK); break;
    case CUE_BACK: sfx(FX_BACK); break;
    case CUE_OK: sfx(FX_OK); break;
    case CUE_EXIT: sfx(FX_EXIT); break;
    case CUE_LAUNCH: music(TUNE_LAUNCH); break;
    case CUE_WIN: music(TUNE_WIN); break;
    case CUE_LOSE: music(TUNE_LOSE); break;
    case CUE_RECORD: music(TUNE_RECORD); break;
  }
#else
  (void)c;
#endif
}

}  // namespace sound
