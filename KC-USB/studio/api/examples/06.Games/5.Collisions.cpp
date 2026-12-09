/*
 * Collisions: walk round the walls and pick up the five coins.
 *
 * Two ways to know that things meet:
 *   - the walls: before taking a step, look at the pixel you would step on with getPixel(). The
 *     walls are the only things at MEDIUM, so if it's MEDIUM, don't move. (The maze is drawn
 *     first in loop(), so what getPixel() sees is this loop's walls.)
 *   - the coins: compare positions. A coin is taken when you stand where it is.
 *
 * The maze is a picture written as text (drawImage): '2' a wall at MEDIUM, '.' the floor.
 *
 * Try: a coin that runs away; a door that opens (a '2' that stops being drawn) when three coins
 * are taken.
 */
#include <kc.h>

GAME("COINS");

const char MAZE[] = "222222222222"
                    "2....2.....2"
                    "2.22.2.222.2"
                    "2.2......2.2"
                    "2.2.2222.2.2"
                    "2...2..2...2"
                    "222.2..2.222"
                    "2......2...2"
                    "2.2222.222.2"
                    "2.2........2"
                    "2...22222..2"
                    "222222222222";

const int COIN_X[5] = {10, 5, 10, 1, 8};
const int COIN_Y[5] = {1, 5, 9, 10, 3};
bool taken[5] = {false, false, false, false, false};

int x = 1;
int y = 1;

void setup() {
}

void loop() {
  clear();
  drawImage(0, 0, 12, MAZE);

  int nx = x;                              // where a step would go: one way at a time
  int ny = y;
  if (repeated(BUTTON_LEFT)) nx = x - 1;
  else if (repeated(BUTTON_RIGHT)) nx = x + 1;
  else if (repeated(BUTTON_UP)) ny = y - 1;
  else if (repeated(BUTTON_DOWN)) ny = y + 1;
  if (getPixel(nx, ny) != MEDIUM) {        // not a wall: step
    x = nx;
    y = ny;
  }

  for (int i = 0; i < 5; i++) {
    if (!taken[i] && x == COIN_X[i] && y == COIN_Y[i]) {
      taken[i] = true;
      score = score + 1;
      sweep(2000, 4000, 60);
      if (score == 5) win();
    }
    if (!taken[i]) drawPixel(COIN_X[i], COIN_Y[i], BRIGHT);
  }
  drawPixel(x, y, FULL);
}
