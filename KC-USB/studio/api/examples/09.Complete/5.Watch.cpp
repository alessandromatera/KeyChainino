/*
 * WATCH: a watch face. The hour at the top, the minutes under it, and a dot that runs round the
 * edge with the seconds, once a minute.
 *
 * The KC keeps the time of day once its owner has set it (the CLOCK card, or KC Studio). Until
 * then the face says so.
 *
 * The hour is BRIGHT and the minutes MEDIUM, so the two are told apart at a glance, and the one
 * dot at FULL: a watch face is on a long time, so it's drawn light on the cell. Like everything
 * on the KC it sleeps when left alone (keepAwake(true) would keep it on, and empty the cell in a
 * day or two).
 *
 * Try: a 12-hour face; the seconds as a bar instead; an alarm at a time you choose.
 */
#include <kc.h>

TOOL("WATCH");

// the pixel `pos` along the edge, going round from the top left: 44 pixels in all
void edgePixel(int pos, int light) {
  if (pos < 12) drawPixel(pos, 0, light);
  else if (pos < 23) drawPixel(11, pos - 11, light);
  else if (pos < 34) drawPixel(33 - pos, 11, light);
  else drawPixel(0, 44 - pos, light);
}

void setup() {
  if (!clockIsSet()) scroll("SET THE CLOCK FIRST");
}

void loop() {
  clear();
  if (!clockIsSet()) {
    drawChar(4, '?', MEDIUM);
    return;
  }

  if (hour() >= 10) drawNumber(4, 1, hour() / 10, BRIGHT);
  drawNumber(8, 1, hour() % 10, BRIGHT);
  drawNumber(4, 6, minute() / 10, MEDIUM);
  drawNumber(8, 6, minute() % 10, MEDIUM);
  edgePixel(second() * 44 / 60, FULL);
}
