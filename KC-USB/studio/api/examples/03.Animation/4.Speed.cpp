/*
 * Speed in milliseconds: three dots, each stepping at its own pace.
 *
 * Each dot has a wait that grows by LOOP_MS (20 ms) every loop; when it reaches the dot's speed,
 * the dot takes a step and its wait goes down by the speed. So speeds are written in ms, the way
 * people think: a step every 100 ms is ten a second.
 *
 * Why not every()? It rounds to whole loops and can't change speed smoothly. This way a game can
 * speed up a little at a time (speed = speed - 5).
 *
 * Try: make the bottom dot speed up each lap; make one dot go back and forth.
 */
#include <kc.h>

TOOL("SPEED");

const int SPEED[3] = {100, 200, 400};   // ms per step
int x[3] = {0, 0, 0};
int wait[3] = {0, 0, 0};

void setup() {
}

void loop() {
  for (int i = 0; i < 3; i++) {
    wait[i] = wait[i] + LOOP_MS;
    if (wait[i] >= SPEED[i]) {
      wait[i] = wait[i] - SPEED[i];
      x[i] = (x[i] + 1) % 12;
    }
  }

  clear();
  for (int i = 0; i < 3; i++) drawPixel(x[i], 2 + i * 3, FULL);
}
