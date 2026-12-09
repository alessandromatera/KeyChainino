/*
 * sound.h — the piezo: tunes and effects. TMR1 belongs to this file.
 *
 * The piezo sits between PB14 and PB15. The TMR1 ISR toggles them every
 * half period and runs two channels (and a held tone):
 *
 *   music    a tune in the byte format below (jingles, intros, the win
 *            and lose tunes);
 *   effects  sweeps, noise and blips over the music: while an effect
 *            sounds the music is muted but keeps time underneath, so a
 *            tune never drifts;
 *   a held tone  one note for as long as a player holds it (hold(),
 *            release()): over both.
 *
 * Volume: HIGH drives the ends in antiphase (about 6 Vpp from a 3 V
 * cell), LOW toggles one end only (half the swing, about -6 dB), OFF is
 * silent (the channels still keep time). EFFECTS sounds like LOW but only
 * the effects and the held tone: a tune (music(), melody()) is silent and
 * keeps time as at OFF. The piezo is loudest near 4 kHz;
 * tunes sit in octaves 6 and 7 (1-4 kHz).
 *
 * PB14/PB15 are also the debug pins (TIO/TCK): while debug is enabled
 * (CFG_DEBUG_EN, the factory default) the piezo stays silent.
 *
 * Tune format: a byte string in flash, written with the macros below.
 *   NT(pitch, len)  a note: MIDI pitch (the note names below), len in ticks
 *   RS(len)         a rest
 *   TEMPO(ms)       ms per tick from here on (default 60). With 16ths as
 *                   ticks, 120 bpm is TEMPO(125).
 *   GAP(ms)         silence at the end of each note, so a repeated note is
 *                   heard as two (default 12)
 *   TUNE_END        the end
 * Example: static const uint8_t TUNE[] PROGMEM =
 *            {TEMPO(70), NT(C6, 2), NT(E6, 2), NT(G6, 4), TUNE_END};
 *
 * Effect format: an array of Sfx segments, ending with {0, 0, 0, 0}: each
 * sweeps from hz0 to hz1 over ms, as a tone or as noise around the pitch.
 */
#ifndef KC_SOUND_H
#define KC_SOUND_H

#include "board.h"

/* MIDI note numbers, octaves 4-8 (A4 = 440 Hz). S = sharp. */
enum : uint8_t {
  C4 = 60, CS4, D4, DS4, E4, F4, FS4, G4, GS4, A4, AS4, B4,
  C5, CS5, D5, DS5, E5, F5, FS5, G5, GS5, A5, AS5, B5,
  C6, CS6, D6, DS6, E6, F6, FS6, G6, GS6, A6, AS6, B6,
  C7, CS7, D7, DS7, E7, F7, FS7, G7, GS7, A7, AS7, B7,
  C8, CS8, D8, DS8, E8, F8, FS8, G8, GS8, A8, AS8, B8,
};

#define SND_TEMPO 0xF0
#define SND_GAP 0xF1
#define SND_END 0xFF
#define NT(pitch, len) (uint8_t)(pitch), (uint8_t)(len)
#define RS(len) 0, (uint8_t)(len)
#define TEMPO(ms) SND_TEMPO, (uint8_t)(ms)
#define GAP(ms) SND_GAP, (uint8_t)(ms)
#define TUNE_END SND_END

#define SFX_TONE 0
#define SFX_NOISE 1
struct Sfx {
  uint16_t hz0, hz1;  // sweep from, to (equal: a plain tone; 0: a rest)
  uint8_t ms;         // 0 = end of the list
  uint8_t kind;       // SFX_TONE or SFX_NOISE
};

#define VOL_OFF 0
#define VOL_LOW 1
#define VOL_HIGH 2
/* EFFECTS is stored as 3 so that the 0/1/2 of older records keep their meaning; the menu lists the steps
   OFF, EFFECTS, LOW, HIGH (stepOf / volumeOfStep). */
#define VOL_EFFECTS 3
#define VOL_STEPS 4

