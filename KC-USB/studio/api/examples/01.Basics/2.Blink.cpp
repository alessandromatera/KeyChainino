/*
 * Blink: a light that goes on and off by itself, once a second.
 *
 * every(500) is true once every half second, so `on` flips between true and false, and the
 * pixel is drawn only while it's true.
 *
 * Arduino's Blink, with delay(), works too (drawPixel, delay(500), clear(), delay(500)), but
 * while it waits your game can do nothing else: no buttons, no other light. every() keeps
 * loop() going.
 *
 * Try: blink faster; blink two pixels in turn (one when `on`, the other when not).
 */
#include <kc.h>

TOOL("BLINK");

bool on = false;

void setup() {
}

void loop() {
  if (every(500)) on = !on;

  clear();
  if (on) drawPixel(5, 5);
}
