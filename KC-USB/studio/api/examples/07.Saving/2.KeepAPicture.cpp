/*
 * Keeping a picture: draw with a cursor, and the picture is still there next time.
 *
 * The D-pad moves the cursor (it blinks), A lights or clears the pixel under it, B keeps the
 * picture at once (a beep says so); leaving keeps it too.
 *
 * A game keeps up to 100 bytes. A pixel here is on or off, so a row of 12 fits in one uint16_t
 * (bit x is the pixel at x) and the picture in 12 of them: 24 bytes. They're in a struct, saved
 * and loaded as one thing.
 *
 *   rows[y] & (1 << x)    is pixel (x, y) on?
 *   rows[y] ^= (1 << x)   switch it
 *
 * Try: a second picture (two in the struct, 48 bytes) and B to switch between them.
 */
#include <kc.h>

TOOL("SKETCH");

struct Picture {
  uint16_t rows[12];
};

Picture picture;   // all zero: an empty picture
int x = 5;
int y = 5;
bool blink = false;

void setup() {
  load(picture);
}

void loop() {
  if (repeated(BUTTON_LEFT)) x = max(x - 1, 0);
  if (repeated(BUTTON_RIGHT)) x = min(x + 1, 11);
  if (repeated(BUTTON_UP)) y = max(y - 1, 0);
  if (repeated(BUTTON_DOWN)) y = min(y + 1, 11);
  if (pressed(BUTTON_A)) picture.rows[y] ^= (1 << x);
  if (pressed(BUTTON_B)) {
    save(picture);
    tone(NOTE_C7, 50);
  }
  if (every(250)) blink = !blink;

  clear();
  for (int py = 0; py < 12; py++) {
    for (int px = 0; px < 12; px++) {
      if (picture.rows[py] & (1 << px)) drawPixel(px, py, BRIGHT);
    }
  }
  if (blink) drawPixel(x, y, FULL);
  else if (!(picture.rows[y] & (1 << x))) drawPixel(x, y, DIM);
}

void leave() {
  save(picture);
}
