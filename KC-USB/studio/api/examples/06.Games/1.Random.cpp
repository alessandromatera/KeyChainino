/*
 * Random numbers: a die. Press A to roll it.
 *
 * random(1, 7) is a whole number from 1 to 6 (the second number is never reached, as in
 * Arduino). For a moment the die shows random faces with a click each, then it stops on the one
 * rolled.
 *
 * The six faces are written as 3 x 3 grids of pips ('#'), and each pip is drawn as a 2 x 2 box.
 *
 * Try: two dice (random(1, 7) twice, side by side, smaller pips); a coin (random(2)).
 */
#include <kc.h>

TOOL("ROLL");

const char* const FACES[6] = {
    "....#....",   // row by row: the top row's 3, the middle's 3, the bottom's 3
    "#.......#",
    "#...#...#",
    "#.#...#.#",
    "#.#.#.#.#",
    "#.##.##.#",
};

int value = 1;
int rolling = 0;   // loops of rolling left

void setup() {
}

void loop() {
  if (pressed(BUTTON_A)) rolling = 15;

  if (rolling > 0) {
    rolling = rolling - 1;
    if (rolling % 3 == 0) {           // a new face every 3 loops, then the last one stays
      value = random(1, 7);
      tone(2500, 10);
    }
  }

  clear();
  const char* face = FACES[value - 1];
  for (int row = 0; row < 3; row++) {
    for (int col = 0; col < 3; col++) {
      if (face[row * 3 + col] == '#') fillRect(1 + col * 4, 1 + row * 4, 2, 2, FULL);
    }
  }
}
