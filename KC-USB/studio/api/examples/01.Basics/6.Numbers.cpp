/*
 * Numbers: the seconds since it started, counting up.
 *
 * drawNumber(xRight, y, n) draws small digits, 3 wide and 5 tall, with the last digit ending at
 * column xRight: so the number stays right-aligned as it grows. Three digits fit across.
 * millis() is the game's time in ms: divided by 1000, the seconds.
 *
 * At the start, scrollNumber() shows a number too big to stand still.
 *
 * Try: count tenths of a second (millis() / 100); put a second number under the first (y 7).
 */
#include <kc.h>

TOOL("NUMBERS");

void setup() {
  scrollNumber(12345);
}

void loop() {
  int seconds = millis() / 1000;

  clear();
  drawNumber(11, 3, seconds % 1000);  // % 1000: back to 0 after 999
}
