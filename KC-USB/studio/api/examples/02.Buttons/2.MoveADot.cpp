/*
 * Move a dot: the D-pad moves it one pixel a press.
 *
 * constrain() keeps it on the screen: x and y never go below 0 or above 11.
 *
 * Try: let it wrap round (off the right edge, back on the left: if (x > 11) x = 0;); leave a
 * trail (don't clear(), and draw the dot at DIM after moving it, FULL where it is now).
 */
#include <kc.h>

TOOL("MOVE A DOT");

int x = 5;
int y = 5;

void setup() {
}

void loop() {
  if (pressed(BUTTON_LEFT)) x = x - 1;
  if (pressed(BUTTON_RIGHT)) x = x + 1;
  if (pressed(BUTTON_UP)) y = y - 1;      // y grows downwards: Up is -1
  if (pressed(BUTTON_DOWN)) y = y + 1;
  x = constrain(x, 0, 11);
  y = constrain(y, 0, 11);

  clear();
  drawPixel(x, y);
}
