/*
 * Which player: the first step of every game for two.
 *
 * Start it on two KCs and hold them close together. When they have found each other, both show
 * the same two-digit number: press A on both. Then the game starts on the two boards at once,
 * and each shows its number: 1 or 2.
 *
 * player() is 1 or 2. Player 1's board is the referee in a game for two: when the two boards could
 * see something differently (who was first, where a random thing falls), player 1 works it out and
 * tells player 2.
 *
 * Holding B + A leaves on either board, and the other is told. While two are playing the board
 * never sleeps: the radio is on, so keep games for two short.
 */
#include <kc.h>

GAME_FOR_TWO("WHICH PLAYER");

void setup() {
}

void loop() {
  clear();
  drawChar(4, player() == 1 ? '1' : '2');
}
