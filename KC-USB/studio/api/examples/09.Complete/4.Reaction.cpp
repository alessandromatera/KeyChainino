/*
 * REACTION: wait for the light, then press A as fast as you can.
 *
 * Five tries. Each try's time shows in ms; the score is 1000 minus the average, so the quicker,
 * the higher. A press before the light counts as a whole second.
 *
 * The game has three moments, kept in `state`: waiting in the dark (a random wait, so it can't
 * be guessed), the light on (counting), the time shown. Each loop() does what its moment needs.
 * The time is counted in loops of 20 ms: fine enough to tell 250 ms from 300.
 */
#include <kc.h>

GAME("REACTION");

#define WAITING 0
#define LIT 1
#define SHOWING 2

int state = WAITING;
int timer = 0;      // WAITING: ms still to wait; LIT: ms since the light; SHOWING: ms still to show
int tries = 0;
int total = 0;      // the times of the tries so far, added up
int last = 0;       // the last try's time

void endTry(int ms) {
  last = ms;
  total = total + ms;
  tries = tries + 1;
  state = SHOWING;
  timer = 1200;
}

void setup() {
  timer = random(1000, 3000);
}

void loop() {
  if (state == WAITING) {
    timer = timer - LOOP_MS;
    if (pressed(BUTTON_A)) {
      noise(400, 200);              // too early
      endTry(1000);
    } else if (timer <= 0) {
      state = LIT;
      timer = 0;
    }
  } else if (state == LIT) {
    timer = timer + LOOP_MS;
    if (pressed(BUTTON_A) || timer >= 1000) {
      tone(NOTE_E7, 40);
      endTry(min(timer, 1000));
    }
  } else {
    timer = timer - LOOP_MS;
    if (timer <= 0) {
      if (tries == 5) {
        score = max(1000 - total / 5, 0);
        win();
      } else {
        state = WAITING;
        timer = random(1000, 3000);
      }
    }
  }

  clear();
  if (state == LIT) fillRect(4, 3, 4, 4, FULL);
  if (state == SHOWING) drawNumber(11, 3, last);
  for (int i = 0; i < tries; i++) drawPixel(2 + i * 2, 11, DIM);   // the tries done
}