namespace sound {

void begin();
void setVolume(uint8_t v);  // VOL_* (anything else is ignored)
uint8_t volume();
/* The steps the owner sees, 0..3: OFF, EFFECTS, LOW, HIGH, and the stored volumes they stand for. */
uint8_t stepOf(uint8_t volume);
uint8_t volumeOfStep(uint8_t step);  // clamps to the last step

void music(const uint8_t* tune);  // start a tune (replaces the current one); not heard at VOL_EFFECTS
#if KC_API
/* A melody written as text (the KC API's play(), studio/api/kc.h): "T240 C6 E G C7:2 R B6b:3".
   Notes A..G, # sharp or b flat, an octave 4..8 (else the last one, 6 at the start), ':' and a
   length in beats (1 if none); R a rest; T and the beats a minute from there on (240 at the start,
   30..1200). Read as it plays (the ISR's next note), so it takes no RAM; anything it can't read is
   skipped up to the next space. Otherwise as music(): not heard at VOL_EFFECTS. */
void melody(const char* text);
/* hold() at a pitch in Hz (the KC API's noteOn()). */
void holdHz(uint16_t hz);
#endif
void stopMusic();
/* The engine's pause: the tune goes silent and stands still until
   pauseMusic(false), then it carries on from the same point. An effect playing is dropped; effects started meanwhile sound.
   stop(), stopMusic() and music() end the pause. */
void pauseMusic(bool on);
/* A paused round put to sleep: keepMusic() sets the tune aside (the
   goodbye and the hello play their own), restoreMusic() puts it back as it
   was, still paused, for pauseMusic(false) to carry on. */
void keepMusic();
void restoreMusic();
bool musicPlaying();
bool musicPaused();  // the engine's pause (or the ring's, ring.h) holds the tune

void sfx(const Sfx* fx);              // start an effect (replaces the current one)
void tone(uint16_t hz, uint8_t ms);   // a one-segment effect
/* The early edge (2026-11-28: the games' sound was a little rough): TMR1's interrupt toggles the piezo's pins,
   and it waited behind the scan's (no nesting, start.S) up to ~105 us, most of it the scan's own spin to
   a lit slot's exact end, so the square wave came out rough (a song with a busy picture: 13.6 % of half periods
   over 20 us off, on the simulator). After each half period the interrupt arms the next edge when it can only be a
   plain toggle or the pins cleared (edgeMask: the pins to toggle; EDGE_END: cleared), and the scan's interrupt
   makes it as the count ends, from inside its waits (display.cpp edgeNow()); the piezo's interrupt then writes the
   pins from where they were before (edgeMade), so a right early edge writes the same value and a wrong one is put
   right. Every program on the chip; not the host tests (KC_HOST), whose registers are plain variables. */
#ifndef KC_HOST
#define KC_EARLY_EDGE 1
#else
#define KC_EARLY_EDGE 0
#endif
#if KC_EARLY_EDGE
extern volatile uint32_t edgeMask, edgeMade;
#define EDGE_END 0x80000000u  // in edgeMask: this edge clears the pins (a note's end, a gap), not a toggle
#endif
/* A held tone, for an instrument: sounds from hold() until release(), over
   effects and the music (which keep time underneath), at the note's pitch
   (MIDI, the names above). hold() with another pitch retunes at once, with
   no gap; with the same one it does nothing, so a game may call it every
   frame. The engine's pause drops it (hold() again after the pause) and
   stop() ends it. */
void hold(uint8_t pitch);
void release();
bool holding();

void stop();                          // all channels
bool busy();                          // either channel playing
/* RAM about to be reused (the game pool, engine::claimPool): an effect or a
   tune read from [p, p + len) stops; the rest plays on. */
void forget(const void* p, uint32_t len);

/* The engine's and menu's cues (nothing when KC_SOUND_CUES is 0). */
enum Cue : uint8_t {
  CUE_CLICK,   // menu step
  CUE_LAUNCH,  // a game starts
  CUE_BACK,    // back out of a screen
  CUE_WIN,     // round won (when the game has no tune of its own)
  CUE_LOSE,    // round lost (same)
  CUE_RECORD,  // new record
  CUE_EXIT,    // left a game with B + A
  CUE_OK,      // a setting confirmed
};
void cue(Cue c);

/* The TMR1 ISR's body. Public for the host tests. */
void timerStep();

/* Diagnostics for the tests: the half period now sounding, in TMR1 ticks
   (0 = silent). */
uint32_t halfPeriod();

}  // namespace sound

#endif
