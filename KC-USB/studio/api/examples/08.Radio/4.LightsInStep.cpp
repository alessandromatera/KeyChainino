/*
 * Lights in step: the same pattern on both boards, at the same moment.
 *
 * loop() runs in step on the two boards: loop number 500 on one is loop number 500 on the other.
 * So anything worked out from frames() is the same on both, with nothing sent. Player 1 picks the
 * pattern with Up and Down and sends it; player 2 follows a moment later.
 *
 * Patterns: a light running round the edge, the four corners blinking, a line sweeping down.
 *
 * Try: a fourth pattern; four KCs in a row, the light running from one to the next (two at a
 * time: a game for two is two boards).
 */
#include <kc.h>

GAME_FOR_TWO("IN STEP");

int pattern = 0;

// the pixel `pos` along the edge, going round: 44 pixels in all
void edgePixel(int pos) {
  if (pos < 12) drawPixel(pos, 0);                 // the top, left to right
  else if (pos < 23) drawPixel(11, pos - 11);      // the right side, down
  else if (pos < 34) drawPixel(33 - pos, 11);      // the bottom, right to left
  else drawPixel(0, 44 - pos);                     // the left side, up
}

void setup() {
}

void loop() {
  if (player() == 1) {
    if (pressed(BUTTON_UP)) pattern = (pattern + 1) % 3;
    if (pressed(BUTTON_DOWN)) pattern = (pattern + 2) % 3;
    send(pattern);
  } else {
    pattern = received();
  }

  int t = frames();
  clear();
  if (pattern == 0) {
    edgePixel((t / 2) % 44);
  } else if (pattern == 1) {
    if ((t / 25) % 2 == 0) {
      drawPixel(0, 0);
      drawPixel(11, 0);
      drawPixel(0, 11);
      drawPixel(11, 11);
    }
  } else {
    drawLine(0, (t / 4) % 12, 11, (t / 4) % 12, MEDIUM);
  }
}
