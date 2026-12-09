/*
 * Text: a greeting that scrolls by, then two letters that stay.
 *
 * scroll() moves the text across from right to left, and the game waits for it to go by (any
 * button skips it). drawText() puts letters standing still; about two fit on 12 columns.
 *
 * Try: scroll your name; drawText(0, "OK"); drawChar(4, '7') for one character.
 */
#include <kc.h>

TOOL("TEXT");

void setup() {
  scroll("HELLO FROM THE KC");
}

void loop() {
  clear();
  drawText(1, "HI");
}
