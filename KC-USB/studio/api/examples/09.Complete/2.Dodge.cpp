/*
 * DODGE: rocks fall; stay out of their way.
 *
 * Left and Right move you along the bottom row. Every rock that goes by is a point; one hit and
 * the round is over. The more points, the more rocks and the faster they fall. It can't be won:
 * the score is how long you lasted, and the record is the one to beat.
 *
 * Rocks live in arrays: a rock that has gone by is free for a new one.
 */
#include <kc.h>

GAME("DODGE");

ICON("............"
     "...#........"
     "........#..."
     "............"
     ".....#......"
     "..........#."
     "..#........."
     "............"
     "............"
     ".....#......"
     "............");

INTRO_TUNE("T300 E6 G A:2 G E:2 A:4");
LOSE_TUNE("T200 A6:2 E:2 C:2 A5:6");

#define ROCKS 6

int me = 5;
int rockX[ROCKS];
int rockY[ROCKS];          // in 256ths of a pixel
int rockSpeed[ROCKS];
bool falling[ROCKS] = {false, false, false, false, false, false};
int nextRock = 400;

void setup() {
}

void loop() {
  me = constrain(me + slide(40), 0, 11);

  nextRock = nextRock - LOOP_MS;
  if (nextRock <= 0) {
    nextRock = max(700 - score * 10, 180);
    for (int i = 0; i < ROCKS; i++) {
      if (!falling[i]) {
        falling[i] = true;
        rockX[i] = random(12);
        rockY[i] = 0;
        rockSpeed[i] = random(40, 70) + score;
        break;
      }
    }
  }

  bool hit = false;
  for (int i = 0; i < ROCKS; i++) {
    if (!falling[i]) continue;
    rockY[i] = rockY[i] + rockSpeed[i];
    int row = rockY[i] / 256;
    if (row == 11 && rockX[i] == me) {
      hit = true;
    } else if (row > 11) {
      falling[i] = false;
      score = score + 1;
      if (score % 10 == 0) tone(NOTE_E7, 60);   // every ten points
    }
  }

  clear();
  for (int i = 0; i < ROCKS; i++) {
    if (falling[i]) drawPixel(rockX[i], rockY[i] / 256, BRIGHT);
  }
  drawPixel(me, 11, FULL);

  if (hit) {
    invertScreen();
    noise(600, 300);
    delay(400);
    lose();
  }
}
