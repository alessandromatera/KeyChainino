/*
 * A bouncing ball: it flies by itself and bounces off the four edges.
 *
 * To move smoothly, a ball must be able to move less than a pixel a loop. So its position is
 * kept in 1/256 of a pixel: x = 3 * 256 is pixel 3, and x / 256 is the pixel to draw. Its speed
 * is how many 256ths it moves each loop: 90 is about a third of a pixel, 18 pixels a second.
 *
 * At an edge the speed turns round (vx = -vx), and the ball is put back inside by as much as it
 * went past.
 *
 * Try: change the speeds; add gravity (vy = vy + 4 each loop) and see it bounce on the floor;
 * a tone() at each bounce.
 */
#include <kc.h>

TOOL("BALL");

#define EDGE (11 * 256)   // the last pixel, in 256ths

int x = 3 * 256;
int y = 2 * 256;
int vx = 90;
int vy = 55;

void setup() {
}

void loop() {
  x = x + vx;
  y = y + vy;
  if (x < 0) { x = -x; vx = -vx; }
  if (x > EDGE) { x = 2 * EDGE - x; vx = -vx; }
  if (y < 0) { y = -y; vy = -vy; }
  if (y > EDGE) { y = 2 * EDGE - y; vy = -vy; }

  clear();
  drawPixel(x / 256, y / 256);
}
