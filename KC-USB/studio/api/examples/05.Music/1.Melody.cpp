/*
 * A melody: the start of Beethoven's Ode to Joy (1824: it belongs to everyone).
 *
 * play() takes the melody as text: each note is its letter, then the octave (6: the octave that
 * sounds best on the KC), then :2 for two beats long. The octave can be left out once written:
 * "E6:2 E:2 F:2" is E6, E6, F6. A beat here is an eighth note, so :2 is a quarter, :4 a half, and
 * E:3 D:1 is the dotted rhythm near the end.
 *
 * The melody plays by itself while loop() goes on: the note on the screen lights while it plays.
 * A plays it again.
 *
 * Heard nothing? A melody is silent at the EFFECTS sound setting (04.Sound, TheSoundSetting).
 *
 * Try: the next line of the tune ("D6:2 D:2 E:2 C:2 D:2 E:1 F:1 E:2 C:2 ..."); a tune you know.
 */
#include <kc.h>

TOOL("MELODY");

const char ODE[] = "E6:2 E:2 F:2 G:2 G:2 F:2 E:2 D:2 C:2 C:2 D:2 E:2 E:3 D:1 D:4";

const char NOTE[] = "..##"
                    "..#."
                    "..#."
                    "###."
                    "###.";

void setup() {
  play(ODE);
}

void loop() {
  if (pressed(BUTTON_A)) play(ODE);

  clear();
  drawImage(4, 3, 4, NOTE, playing() ? FULL : DIM);   // bright while it plays
}
