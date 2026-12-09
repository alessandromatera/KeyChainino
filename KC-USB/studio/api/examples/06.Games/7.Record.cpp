/*
 * The record: a bar fills along the bottom; press A to stop it as full as you dare.
 *
 * The fuller it is when you stop it, the more points; if it fills up first, that turn scores
 * nothing. Five turns, each faster. record() is the best score on this board: it scrolls at the
 * start, to beat. The KC keeps the record by itself at the end of each round.
 *
 * Try: show the record as a mark over the bar (where the best turn stopped); ten turns.
 */
#include <kc.h>

GAME("FILL");

int turn = 1;
int fill = 0;        // in 256ths of a pixel
int speed = 40;      // how much it fills each loop
int rest = 0;        // ms before the next turn starts

void setup() {
  if (record() > 0) {
    scroll("BEST");
    scrollNumber(record());
  }
}

void endTurn(int points) {
  score = score + points;
  turn = turn + 1;
  fill = 0;
  speed = speed + 15;
  rest = 600;
  if (turn > 5) win();
}

void loop() {
  if (rest > 0) {
    rest = rest - LOOP_MS;
  } else {
    fill = fill + speed;
    if (pressed(BUTTON_A)) {
      tone(NOTE_G6, 80);
      endTurn(fill / 256);
    } else if (fill >= 12 * 256) {
      noise(500, 200);
      endTurn(0);
    }
  }

  clear();
  drawNumber(11, 1, score);
  int pixels = min(fill / 256, 12);
  if (pixels > 0) fillRect(0, 9, pixels, 2, fill >= 10 * 256 ? FULL : BRIGHT);
  for (int i = turn; i <= 5; i++) drawPixel(i * 2, 7, DIM);   // the turns to go
}
