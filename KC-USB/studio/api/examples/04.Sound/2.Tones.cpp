/*
 * Tones: the D-pad and A play five notes, and the note's column lights up.
 *
 * The five notes are C, D, E, G and A: a pentatonic scale, the one of many folk tunes, where any
 * notes one after another sound good together.
 * The notes and the buttons are in two lists, in the same order: button i plays note i.
 *
 * Try: other notes (NOTE_F6, NOTE_B6); longer notes; play a tune you know.
 */
#include <kc.h>

TOOL("TONES");

const int NOTES[5] = {NOTE_C6, NOTE_D6, NOTE_E6, NOTE_G6, NOTE_A6};
const int KEYS[5] = {BUTTON_LEFT, BUTTON_DOWN, BUTTON_RIGHT, BUTTON_UP, BUTTON_A};

int last = -1;   // the note played last (-1: none yet)

void setup() {
}

void loop() {
  for (int i = 0; i < 5; i++) {
    if (pressed(KEYS[i])) {
      tone(NOTES[i], 200);
      last = i;
    }
  }

  clear();
  for (int i = 0; i < 5; i++) {
    int height = 3 + i;                      // higher notes, taller columns
    int light = (i == last && playing()) ? FULL : DIM;
    drawLine(1 + i * 2, 11, 1 + i * 2, 11 - height, light);
  }
}
