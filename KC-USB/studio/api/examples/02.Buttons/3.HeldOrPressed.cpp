/*
 * Held or pressed: two ways to read a button.
 *
 *   held(BUTTON_A)      true for as long as A is down: the left box lights while you hold it
 *   pressed(BUTTON_A)   true once per press: the right box switches on, then off, a press each
 *   heldTime(BUTTON_B)  how long B has been down, in ms: the bar at the bottom grows with it
 *
 * held() is for things that go on while a button is down (run, steer, charge); pressed() for
 * things that happen once (jump, fire, pick).
 *
 * Try: make the bar a charged jump: when B is released(), a dot jumps as high as the bar was.
 */
#include <kc.h>

TOOL("HOLD OR PRESS");

bool rightOn = false;

void setup() {
}

void loop() {
  if (pressed(BUTTON_A)) rightOn = !rightOn;
  int bar = min(heldTime(BUTTON_B) / 100, 12);   // one pixel every 0.1 s, up to 12

  clear();
  if (held(BUTTON_A)) fillRect(1, 2, 4, 4, BRIGHT);
  else drawRect(1, 2, 4, 4, DIM);
  if (rightOn) fillRect(7, 2, 4, 4, BRIGHT);
  else drawRect(7, 2, 4, 4, DIM);
  if (bar > 0) fillRect(0, 9, bar, 2, FULL);
}
