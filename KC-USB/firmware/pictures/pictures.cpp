/*
 * pictures/pictures.cpp — the Pictures firmware's loop, the link's item check and the drop (pictures.h).
 */
#include "pictures.h"

#include <stddef.h>
#include <string.h>

#include "album.h"
#include "board.h"
#include "display.h"
#include "gfx.h"
#include "hw.h"
#include "input.h"
#include "power.h"
#include "save.h"
#include "show.h"
#include "sound.h"
#include "usblink.h"

namespace pictures {

uint32_t fnv1a(const uint8_t* b, uint32_t n) {
  uint32_t h = 2166136261u;
  for (uint32_t i = 0; i < n; i++) h = (h ^ b[i]) * 16777619u;
  return h;
}

/* A text card's record (pictures.h): characters the font has, the first not a space, then only zeros. */
static bool cardOk(const uint8_t* r) {
  if (r[0] <= 0x20 || r[0] > 0x7F) return false;
  uint8_t i = 1;
  while (i < PIC_TEXT_MAX && r[i] >= 0x20 && r[i] <= 0x7F) i++;
  while (i < PIC_TEXT_MAX && r[i] == 0) i++;
  return i == PIC_TEXT_MAX;
}

bool itemOk(uint32_t id, const uint8_t* b, int16_t n) {
  if (id == ITEM_PIC_SETTINGS) {
    return n == PIC_SETTINGS_BYTES && b[0] == PIC_FORMAT && b[2] <= VOL_HIGH && b[3] == 0;
  }
  if (id >= ITEM_PIC_DRAWS && id < ITEM_PIC_DRAWS + PIC_DRAW_ITEMS) {
    if (n < 0) return false;
    int16_t records = (int16_t)(n / PIC_DRAW_BYTES);
    if (records > PIC_DRAWS_PER_ITEM) return false;
    if (n % PIC_DRAW_BYTES == 0) return true;  // drawings only
    if (n % PIC_DRAW_BYTES != 1 || !records) return false;
    uint8_t mask = b[n - 1];  // the cards' mask: some card, none past the records, each a proper one
    if (!mask || (mask >> records)) return false;
    for (int16_t k = 0; k < records; k++) {
      if ((mask & (1u << k)) && !cardOk(b + k * PIC_DRAW_BYTES)) return false;
    }
    return true;
  }
  return false;
}

/* The drop (pictures.h): taken once, at start. True if it was. */
static bool takeDrop() {
  const PicDrop* d = (const PicDrop*)PIC_DROP_ADDR;  // the CodeFlash, mapped
  if (d->magic != PIC_DROP_MAGIC || d->format != PIC_FORMAT || d->count > PIC_DRAWS_MAX || d->volume > VOL_HIGH ||
      d->id == 0 || fnv1a((const uint8_t*)d, offsetof(PicDrop, sum)) != d->sum) {
    return false;  // none (erased flash, a stock game file left there, a cut copy)
  }
  PicSettings s = album::settings();
  uint32_t taken = (uint32_t)s.dropId[0] | (uint32_t)s.dropId[1] << 8 | (uint32_t)s.dropId[2] << 16 |
                   (uint32_t)s.dropId[3] << 24;
  if (taken == d->id) return false;
  uint8_t left = d->count, at = 0;
  for (uint8_t i = 0; i < PIC_DRAW_ITEMS; i++) {
    uint8_t n = left < PIC_DRAWS_PER_ITEM ? left : PIC_DRAWS_PER_ITEM;
    uint8_t buf[PIC_DRAWS_PER_ITEM * PIC_DRAW_BYTES + 1], mask = 0;
    for (uint8_t k = 0; k < n; k++, at++) {
      memcpy(buf + k * PIC_DRAW_BYTES, d->draws + at * PIC_DRAW_BYTES, PIC_DRAW_BYTES);
      if ((d->texts[at >> 3] & (1u << (at & 7))) && cardOk(d->draws + at * PIC_DRAW_BYTES)) mask = (uint8_t)(mask | (1u << k));
    }
    uint8_t len = (uint8_t)(n * PIC_DRAW_BYTES);
    if (mask) buf[len++] = mask;  // the cards' mask (pictures.h)
    save::storeItem((uint8_t)(ITEM_PIC_DRAWS + i), buf, len);
    left = (uint8_t)(left - n);
  }
  if (d->flags & PIC_DROP_CHOICE) memcpy(s.choice, d->choice, sizeof(s.choice));
  s.volume = d->volume;
  s.selected = 0;
  for (uint8_t i = 0; i < 4; i++) s.dropId[i] = (uint8_t)(d->id >> (8 * i));
  album::store(s);
  return true;
}

static uint8_t onLevel = VOL_LOW;  // B turns the sound back on at this level: the last one it was on

static void newBook() {
  album::begin();
  sound::setVolume(album::volume());
  if (album::volume() != VOL_OFF) onLevel = album::volume();
  show::reset();
}

/* B: the sound off, or back on at the level it had; the speaker shows which; saved at once (album::setVolume) */
static void toggleSound() {
  uint8_t v = album::volume();
  if (v != VOL_OFF) onLevel = v;
  v = v == VOL_OFF ? onLevel : (uint8_t)VOL_OFF;
  album::setVolume(v);
  sound::setVolume(v);
  show::speaker(v != VOL_OFF);
}

void run(bool wdogReset) {
  newBook();
  if (takeDrop()) newBook();

  /* A cell going in starts the chip: asleep until Left + A, as the games. On USB, or after a hang, at once. */
  if (!wdogReset && !hw::vbus()) power::sleepUntilWake();
  input::flush();
  show::wake();

  bool saved = false;  // the place shown is in the settings since the last press
  uint32_t presses = input::pressCount();
  for (;;) {
    input::poll();
    usblink::poll();  // the link's port on USB, off on the cell (usblink.h)
    if (usblink::wanted()) album::saveSelection();  // the page reads the settings: the place shown in them first
    if (usblink::wanted() && usblink::session()) {
      newBook();  // the page may have sent drawings, a choice, a volume, the place to show
      show::wake();
      saved = true;
      continue;
    }

    if (input::pressed(BTN_RIGHT)) {
      album::step(+1);
      show::slide(+1, false);
    } else if (input::pressed(BTN_LEFT)) {
      album::step(-1);
      show::slide(-1, false);
    } else if (input::pressed(BTN_DOWN)) {
      album::step(+1);
      show::slide(+1, true);
    } else if (input::pressed(BTN_UP)) {
      album::step(-1);
      show::slide(-1, true);
    } else if (input::pressed(BTN_A)) {
      show::animate();  // A never changes the picture
    } else if (input::pressed(BTN_B)) {
      toggleSound();    // nor does B
    }
    show::tick();

    if (input::pressCount() != presses) {
      presses = input::pressCount();
      saved = false;
    }
    if (millis() - input::lastActivity() < PIC_IDLE_MS) continue;
    if (!saved) {  // left alone: the place shown kept (on USB with no cell too), once
      album::saveSelection();
      saved = true;
    }
    if (hw::vbus()) continue;  // on USB it never sleeps
    show::bedtime();
    usblink::off();
    power::sleepUntilWake();  // returns after the wake gesture, or USB plugged in
    input::flush();
    input::markActivity();
    show::wake();
  }
}

}  // namespace pictures
