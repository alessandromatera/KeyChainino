/*
 * A starfield: flying through space. Near stars rush past, bright; far ones drift, faint.
 *
 * Each star has its own column, height (in 256ths of a pixel, as the bouncing ball) and speed.
 * A star that leaves at the bottom starts again at the top, in a new column with a new speed.
 * The faster it is, the nearer it looks, so the brighter it's drawn.
 *
 * Try: more stars; fly sideways; steer with Left and Right (move every star the other way).
 */
#include <kc.h>

TOOL("STARS");

#define STARS 8

int starX[STARS];
int starY[STARS];
int speed[STARS];

void newStar(int i, int y) {
  starX[i] = random(12);
  starY[i] = y;
  speed[i] = random(20, 120);
}

void setup() {
  for (int i = 0; i < STARS; i++) newStar(i, random(0, 12 * 256));
}

void loop() {
  clear();
  for (int i = 0; i < STARS; i++) {
    starY[i] = starY[i] + speed[i];
    if (starY[i] >= 12 * 256) newStar(i, 0);

    int light = DIM;
    if (speed[i] > 50) light = MEDIUM;
    if (speed[i] > 90) light = FULL;
    drawPixel(starX[i], starY[i] / 256, light);
  }
}
