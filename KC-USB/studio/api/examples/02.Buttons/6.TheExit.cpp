/*
 * The exit: why B and A are never held together in a game.
 *
 * B lights the left box, A the right one, as long as each is held. Now hold both: after a
 * moment the game freezes and a ring fills round the edge; keep holding and the KC leaves to the
 * menu. Let go before the ring is full and the game is paused instead: any button carries on.
 *
 * That is the same in every game on the KC, so the player always knows the way out. It means
 * your game must never need B and A held together (run with one, jump with the other would
 * freeze it): give one of them to the D-pad instead. Tapping both at once is fine.
 */
#include <kc.h>

TOOL("THE EXIT");

void setup() {
}

void loop() {
  clear();
  drawRect(1, 3, 4, 5, DIM);
  drawRect(7, 3, 4, 5, DIM);
  if (held(BUTTON_B)) fillRect(1, 3, 4, 5, BRIGHT);
  if (held(BUTTON_A)) fillRect(7, 3, 4, 5, BRIGHT);
}
