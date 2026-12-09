/*
 * A press: counts how many times you press A.
 *
 * pressed(BUTTON_A) is true in one loop() only, the one after A went down: one press, one
 * count, however long you keep it down.
 *
 * Try: count B too, on the other side; Down to start again from 0.
 */
#include <kc.h>

TOOL("A PRESS");

int count = 0;

void setup() {
}

void loop() {
  if (pressed(BUTTON_A)) count = count + 1;

  clear();
  drawNumber(11, 3, count);
}
