/*
 * The score: tap A as many times as you can in 10 seconds.
 *
 * score is the KC's: add to it and, when the round ends, the KC shows it, keeps it if it's the
 * best on this board, and says RECORD! when it is. Here each tap is a point. When the 10 seconds
 * are up the game calls win(): the round is over.
 *
 * The bar at the bottom is the time left: 12 pixels for 10 seconds.
 *
 * Try: 5 seconds; a point for A and two for B; lose() instead of win() under 20 taps.
 */
#include <kc.h>

GAME("TAP TAP");

void setup() {
}

void loop() {
  if (pressed(BUTTON_A)) {
    score = score + 1;
    tone(NOTE_E7, 15);
  }
  if (millis() >= 10000) win();

  int left = 12 - (int)(millis() * 12 / 10000);   // the time left, in pixels

  clear();
  drawNumber(11, 2, score);
  if (left > 0) drawLine(0, 10, left - 1, 10, MEDIUM);
}
