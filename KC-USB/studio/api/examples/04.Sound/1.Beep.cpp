/*
 * A beep: press A and the KC beeps.
 *
 * tone(hz, ms) plays a note of that pitch for that long. NOTE_A6 is 1760 Hz: the KC's speaker
 * sounds best between 1,000 and 4,500 Hz (octaves 6 and 7); lower notes are quiet.
 * playing() is true while a sound is still going: the circle fills while it beeps.
 *
 * Nothing heard? The KC's sound may be OFF: the player sets it (the gear card in the menu, or
 * Up and Down in a game's pause). Your game never changes it.
 *
 * Try: tone(NOTE_A7, 100), an octave higher; a longer beep; another note on B.
 */
#include <kc.h>

TOOL("BEEP");

void setup() {
}

void loop() {
  if (pressed(BUTTON_A)) tone(NOTE_A6, 100);

  clear();
  if (playing()) fillCircle(5, 5, 3, BRIGHT);
  else drawCircle(5, 5, 3, DIM);
}
