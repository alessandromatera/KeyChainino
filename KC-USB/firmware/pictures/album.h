/*
 * pictures/album.h — the book the buttons go through (pictures.h):
 *
 *   [ the child's drawings, the newest first ] [ the chosen built-ins, in the library's order ]
 *
 * read from the save area's items 11..15 (pictures.h), never kept whole in RAM: a drawing is read from its item
 * when it is shown.
 */
#ifndef KC_PICTURES_ALBUM_H
#define KC_PICTURES_ALBUM_H

#include <stdint.h>

#include "pictures.h"

namespace album {

void begin();  // read the items (again: after a link session, or a drop taken)

uint8_t size();       // drawings + chosen built-ins (never 0)
uint8_t drawings();   // how many drawings
uint8_t index();      // the place shown
void step(int8_t d);  // move by d, round the ends

bool isDrawing();   // the place shown is a drawing (or a text card: text() says)
uint8_t text(char out[PIC_TEXT_MAX]);  // the place shown's text card: its characters and their count (0: not a card)
uint8_t builtin();  // the built-in shown, an index into PICS (when !isDrawing())

void load(uint16_t rows[12]);  // the place shown's still picture (not for a text card)

uint8_t volume();             // the volume now (sound.h VOL_*): the settings', or B's since
void setVolume(uint8_t v);    // B's: written into the settings at once, with the place shown
const PicSettings& settings();
void store(const PicSettings& s);  // into ITEM 11 (only what changed is written)
void saveSelection();         // the place shown and the volume into the settings (written only if they changed)

/* A drawing's 18 bytes into rows (pictures.h's packing). */
void unpack(const uint8_t* b, uint16_t rows[12]);

}  // namespace album

#endif
