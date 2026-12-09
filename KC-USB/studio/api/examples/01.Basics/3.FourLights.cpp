/*
 * The four lights: DIM, MEDIUM, BRIGHT and FULL, from left to right (and OFF, around them).
 *
 * Each is clearly brighter than the one before. Use them to tell things apart: the player at
 * FULL, what you hit or catch at BRIGHT, walls at MEDIUM, the ground or a border at DIM.
 * A light costs battery: a FULL pixel uses as much as six BRIGHT ones, or a hundred DIM ones.
 *
 * Try: fill the whole screen at MEDIUM (fillScreen(MEDIUM)); then at FULL, and see how much
 * brighter a whole screen at FULL is: it drains the cell five times as fast.
 */
#include <kc.h>

TOOL("LIGHTS");

void setup() {
}

void loop() {
  clear();
  fillRect(0, 3, 2, 6, DIM);
  fillRect(3, 3, 2, 6, MEDIUM);
  fillRect(6, 3, 2, 6, BRIGHT);
  fillRect(9, 3, 2, 6, FULL);
}
