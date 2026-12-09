/*
 * CATCH: fruit falls; catch it in the basket.
 *
 * Left and Right move the basket (slide(): a tap is one pixel). Each fruit caught is a point,
 * and they fall faster as the score grows. A fruit missed costs a life: the game stands still
 * for a second and shows the lives left; with none left the round is lost. Catch 50 to win.
 *
 * Everything from the folders before: a game with its icon and tunes, slide(), speeds in 256ths
 * of a pixel, random(), lives shown only when they matter, the score, win() and lose().
 */
#include <kc.h>

GAME("CATCH");

ICON("............"
     "......#....."
     "............"
     "...#........"
     "............"
     "........#..."
     "............"
     "............"
     "...#....#..."
     "...######..."
     "............");

INTRO_TUNE("T360 G6 C7 E G:2 E:2 G:4");
WIN_TUNE("T360 C7 E G C8:2 G7 C8:6");
LOSE_TUNE("T240 E7:2 C:2 A6:2 F:6");

#define FRUITS 2

int basket = 4;            // the basket's left column; it is 3 wide
int fruitX[FRUITS];
int fruitY[FRUITS];        // in 256ths of a pixel
bool falling[FRUITS] = {false, false};
int lives = 3;
int nextFruit = 600;       // ms until the next fruit
int stopped = 0;           // ms the game still stands still after a miss

void dropFruit() {
  for (int i = 0; i < FRUITS; i++) {
    if (!falling[i]) {
      falling[i] = true;
      fruitX[i] = random(12);
      fruitY[i] = 0;
      return;
    }
  }
}

void setup() {
}

void loop() {
  if (stopped > 0) {
    stopped = stopped - LOOP_MS;
    clear();
    for (int i = 0; i < lives; i++) drawPixel(4 + i * 2, 5, DIM);
    return;
  }

  basket = constrain(basket + slide(), 0, 12 - 3);

  nextFruit = nextFruit - LOOP_MS;
  if (nextFruit <= 0) {
    dropFruit();
    nextFruit = max(1400 - score * 20, 500);
  }

  int speed = min(30 + score * 2, 140);
  for (int i = 0; i < FRUITS; i++) {
    if (!falling[i]) continue;
    fruitY[i] = fruitY[i] + speed;
    int row = fruitY[i] / 256;
    if (row >= 10 && fruitX[i] >= basket && fruitX[i] < basket + 3) {
      falling[i] = false;
      score = score + 1;
      sweep(1500, 3000, 50);
      if (score == 50) win();
    } else if (row > 11) {
      falling[i] = false;
      lives = lives - 1;
      noise(500, 200);
      stopped = 1000;
      if (lives == 0) lose();
    }
  }

  clear();
  for (int i = 0; i < FRUITS; i++) {
    if (falling[i]) drawPixel(fruitX[i], fruitY[i] / 256, BRIGHT);
  }
  drawPixel(basket, 10, FULL);
  drawPixel(basket + 2, 10, FULL);
  drawLine(basket, 11, basket + 2, 11, FULL);
}
