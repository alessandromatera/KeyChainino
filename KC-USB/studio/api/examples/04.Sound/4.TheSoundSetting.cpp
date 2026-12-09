/*
 * The sound setting: A plays an effect, B a melody.
 *
 * The player sets the KC's sound to OFF, EFFECTS, LOW or HIGH (the gear card in the menu, a tap
 * on B in the menu, or Up and Down in a game's pause). Set it to EFFECTS and try again: A is still
 * heard, B is not. That's the point of EFFECTS: no tunes, but every sound that matters to play.
 *
 * So anything the player must hear (a hit, a warning, the note of a piano) is an effect:
 * tone(), sweep(), noise() or noteOn(). Melodies, play(), are for the moments around play:
 * the start, a level done, a win.
 *
 * Try: put the sound to OFF: now nothing is heard, but playing() is still true for as long as
 * each would last (the KC keeps time silently).
 */
#include <kc.h>

TOOL("SETTING");

void setup() {
}

void loop() {
  if (pressed(BUTTON_A)) sweep(1500, 3500, 150);
  if (pressed(BUTTON_B)) play("T300 C6 E G C7:2 G6 C7:4");

  clear();
  drawText(1, "BA", playing() ? FULL : MEDIUM);
}
