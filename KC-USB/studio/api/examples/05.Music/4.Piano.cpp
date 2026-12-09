/*
 * A piano: hold a button and its note sounds for as long as you hold it.
 *
 *   Left C   Down D   Right E   Up G   A: A          (the pentatonic scale of 04.Sound, Tones)
 *   B: a tap moves the piano an octave up, or back down
 *
 * noteOn() starts a note, or changes it at once if another is sounding; noteOff() stops it.
 * Called every loop while a key is held, it does nothing new until the key changes.
 * An octave up is the same note at twice the Hz.
 *
 * B is a tap, never held with A: B + A held together is the KC's exit (02.Buttons, TheExit).
 *
 * Try: a sixth note on B instead of the octave, and the octave on Up held a long time
 * (heldTime); a note that slides when you change keys.
 */
#include <kc.h>

TOOL("PIANO");

const int NOTES[5] = {NOTE_C6, NOTE_D6, NOTE_E6, NOTE_G6, NOTE_A6};
const int KEYS[5] = {BUTTON_LEFT, BUTTON_DOWN, BUTTON_RIGHT, BUTTON_UP, BUTTON_A};

bool high = false;   // an octave up?

void setup() {
}

void loop() {
  if (pressed(BUTTON_B)) high = !high;

  int key = -1;                                  // the key held (-1: none)
  for (int i = 0; i < 5; i++) {
    if (held(KEYS[i])) key = i;                   // several held: the last in the list
  }
  if (key >= 0) noteOn(high ? NOTES[key] * 2 : NOTES[key]);
  else noteOff();

  clear();
  for (int i = 0; i < 5; i++) drawLine(1 + i * 2, 3, 1 + i * 2, 10, i == key ? FULL : DIM);
  if (high) drawLine(1, 1, 9, 1, MEDIUM);           // the octave up: a line over the keys
}
