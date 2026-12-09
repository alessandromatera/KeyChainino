/*
 * Lives: a light comes on at one of the four edges; press that way on the D-pad before it goes.
 *
 * Too late, or the wrong way, costs a life; with none left, lose(). Each catch is a point, and
 * the lights get quicker.
 *
 * The lives show only when the player looks for them: after a loss, as pips in the middle at DIM,
 * where the game waits a moment. Pips always on screen would look like something to catch.
 *
 * Try: start with 5 lives; a life back every 10 points; a fifth light, A, in the middle.
 */
#include <kc.h>

GAME("FOUR WAYS");

const int WAYS[4] = {BUTTON_UP, BUTTON_RIGHT, BUTTON_DOWN, BUTTON_LEFT};

int lives = 3;
int target = -1;       // the edge lit (0 up, 1 right, 2 down, 3 left), -1: none
int timeLeft = 0;      // ms the light still stays
int speed = 1200;      // ms each light stays
int pause = 800;       // ms of dark before the next light
bool showLives = false;

void setup() {
}

void loop() {
  if (target >= 0) {
    timeLeft = timeLeft - LOOP_MS;
    int way = -1;
    for (int i = 0; i < 4; i++) {
      if (pressed(WAYS[i])) way = i;
    }
    if (way == target) {
      score = score + 1;
      tone(NOTE_C7, 40);
      speed = max(speed - 40, 400);
      target = -1;
      pause = 300;
    } else if (way >= 0 || timeLeft <= 0) {
      lives = lives - 1;
      noise(600, 200);
      if (lives == 0) lose();
      target = -1;
      pause = 1200;
      showLives = true;
    }
  } else {
    pause = pause - LOOP_MS;
    if (pause <= 0) {
      target = random(4);
      timeLeft = speed;
      showLives = false;
    }
  }

  clear();
  if (target == 0) fillRect(4, 0, 4, 2, BRIGHT);
  if (target == 1) fillRect(10, 4, 2, 4, BRIGHT);
  if (target == 2) fillRect(4, 10, 4, 2, BRIGHT);
  if (target == 3) fillRect(0, 4, 2, 4, BRIGHT);
  if (showLives) {
    for (int i = 0; i < lives; i++) drawPixel(4 + i * 2, 5, DIM);
  } else {
    fillRect(5, 5, 2, 2, FULL);     // you, in the middle
  }
}
