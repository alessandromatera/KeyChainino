/*
 * Tempo: the same tune slow, in between and fast. Left and Right pick, A plays.
 *
 * A melody's speed is its first word: T160 is 160 beats a minute, T480 three times as fast.
 * With no T a melody plays at T240.
 *
 * The tune is Frère Jacques (a folk song: it belongs to everyone), written once as JACQUES and
 * put after each speed: two pieces of text side by side in C++ are joined into one.
 *
 * Try: a fourth speed; the tune in octave 7 (change the first C6 and the G5s).
 */
#include <kc.h>

TOOL("TEMPO");

#define JACQUES "C6:2 D:2 E:2 C:2 C:2 D:2 E:2 C:2 E:2 F:2 G:4 E:2 F:2 G:4 " \
                "G G A G F E:2 C:2 G A G F E:2 C:2 C:2 G5:2 C6:4 C:2 G5:2 C6:4"

const char* const TUNES[3] = {"T160 " JACQUES, "T240 " JACQUES, "T480 " JACQUES};

int choice = 1;

void setup() {
}

void loop() {
  if (pressed(BUTTON_LEFT)) choice = max(choice - 1, 0);
  if (pressed(BUTTON_RIGHT)) choice = min(choice + 1, 2);
  if (pressed(BUTTON_A)) play(TUNES[choice]);

  clear();
  for (int i = 0; i <= choice; i++) {
    fillRect(1 + i * 4, 9 - i * 3, 2, 2 + i * 3, i == choice ? FULL : MEDIUM);
  }
}
