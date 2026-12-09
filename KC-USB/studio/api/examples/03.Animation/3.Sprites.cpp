/*
 * Sprites: a little ship flies across a sky of stars.
 *
 * The ship is a picture written as text (drawImage): 5 characters a row, 3 rows. '2', '3', '4'
 * are lights (MEDIUM, BRIGHT, FULL); '.' is see-through, so the stars behind show between its
 * parts. Drawn after the stars, it goes over them.
 *
 * Try: draw your own sprite (a bird, a car); make it go the other way; two ships at once.
 */
#include <kc.h>

TOOL("SPRITES");

const char SHIP[] = "22..."
                    ".3334"
                    "22...";

const int STAR_X[6] = {1, 4, 9, 2, 7, 10};
const int STAR_Y[6] = {1, 9, 2, 6, 5, 10};

int x = -5;

void setup() {
}

void loop() {
  if (every(80)) {
    x = x + 1;
    if (x > 12) x = -5;   // off on the right: back in on the left
  }
  int y = 4 + (x / 3) % 2;  // a little up and down as it goes

  clear();
  for (int i = 0; i < 6; i++) drawPixel(STAR_X[i], STAR_Y[i], DIM);
  drawImage(x, y, 5, SHIP);
}
