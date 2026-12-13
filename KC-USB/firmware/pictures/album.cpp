/*
 * pictures/album.cpp — the book (album.h), from the items (pictures.h).
 */
#include "album.h"

#include <string.h>

#include "board.h"
#include "pictures_data.h"
#include "save.h"
#include "sound.h"

namespace album {

static PicSettings set;               // ITEM 11, or the defaults
static uint8_t perItem[PIC_DRAW_ITEMS];  // drawings in each of items 12..15
static uint8_t cardsIn[PIC_DRAW_ITEMS];  // each item's text cards: bit k = its record k (pictures.h)
static uint8_t nDraws;
static uint8_t chosen[NUM_BUILTIN];   // the PICS shown, in the library's order
static uint8_t nChosen;
static uint8_t cur;                   // the place shown
static uint8_t vol;                   // the volume now (B changes it; saved with the place)

static void defaults(PicSettings& s) {
  memset(&s, 0, sizeof(s));
  s.format = PIC_FORMAT;
  s.volume = VOL_LOW;
  memcpy_P(s.choice, DEFAULT_CHOICE, sizeof(s.choice));
}

void begin() {
  uint8_t n = save::loadItem(ITEM_PIC_SETTINGS, &set, sizeof(set));
  if (n != sizeof(set) || set.format != PIC_FORMAT || set.volume > VOL_HIGH) defaults(set);

  nDraws = 0;
  uint8_t buf[ITEM_MAX];
  for (uint8_t i = 0; i < PIC_DRAW_ITEMS; i++) {
    uint8_t len = save::loadItem((uint8_t)(ITEM_PIC_DRAWS + i), buf, sizeof(buf));
    uint8_t extra = len % PIC_DRAW_BYTES;  // 0: drawings only, 1: the cards' mask after them; the link lets no other in
    perItem[i] = extra > 1 ? 0 : (uint8_t)(len / PIC_DRAW_BYTES);
    if (perItem[i] > PIC_DRAWS_PER_ITEM) perItem[i] = PIC_DRAWS_PER_ITEM;
    cardsIn[i] = extra == 1 && perItem[i] ? (uint8_t)(buf[len - 1] & ((1u << perItem[i]) - 1)) : 0;
    nDraws = (uint8_t)(nDraws + perItem[i]);
  }

  nChosen = 0;
  for (uint8_t i = 0; i < NUM_BUILTIN; i++) {
    uint8_t uid = pgm_read_byte(&PICS[i].uid);
    if (set.choice[uid >> 3] & (1 << (uid & 7))) chosen[nChosen++] = i;
  }
  if (!nDraws && !nChosen) chosen[nChosen++] = 0;  // never an empty book: the first picture

  cur = set.selected < size() ? set.selected : 0;
  vol = set.volume;
}

uint8_t size() { return (uint8_t)(nDraws + nChosen); }
uint8_t drawings() { return nDraws; }
uint8_t index() { return cur; }

void step(int8_t d) {
  int16_t n = size();
  cur = (uint8_t)((((int16_t)cur + d) % n + n) % n);
}

bool isDrawing() { return cur < nDraws; }
uint8_t builtin() { return chosen[cur - nDraws]; }

void unpack(const uint8_t* b, uint16_t rows[12]) {
  for (uint8_t y = 0; y < 12; y++) {
    uint16_t w = 0;
    for (uint8_t x = 0; x < 12; x++) {
      uint8_t i = (uint8_t)(y * 12 + x);
      if (b[i >> 3] & (1 << (i & 7))) w |= (uint16_t)(1u << x);
    }
    rows[y] = w;
  }
}

/* where the place shown's drawing is: its item (0..3) and its record in it */
static void locate(uint8_t& item, uint8_t& k) {
  k = cur;
  item = 0;
  while (k >= perItem[item]) k = (uint8_t)(k - perItem[item++]);  // cur < nDraws: it stops inside
}

uint8_t text(char out[PIC_TEXT_MAX]) {
  if (!isDrawing()) return 0;
  uint8_t item, k;
  locate(item, k);
  if (!(cardsIn[item] & (1u << k))) return 0;
  uint8_t buf[ITEM_MAX];
  save::loadItem((uint8_t)(ITEM_PIC_DRAWS + item), buf, sizeof(buf));
  const uint8_t* r = buf + k * PIC_DRAW_BYTES;
  uint8_t n = 0;
  while (n < PIC_TEXT_MAX && r[n]) {
    out[n] = (char)r[n];
    n++;
  }
  return n;
}

void load(uint16_t rows[12]) {
  if (isDrawing()) {
    uint8_t item, k;
    locate(item, k);
    uint8_t buf[ITEM_MAX];
    save::loadItem((uint8_t)(ITEM_PIC_DRAWS + item), buf, sizeof(buf));
    unpack(buf + k * PIC_DRAW_BYTES, rows);
  } else {
    uint16_t f = pgm_read_word(&PICS[builtin()].frame);
    for (uint8_t y = 0; y < 12; y++) rows[y] = pgm_read_word(&FRAMES[f][y]);
  }
}

uint8_t volume() { return vol; }
void setVolume(uint8_t v) {
  if (v > VOL_HIGH) return;
  vol = v;
  saveSelection();  // at once, as the games keep their sound setting (the place shown goes with it)
}
const PicSettings& settings() { return set; }

void store(const PicSettings& s) {
  set = s;
  save::storeItem(ITEM_PIC_SETTINGS, &set, sizeof(set));  // writes only if the bytes differ
}

void saveSelection() {
  if (set.selected == cur && set.volume == vol) return;
  PicSettings s = set;
  s.selected = cur;
  s.volume = vol;
  store(s);
}

}  // namespace album
