/*
 * Scrolling: hills go by, as seen from a train.
 *
 * This one never clears the screen. Every 150 ms shiftScreen(-1, 0) moves the whole picture one
 * pixel to the left (the left column falls off, an empty one comes in on the right), and the
 * game draws only that new column: the ground at a height that wanders up and down, and now and
 * then a star.
 *
 * Try: scroll the other way (shiftScreen(1, 0), and draw the new column at x 0); scroll faster;
 * add a train on the bottom row that stays put.
 */
#include <kc.h>

TOOL("HILLS");

int ground = 9;   // the row where the ground starts, in the newest column

void setup() {
}

void loop() {
  if (every(150)) {
    shiftScreen(-1, 0);
    ground = constrain(ground + random(-1, 2), 6, 10);   // up one, down one or the same
    drawLine(11, ground, 11, 11, MEDIUM);
    if (random(6) == 0) drawPixel(11, random(0, 4), DIM);
  }
}
