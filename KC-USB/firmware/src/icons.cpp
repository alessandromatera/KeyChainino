/*
 * icons.cpp — the faces (the original game's drawings) and the settings'
 * icons (tools/pack_icon.py).
 */
#include "icons.h"

#include "gfx.h"

const uint16_t KeyChaininoFace[12] PROGMEM = {
  0x000, 0x000, 0x000, 0x000, 0x060, 0x000,
  0x108, 0x0F0, 0x000, 0x000, 0x000, 0x000
};
const uint16_t KeyChaininoSadFace[12] PROGMEM = {
  0x000, 0x000, 0x000, 0x000, 0x060, 0x000,
  0x000, 0x0F0, 0x108, 0x000, 0x000, 0x000
};

/* A speaker; drawSound() adds one bar a step, or the cross for OFF. */
const uint16_t ICON_SET_SOUND[12] PROGMEM = {
  0x020, 0x030, 0x038, 0x03E, 0x03E, 0x03E,
  0x03E, 0x038, 0x030, 0x020, 0x000, 0x000
};
/* A crescent moon and a z */
const uint16_t ICON_SET_SLEEP[12] PROGMEM = {
  0x038, 0x00C, 0x706, 0x406, 0x206, 0x706,
  0x00C, 0x038, 0x000, 0x000, 0x000, 0x000
};
/* A trophy */
const uint16_t ICON_SET_SCORES[12] PROGMEM = {
  0x3FC, 0xFFF, 0xBFD, 0xBFD, 0xDFB, 0x1F8,
  0x0F0, 0x060, 0x060, 0x1F8, 0x000, 0x000
};
/* A toolbox: the handle, the lid with its latch, the box. */
const uint16_t ICON_TOOLS[12] PROGMEM = {
  0x0F0, 0x108, 0x7FE, 0x402, 0x462, 0x7FE,
  0x402, 0x402, 0x402, 0x7FE, 0x000, 0x000
};

/* A gear: the menu's settings card (teeth that are runs, no loose pixels) */
const uint16_t ICON_SET_GEAR[12] PROGMEM = {
  0x060, 0x36C, 0x3FC, 0x1F8, 0x79E, 0x79E,
  0x1F8, 0x3FC, 0x36C, 0x060, 0x000, 0x000
};

namespace icons {

void drawSound(uint8_t step, int8_t oy, int8_t ox) {
  gfx::drawIconP(ICON_SET_SOUND, BR_MAX, ox, oy);
  if (step == 0) {  // OFF: a cross where the bars go
    static const int8_t X[8][2] = {{8, 3}, {9, 4}, {10, 5}, {11, 6}, {11, 3}, {10, 4}, {9, 5}, {8, 6}};
    for (uint8_t i = 0; i < 8; i++) gfx::px((int8_t)(X[i][0] + ox), (int8_t)(X[i][1] + oy), BR_MAX);
    return;
  }
  if (step == 1) {  // EFFECTS: a sparkle, not a bar (one bar looks like a volume)
    gfx::vline((int8_t)(9 + ox), (int8_t)(2 + oy), (int8_t)(3 + oy), BR_MAX);
    gfx::hline((int8_t)(7 + ox), (int8_t)(8 + ox), (int8_t)(4 + oy), BR_MAX);
    gfx::hline((int8_t)(10 + ox), (int8_t)(11 + ox), (int8_t)(4 + oy), BR_MAX);
    gfx::vline((int8_t)(9 + ox), (int8_t)(5 + oy), (int8_t)(6 + oy), BR_MAX);
    return;
  }
  gfx::vline((int8_t)(7 + ox), (int8_t)(3 + oy), (int8_t)(6 + oy), BR_MAX);                  // LOW: two bars
  gfx::vline((int8_t)(9 + ox), (int8_t)(2 + oy), (int8_t)(7 + oy), BR_MAX);
  if (step >= 3) gfx::vline((int8_t)(11 + ox), (int8_t)(1 + oy), (int8_t)(8 + oy), BR_MAX);  // HIGH: three
}

}  // namespace icons
