/*
 * A message: press A and the other board flashes and beeps.
 *
 * A board says only one number at a time, and keeps saying it. So a message is a change: each
 * press of A adds one to the number this board sends; when the number from the other board is
 * not the one heard before, the other pressed.
 *
 * Try: B sends a different message (add 1000 instead of 1, and tell them apart on the other
 * side); count the pings received.
 */
#include <kc.h>

GAME_FOR_TWO("PING");

int32_t pings = 0;   // how many times this board pinged
int32_t heard = 0;   // the other's count, as last heard
int flash = 0;       // loops the flash still shows

void setup() {
}

void loop() {
  if (pressed(BUTTON_A)) pings = pings + 1;
  send(pings);

  if (received() != heard) {
    heard = received();
    flash = 10;
    tone(NOTE_E7, 80);
  }

  clear();
  if (flash > 0) {
    fillRect(2, 2, 8, 8, BRIGHT);
    flash = flash - 1;
  } else {
    drawRect(2, 2, 8, 8, DIM);
  }
}
