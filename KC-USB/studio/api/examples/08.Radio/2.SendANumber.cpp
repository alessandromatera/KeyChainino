/*
 * Sending a number: Up and Down set yours (at the top); the other board's shows at the bottom.
 *
 * send(n) tells the other board a number; it keeps hearing it until you send another, so there's
 * no harm in sending it every loop. received() is the latest number from the other board (0 until
 * it has sent one). It arrives two loops or so after it was sent: quick, but not at once.
 *
 * Try: send a light instead of a number (OFF to FULL) and fill the other board's screen with it.
 */
#include <kc.h>

GAME_FOR_TWO("NUMBERS");

int mine = 0;

void setup() {
}

void loop() {
  if (repeated(BUTTON_UP)) mine = min(mine + 1, 99);
  if (repeated(BUTTON_DOWN)) mine = max(mine - 1, 0);
  send(mine);

  clear();
  drawNumber(11, 0, mine, FULL);
  drawNumber(11, 7, received(), MEDIUM);
}
