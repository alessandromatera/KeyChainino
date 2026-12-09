/*
 * Levels: a light runs back and forth along the top; press A when it's over the mark.
 *
 * Five hits and the next level begins, a quarter faster, with its number shown and a jingle.
 * A miss loses the round; after level 6 it's won. Each hit scores the level's number.
 *
 * Between levels the game shows the number for a second and does nothing else: loop() checks
 * `showing` first and returns early. That's how a game has moments of its own.
 *
 * Try: a smaller mark at higher levels; a second light the other way.
 */
#include <kc.h>

GAME("STOP");

int x = 0;
int way = 1;
int level = 1;
int hits = 0;
int stepMs = 150;     // ms per step of the light
int wait = 0;
int showing = 1000;   // ms the level's number still shows

void setup() {
}

void loop() {
  if (showing > 0) {
    showing = showing - LOOP_MS;
    clear();
    drawNumber(7, 3, level);
    return;
  }

  wait = wait + LOOP_MS;
  if (wait >= stepMs) {
    wait = wait - stepMs;
    x = x + way;
    if (x == 0 || x == 11) way = -way;
  }

  if (pressed(BUTTON_A)) {
    if (x == 5 || x == 6) {
      hits = hits + 1;
      score = score + level;
      tone(NOTE_A6, 60);
      if (hits == 5 && level == 6) {
        win();
      } else if (hits == 5) {
        level = level + 1;
        hits = 0;
        stepMs = stepMs * 3 / 4;
        showing = 1000;
        play("T480 C6 E G C7:2");
      }
    } else {
      lose();
    }
  }

  clear();
  drawLine(5, 3, 6, 3, MEDIUM);                                  // the mark
  drawPixel(x, 1, FULL);                                         // the light
  for (int i = 0; i < hits; i++) drawPixel(1 + i * 2, 10, DIM);  // the hits of this level
}
