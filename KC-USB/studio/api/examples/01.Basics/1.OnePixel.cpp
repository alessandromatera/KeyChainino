/*
 * One pixel: the smallest program there is. It lights the pixel at x 5, y 5.
 *
 * TOOL() names it and puts it in the menu's TOOLS card. setup() runs when it starts; loop() runs
 * 50 times a second and draws the picture: clear() switches every light off, then drawPixel()
 * lights one. When loop() returns, the KC shows what you drew.
 *
 * Hold B + A to leave (every game, every tool).
 *
 * Try: put it somewhere else (x 0..11, y 0..11); light two pixels; drawPixel(5, 5, DIM).
 */
#include <kc.h>

TOOL("ONE PIXEL");

void setup() {
}

void loop() {
  clear();
  drawPixel(5, 5);
}
