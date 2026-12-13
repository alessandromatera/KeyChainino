/*
 * pictures/pictures.h — the Pictures firmware: a picture book for small children,
 * the KeyChainino 144's Pictures brought to the KC-USB. Not the stock image: `make PICTURES=1`, behind our
 * bootloader like the games, so the Kids drawing board puts it on over the USB link (UPDATE) after asking a
 * grown-up, and KC Studio's Firmware tab (or the drive) brings the games back.
 * No menu, no games, no radio, no KC API.
 *
 * On the board:
 *   - Right / Down: the next picture, Left / Up: the one before (it slides in from that side, with a springy
 *     overshoot and a motion smear), and plays its show and its tune. A and B never change the picture: A makes
 *     it come alive again (a built-in plays its own show, a child's drawing the next trick: hop, jelly, sparkle,
 *     wave, flip, beat, burst, spin); B turns the sound off, or back on at the level it had (LOW after a start
 *     with it off), and shows a speaker for a moment (waves: on, with a chirp; an X: off), written into the
 *     settings at once, as the games keep their sound setting. Any press cuts a show short at once.
 *   - The book: the child's drawings first, the newest first, then the built-ins chosen for this board (all 68
 *     are in flash; a fresh board shows smile, heart, star, dog, car: art/pictures.mjs ON_DEVICE_AT_START).
 *   - Text cards (messages typed on the drawing board, among the drawings): the words scroll across the board,
 *     round and round, non-stop, while the card is shown (marquee.h); A starts them again from the start.
 *   - On the cell: 30 s without a press, the picture sinks away to a falling tune and the board sleeps; Left + A
 *     held 0.3 s wakes it (as the games), and the picture it showed rises back. A cell going in starts the chip
 *     asleep, waiting for that. On USB it never sleeps.
 *   - The rescues are the games': Down + USB opens our drive, B + USB the WCH ROM bootloader.
 *
 * The USB link (src/usblink.h) is the stock firmware's, with these differences: INFO says fw=pictures (and
 * pics=<PIC_FORMAT>), GAMES lists none, and ITEM writes the Pictures items below (and none of the stock's);
 * `ITEM <id> -` empties a drawings item (a book with fewer drawings: no hex after the id reads it). The
 * session's picture shows meanwhile; when it ends the book comes back at its selected picture (the page sets
 * it to the drawing it just sent).
 *
 * What it keeps, in the save area's items (save.h; the stock firmware leaves 11..15 alone, so the drawings and
 * the choice outlive a trip to the games and back, and the games' records outlive Pictures):
 *   ITEM 11  the settings, PIC_SETTINGS_BYTES = 40: the format (PIC_FORMAT), the selected picture (a place in the
 *            book: 0 the first), the volume (sound.h VOL_OFF, VOL_LOW, VOL_HIGH), 0, the choice of built-ins (32
 *            bytes: bit (uid & 7) of byte uid / 8, the uids of art/uids.json, the 144's), then the id of the
 *            last drop taken (uint32, lowest byte first; below). Empty or unreadable: format 1, selected 0, LOW,
 *            the default choice, 0.
 *   ITEM 12..15  the drawings, in the book's order (the newest first), 0..PIC_DRAWS_PER_ITEM of
 *            PIC_DRAW_BYTES = 18 each: the 144 pixels row by row from the top left, pixel i = y * 12 + x in bit
 *            (i & 7) of byte i / 8. Items 12, 13, 14, 15 read one after another: PIC_DRAWS_MAX = 24 drawings.
 *            Text cards: an item holding one has a byte more after its records, the cards' mask: bit k set =
 *            its record k is a card, whose 18 bytes are its characters (0x20..0x7F, 0x7F a heart; the first not
 *            a space, then up to PIC_TEXT_MAX), 0 after them. So an item is n * 18 bytes (drawings only, as
 *            before the cards) or n * 18 + 1 (the mask not 0, no bit past the n records).
 *
 * The drop (for a browser with no Web Serial: the drawing board downloads a .uf2 of Pictures with the
 * drawings inside, for the drive): 512 bytes at PIC_DROP_ADDR (the library's start: Pictures has no library),
 * PicDrop below, its sum FNV-1a 32 over the bytes before it. (texts came with the text cards, out of what was pad,
 * 0 in every earlier drop: no cards.) At start, a whole drop whose id isn't the one in
 * the settings becomes the drawings, the choice (when its flags say so) and the volume, the first picture
 * selected, and its id goes into the settings: it is taken once, and the page's later sends over the link
 * stand. tools/pictures_drop.py writes one into a .uf2.
 */
#ifndef KC_PICTURES_H
#define KC_PICTURES_H

#include <stdint.h>

#define PIC_FORMAT 1
#define ITEM_PIC_SETTINGS 11
#define ITEM_PIC_DRAWS 12  // 12..15
#define PIC_DRAW_ITEMS 4
#define PIC_DRAW_BYTES 18
#define PIC_DRAWS_PER_ITEM 6
#define PIC_DRAWS_MAX (PIC_DRAW_ITEMS * PIC_DRAWS_PER_ITEM)
#define PIC_SETTINGS_BYTES 40
#define PIC_TEXT_MAX PIC_DRAW_BYTES  // a text card's characters: one record's bytes
#define PIC_IDLE_MS 30000u  // on the cell: no press this long, and the board sleeps

struct PicSettings {
  uint8_t format;
  uint8_t selected;
  uint8_t volume;
  uint8_t zero;
  uint8_t choice[32];
  uint8_t dropId[4];  // lowest byte first (bytes, so the struct has no padding)
};
static_assert(sizeof(PicSettings) == PIC_SETTINGS_BYTES, "ITEM 11's layout");

#define PIC_DROP_ADDR 0x20000u
#define PIC_DROP_MAGIC 0x4450434Bu  // "KCPD"
#define PIC_DROP_CHOICE 0x01        // flags: the choice is in it
struct PicDrop {
  uint32_t magic;
  uint8_t format;   // PIC_FORMAT
  uint8_t count;    // drawings, 0..PIC_DRAWS_MAX
  uint8_t volume;   // VOL_OFF, VOL_LOW, VOL_HIGH
  uint8_t flags;    // PIC_DROP_CHOICE
  uint32_t id;      // not 0: the page makes a new one for every download
  uint8_t choice[32];
  uint8_t draws[PIC_DRAWS_MAX * PIC_DRAW_BYTES];  // the book's order, the newest first
  uint8_t texts[4];  // bit i (byte i / 8, bit i & 7) = draws' record i is a text card (ITEM 12..15's mask)
  uint8_t pad[28];
  uint32_t sum;     // FNV-1a 32 over everything before it
};
static_assert(sizeof(PicDrop) == 512, "two of the drive's pages");

namespace pictures {

/* The firmware, from main() once the engine is up: never returns. wdogReset: the watchdog restarted the chip
   (then it shows the book at once, as on USB). */
[[noreturn]] void run(bool wdogReset);

/* The link's ITEM <id> <hex>: may these n bytes go into item id? (The Pictures items only, each checked.) */
bool itemOk(uint32_t id, const uint8_t* b, int16_t n);

/* FNV-1a 32, the drop's sum. */
uint32_t fnv1a(const uint8_t* b, uint32_t n);

}  // namespace pictures

#endif
