/*
 * Repeat: Up and Down change a number; hold one and it keeps going.
 *
 * repeated() is true at the press, then again and again while the button stays down (after
 * 0.3 s, every 0.12 s): the way a cursor or a number to set should move. With pressed() you
 * would press 99 times to get to 99.
 *
 * Try: use pressed() instead, and feel the difference; Left and Right for steps of 10.
 */
#include <kc.h>

TOOL("REPEAT");

int n = 0;

void setup() {
}

void loop() {
  if (repeated(BUTTON_UP)) n = n + 1;
  if (repeated(BUTTON_DOWN)) n = n - 1;
  n = constrain(n, 0, 99);

  clear();
  drawNumber(11, 3, n);
}
