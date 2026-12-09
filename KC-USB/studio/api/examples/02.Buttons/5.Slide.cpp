/*
 * Slide: a paddle along the bottom row, moved with Left and Right.
 *
 * slide() reads Left and Right the way a paddle wants: a quick tap moves it exactly one pixel,
 * and held it carries on by itself. It returns -1, 0 or +1: the step to take now.
 * (Moving "a pixel every 40 ms while held" seems the same, but a quick tap lasts 60 to 120 ms
 * and moves the paddle two or three pixels: the KC's own BRICKS had that, found by playing it.)
 *
 * Try: slide(30) for a faster paddle when held, slide(120) for a slower one.
 */
#include <kc.h>

TOOL("SLIDE");

int x = 4;   // the paddle's left end; it is 3 pixels wide

void setup() {
}

void loop() {
  x = x + slide();
  x = constrain(x, 0, 12 - 3);

  clear();
  drawLine(x, 11, x + 2, 11, FULL);
}
