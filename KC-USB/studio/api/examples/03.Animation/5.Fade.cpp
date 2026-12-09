/*
 * A fade: a square glows up from dark to FULL and back down, over and over.
 *
 * The KC's lights have five steps (OFF, DIM, MEDIUM, BRIGHT, FULL), so a fade is five steps too:
 * every 150 ms the light goes one step, and turns round at either end.
 *
 * Try: fade the whole screen (fillScreen); fade two squares in opposite directions.
 */
#include <kc.h>

TOOL("FADE");

int light = OFF;
int step = 1;

void setup() {
}

void loop() {
  if (every(150)) {
    light = light + step;
    if (light == FULL || light == OFF) step = -step;
  }

  clear();
  fillRect(4, 4, 4, 4, light);
}
