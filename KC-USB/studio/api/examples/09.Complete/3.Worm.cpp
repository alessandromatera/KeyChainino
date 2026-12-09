/*
 * WORM: a snake game, built step by step. Read the steps in order; each is a few lines.
 *
 *   Step 1  The head moves by itself, a pixel every stepMs, the way the D-pad last pointed (never
 *           straight back). Off one edge, on at the other.
 *   Step 2  A body: the head's last places, in two arrays. Each step, everything moves back one
 *           place, the head's new place goes in front, and the last one falls off the end.
 *   Step 3  Food, at a random place off the worm. Eaten: the worm grows by one (that step the end
 *           doesn't fall off), a point, and a little quicker.
 *   Step 4  Biting yourself loses the round; 30 long wins it.
 *
 * The KC's own SNAKE does more: two quick presses are both kept (Up then Left at once is a clean
 * U-turn), and A held sprints. Play it, then try to add them here.
 */
#include <kc.h>

GAME("WORM");

#define LONGEST 30

int bodyX[LONGEST];          // Step 2: bodyX[0], bodyY[0] is the head
int bodyY[LONGEST];
int length = 3;
int wayX = 1;                // Step 1: moving right
int wayY = 0;
int nextX = 1;               // the way the last press pointed
int nextY = 0;
int stepMs = 250;
int wait = 0;
int foodX = 0;               // Step 3
int foodY = 0;

// Is (x, y) on the first `count` pieces of the worm?
bool onWorm(int x, int y, int count) {
  for (int i = 0; i < count; i++) {
    if (bodyX[i] == x && bodyY[i] == y) return true;
  }
  return false;
}

void placeFood() {
  do {
    foodX = random(12);
    foodY = random(12);
  } while (onWorm(foodX, foodY, length));
}

void setup() {
  for (int i = 0; i < length; i++) {
    bodyX[i] = 4 - i;
    bodyY[i] = 5;
  }
  placeFood();
}

void loop() {
  // Step 1: the D-pad points the way; a turn only, never straight back into the neck.
  if (pressed(BUTTON_UP) && wayY == 0) { nextX = 0; nextY = -1; }
  if (pressed(BUTTON_DOWN) && wayY == 0) { nextX = 0; nextY = 1; }
  if (pressed(BUTTON_LEFT) && wayX == 0) { nextX = -1; nextY = 0; }
  if (pressed(BUTTON_RIGHT) && wayX == 0) { nextX = 1; nextY = 0; }

  wait = wait + LOOP_MS;
  if (wait >= stepMs) {
    wait = wait - stepMs;
    wayX = nextX;
    wayY = nextY;
    int headX = (bodyX[0] + wayX + 12) % 12;   // + 12 and % 12: off one edge, on at the other
    int headY = (bodyY[0] + wayY + 12) % 12;

    // Step 4: the end of the tail moves away this step, so only the pieces before it bite.
    if (onWorm(headX, headY, length - 1)) {
      noise(400, 300);
      invertScreen();
      delay(400);
      lose();
      return;
    }

    // Step 3: eating makes the worm one longer before it moves.
    bool eats = (headX == foodX && headY == foodY);
    if (eats) length = length + 1;

    // Step 2: everything back one place, the head in front.
    for (int i = length - 1; i > 0; i--) {
      bodyX[i] = bodyX[i - 1];
      bodyY[i] = bodyY[i - 1];
    }
    bodyX[0] = headX;
    bodyY[0] = headY;

    if (eats) {
      score = score + 1;
      sweep(2000, 3500, 40);
      stepMs = max(stepMs - 6, 110);
      if (length == LONGEST) win();
      else placeFood();
    }
  }

  clear();
  if (frames() % 15 < 10) drawPixel(foodX, foodY, BRIGHT);   // the food blinks: on 10 loops of 15
  for (int i = 1; i < length; i++) drawPixel(bodyX[i], bodyY[i], MEDIUM);
  drawPixel(bodyX[0], bodyY[0], FULL);
}
