/*
 * Remembering a choice: a lamp. Up and Down set its light, and next time it starts at that light.
 *
 * load(light) in setup() puts back what was kept last time; if nothing was ever kept it returns
 * false and leaves `light` as it was (MEDIUM). save(light) is in leave(): the KC calls leave() when
 * the player leaves with B + A and when the board goes to sleep, the moment to keep things.
 * Saving takes a moment, so never save in every loop().
 *
 * A screen all at FULL drains the cell five times as fast as one at MEDIUM: a lamp, but a small
 * one.
 *
 * Try: remember the lamp's size too (Left and Right): put light and size in a struct and save
 * that (as in KeepAPicture).
 */
#include <kc.h>

TOOL("LAMP");

int light = MEDIUM;

void setup() {
  load(light);
}

void loop() {
  if (repeated(BUTTON_UP)) light = min(light + 1, FULL);
  if (repeated(BUTTON_DOWN)) light = max(light - 1, DIM);

  fillScreen(light);
}

void leave() {
  save(light);
}
