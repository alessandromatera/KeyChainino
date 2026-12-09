/*
 * Jingles: a game's own tunes, for its start, its win and its loss.
 *
 * INTRO_TUNE plays as the round fades in, WIN_TUNE after win(), LOSE_TUNE after lose(): the KC
 * plays them at the right moment, your game only names them. Leave any out and the KC plays its
 * own. A jingle is short: under two seconds.
 *
 * Here A wins and B loses at once, to hear the two endings (and the KC's score screen).
 *
 * Try: write your own three; a lose tune that goes down and a win tune that goes up are the
 * classic choice.
 */
#include <kc.h>

GAME("JINGLES");

INTRO_TUNE("T300 C6 E G C7:3");
WIN_TUNE("T320 G6 C7 E G:2 E C7 G7:6");
LOSE_TUNE("T200 G6:2 F#6:2 F6:2 E6:6");

void setup() {
}

void loop() {
  if (pressed(BUTTON_A)) {
    score = 10;
    win();
  }
  if (pressed(BUTTON_B)) lose();

  clear();
  drawText(1, "BA", MEDIUM);
}
