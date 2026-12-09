/*
 * Game over, and the win: cross four lanes of traffic, from the bottom to the top.
 *
 * Hit by a car: lose(). At the top: win(), with a score for the time left (300 at once, 10 less
 * every second). The KC then plays the tune, shows the score and the record, and the menu is back.
 *
 * Before lose(), the game shows the crash: a flash and a noise, and delay(400) to see it. It's
 * the one place a delay() is right: nothing else is meant to happen.
 *
 * Each lane has two cars, 2 pixels long, a lane's speed in 256ths of a pixel (negative: to the
 * left). A car leaving one side comes back on the other: % 12 wraps x round the screen.
 *
 * Try: a fifth lane; faster cars each time you cross, with the score growing.
 */
#include <kc.h>

GAME("CROSSING");

const int LANE_Y[4] = {2, 4, 6, 8};
const int LANE_SPEED[4] = {40, -60, 80, -30};
int carX[4][2] = {{0, 6 * 256}, {2 * 256, 8 * 256}, {1 * 256, 7 * 256}, {4 * 256, 10 * 256}};

int x = 5;
int y = 11;

bool onCar(int px, int py) {
  for (int lane = 0; lane < 4; lane++) {
    if (py != LANE_Y[lane]) continue;
    for (int c = 0; c < 2; c++) {
      int cx = carX[lane][c] / 256;
      if (px == cx || px == (cx + 1) % 12) return true;
    }
  }
  return false;
}

void setup() {
}

void loop() {
  for (int lane = 0; lane < 4; lane++) {
    for (int c = 0; c < 2; c++) {
      carX[lane][c] = (carX[lane][c] + LANE_SPEED[lane] + 12 * 256) % (12 * 256);
    }
  }

  if (pressed(BUTTON_UP)) y = y - 1;
  if (pressed(BUTTON_DOWN)) y = min(y + 1, 11);
  if (pressed(BUTTON_LEFT)) x = max(x - 1, 0);
  if (pressed(BUTTON_RIGHT)) x = min(x + 1, 11);

  clear();
  for (int lane = 0; lane < 4; lane++) {
    for (int c = 0; c < 2; c++) {
      int cx = carX[lane][c] / 256;
      drawPixel(cx, LANE_Y[lane], BRIGHT);
      drawPixel((cx + 1) % 12, LANE_Y[lane], BRIGHT);
    }
  }
  drawLine(0, 0, 11, 0, DIM);   // the far side
  drawPixel(x, y, FULL);

  if (onCar(x, y)) {
    invertScreen();
    noise(700, 300);
    delay(400);
    lose();
  } else if (y == 0) {
    score = max(300 - (int)(millis() / 100), 0);
    win();
  }
}
