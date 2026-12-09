/*
 * icons.h — the pictures the engine and menu share: the KeyChainino faces
 * and the settings' icons. Each game's own icon is in its file under
 * src/games/. Packed 12-row bitmaps (bit x of word y = pixel x,y), drawn
 * with gfx::drawIconP(); tools/pack_icon.py makes them from ASCII art.
 *
 * Settings icons keep rows 9-11 empty: the menu draws the value there.
 */
#ifndef KC_ICONS_H
#define KC_ICONS_H

#include "board.h"

extern const uint16_t KeyChaininoFace[12] PROGMEM;
extern const uint16_t KeyChaininoSadFace[12] PROGMEM;

extern const uint16_t ICON_SET_SOUND[12] PROGMEM;
extern const uint16_t ICON_SET_SLEEP[12] PROGMEM;
extern const uint16_t ICON_SET_SCORES[12] PROGMEM;
extern const uint16_t ICON_SET_GEAR[12] PROGMEM;  // the menu's settings card (row 11 empty)
extern const uint16_t ICON_TOOLS[12] PROGMEM;     // the menu's TOOLS card: a toolbox (row 11 empty)

namespace icons {
/* The SOUND picture for a step (0..3: OFF, EFFECTS, LOW, HIGH; sound::stepOf): the speaker, then the
   cross for OFF, a sparkle for EFFECTS (effects, no tunes), two bars for LOW, three for HIGH, all at the card light, rows 0-9 shifted by oy. The settings card adds its
   segments under it; the pause and the menu's mute show it alone. */
void drawSound(uint8_t step, int8_t oy = 0, int8_t ox = 0);  // ox: the settings carousel slides it sideways
}  // namespace icons

#endif
