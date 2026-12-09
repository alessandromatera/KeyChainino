/*
 * Effects on events: a little scene where each thing that happens has its sound.
 *
 *   A    jump:   sweep(1000, 3000, 120), a pitch that slides up; and a soft thud on landing
 *   Up   laser:  sweep(4000, 1500, 150), sliding down
 *   B    crash:  noise(900, 250), rough, and the screen flashes (invertScreen)
 *
 * Effects are short (20 to 250 ms), each different, and come exactly when the thing happens:
 * that's what makes a game feel alive. A new effect cuts off the one playing.
 *
 * Try: a sound when the laser reaches the top; your own jump sound; a lower, longer crash.
 */
#include <kc.h>

TOOL("EFFECTS");

#define FLOOR (10 * 256)

int y = FLOOR;     // the jumper's height, in 256ths (FLOOR: standing)
int vy = 0;        // its speed up (-) or down (+)
int laser = 0;     // loops the laser still shows
int flash = 0;     // loops the flash still shows

void setup() {
}

void loop() {
  if (pressed(BUTTON_A) && y == FLOOR) {
    vy = -300;
    sweep(1000, 3000, 120);
  }
  if (pressed(BUTTON_UP)) {
    laser = 6;
    sweep(4000, 1500, 150);
  }
  if (pressed(BUTTON_B)) {
    flash = 4;
    noise(900, 250);
  }

  if (y < FLOOR || vy < 0) {
    vy = vy + 25;            // gravity
    y = y + vy;
    if (y >= FLOOR) {
      y = FLOOR;
      vy = 0;
      tone(1500, 20);        // landed
    }
  }

  clear();
  drawLine(0, 11, 11, 11, DIM);            // the ground
  drawPixel(5, y / 256, FULL);             // the jumper
  if (laser > 0) {
    drawLine(5, y / 256 - 1, 5, 0, BRIGHT);
    laser = laser - 1;
  }
  if (flash > 0) {
    invertScreen();
    flash = flash - 1;
  }
}
