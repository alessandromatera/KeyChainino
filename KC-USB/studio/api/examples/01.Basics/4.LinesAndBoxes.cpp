/*
 * Lines and boxes: a border round the screen, a diagonal, a filled box and a circle.
 *
 *   drawRect(x, y, width, height)   the outline of a box
 *   fillRect(x, y, width, height)   a filled box
 *   drawLine(x0, y0, x1, y1)        from one point to the other
 *   drawCircle(x, y, radius)        round (x, y)
 *
 * The last number of each, when given, is the light. Things drawn later go over earlier ones.
 *
 * Try: draw a house (a box and a roof of two lines); move the circle half off the screen: what
 * falls outside is simply left out.
 */
#include <kc.h>

TOOL("LINES");

void setup() {
}

void loop() {
  clear();
  drawRect(0, 0, 12, 12, DIM);      // the border, faint
  drawLine(1, 10, 10, 1, MEDIUM);   // a diagonal
  fillRect(2, 2, 3, 3, BRIGHT);     // a small box, top left
  drawCircle(8, 8, 2, FULL);        // a circle, bottom right
}
