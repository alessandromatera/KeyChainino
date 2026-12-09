/*
 * usblink.h — the stock firmware's USB link to the page (2026-11-25): the
 * bootloader stays as it is, and the link can grow with any later upload.
 *
 * On USB the board is a serial port (src/usbcdc.cpp on our USB core; no
 * driver on Windows, macOS, Linux or ChromeOS) that a web page opens with Web
 * Serial (Chrome, Edge, Opera; not Firefox or Safari). A charger or a power
 * bank never talks to it, so nothing changes there. The rescues keep their
 * place: Down + USB still opens the drive and B + USB the ROM bootloader, both
 * decided at the plug-in before the port starts.
 *
 * The board answers from the menu (the carousels, the TOOLS card, the
 * settings): the first command brings up the connected picture (a screen,
 * a light blinking at each command) and the board stays there, serving the
 * page, until the page says BYE, the browser closes the port (DTR drops), the
 * cable comes out, or the owner presses B. Then the menu, as it was left. In a
 * game or a tool every command is answered "err busy" (leave the game, with
 * B + A, and try again): a round is never ended from the computer. A ring
 * (the alarm, a timer) rings over the connected picture as over a game.
 *
 * The protocol: lines of ASCII, each ended by LF (a CR alone ends one too; an
 * empty line is ignored), at most LINK_LINE_MAX characters. Each command gets
 * zero or more data lines, then one line starting "ok" or "err <why>". One
 * command at a time: the page waits for that line before the next. Numbers
 * are decimal unless named hex; hex is two digits a byte, either case.
 *
 *   INFO          ok fw=kcusb proto=3 ver=1.0 family=<8 hex> uid=<16 hex> image=<8 hex>
 *                 boot=<8 hex> saves=16384 items=16 item_max=116 clock=<0|1>
 *                 (family: the UF2 family of the board, board_id.h, as in
 *                 every image's header; image: the image header's sum, the image's fingerprint, or
 *                 "-" in a build without our bootloader; boot: the ROM
 *                 bootloader's fingerprint; clock: the clock is set)
 *   GAMES         one line a card, in the registry's order:
 *                   g <index> <save slot> <flags, 2 hex> <record> <NAME>
 *                 then "ok n=<cards>". Flags: engine.h's GF_* bits.
 *   SAVES         the whole save area (records, settings, the game state, the
 *                 items: save.h, save.cpp), raw: 256 lines
 *                   s <offset, 4 hex> <64 bytes, 128 hex>
 *                 then "ok n=16384". A backup; the page keeps it as a file.
 *   ERASE         the whole save area erased (a restore's first step): "ok",
 *                 or "err flash". From here the board starts again when the
 *                 session ends, whatever ends it, so it reads the saves anew.
 *   WRITE <offset hex> <hex>   up to 64 bytes into the save area, both offset
 *                 and length multiples of 4, onto erased flash only (ERASE
 *                 first): "ok", "err not_erased", "err argument", "err flash".
 *                 Erased flash reads as the word F3F9BDA9 (A9 BD F9 F3, hw.h's
 *                 HW_FLASH_ERASED), not FF: a backup's erased stretches read
 *                 so, and needn't be written (writing them is harmless).
 *   RESTART       "ok", then the port goes and the board starts again as at a
 *                 reset (the restore's last step); the page connects again.
 *   ITEM <id>     an item (save.h): "ok <hex>", "ok" when empty.
 *   ITEM <id> <hex>   stores one of the owner's items: 0..7 a DRAW picture
 *                 (72 bytes exactly), 8 the BADGE text (1..32 bytes of
 *                 0x20..0x7F); "ok", "err argument". The other slots are the
 *                 firmware's own (read-only here; SAVES/WRITE carry them).
 *   TIME          "ok t=<seconds since 2000-01-01 00:00, local time>", or
 *                 "ok t=-" when the clock isn't set.
 *   TIME <seconds>  sets the clock (as the CLOCK card does, learning the
 *                 trim: timers::setClock): the seconds start at 0 now; "ok".
 *   DRIVE         "ok", then the port goes and our bootloader's drive opens
 *                 (as Down + USB): the page has the owner save a .uf2 onto it.
 *                 "err no_drive" in a build without our bootloader.
 *   UPDATE <length hex> <sum hex> <family hex>   the firmware update over
 *                 the link (updater/updater.h; proto 2): a new image of the
 *                 games, as the drive takes it (the .uf2's payloads from
 *                 0x4000 in order, or the .bin's games), written without the
 *                 drive. <length> is what the page sends: from proto 3 it may
 *                 be longer than the header's length (the system), the stock
 *                 game files after it as the drive's .uf2 carries them; <sum>
 *                 is the header's (the system's). Proto 2 boards refuse a
 *                 longer stream ("err header"). Checked first, nothing touched: the family is this
 *                 board's ("err family"), the length a
 *                 multiple of 256 that fits the games' area ("err
 *                 argument"), nothing sent after the line, the updater
 *                 whole ("err updater"). Then "ok", and the page sends the
 *                 image's <length> bytes, raw (not hex), at once: the board
 *                 holds each USB packet back until the flash has it. Then one
 *                 line: "ok" (written, checked, committed), "err header" (the
 *                 image's header isn't the one announced, or not this
 *                 board's: nothing was written), "err flash", "err sum" or
 *                 "err timeout" (no byte for 3 s; 5 s before the first); then
 *                 the port goes and the board starts again: the new games
 *                 after "ok", the old ones after "err header" or a stop
 *                 before the first 512 bytes, otherwise the bootloader's
 *                 drive (no commit), where the owner drops the .uf2. The
 *                 page connects again and reads INFO's image. Cable out,
 *                 port closed or a bus reset on the way: the same, with no
 *                 answer. The bootloader and the saves are never touched.
 *                 "err no_drive" in a build without our bootloader.
 *   LIB           (KC_API=1 builds: the KC API, kcapi.h; INFO then ends
 *                 " api=<version>") the library's game files (kcabi.h:
 *                 KC_LIB_BASE..KC_LIB_END), in the flash's order, one line
 *                 each:  l <address hex> <length hex> <kind> <record> <NAME>
 *                 (kind: 0 a GAME, 1 a TOOL, 2 a GAME_FOR_TWO), then
 *                 "ok n=<games> base=<hex> end=<hex> align=<hex>". A game's
 *                 space runs from its address to the next align boundary
 *                 after its length; the rest of the library is free.
 *   LIB ERASE <address hex> <length hex>   the library's 256-byte pages from
 *                 that address (a multiple of 256) as far as length needs,
 *                 erased: "ok", "err argument" (0, or outside the library),
 *                 "err used" (it meets a game's space: LIB REMOVE it first),
 *                 "err flash". From here the board starts again when the
 *                 session ends, so the menu finds what changed.
 *   LIB WRITE <address hex> <hex>   up to 64 bytes of a game file, address
 *                 and length multiples of 4, onto erased flash (LIB ERASE
 *                 first), read back: "ok", "err argument", "err used",
 *                 "err flash". The installer puts a game on an align
 *                 boundary in free space with its fix-ups applied for that
 *                 address (kcabi.h), and writes its first 64 bytes (the
 *                 header's magic) last: until then it is no game, so a cut
 *                 install leaves none; then RESTART. A new version of an
 *                 installed game (the same name) goes in after LIB REMOVE
 *                 KEEP of the old one. tools/kc_link.py --game, KC Studio (https://studio.keychainino.com/).
 *   LIB REMOVE <address hex> [KEEP]   the game file at that address taken
 *                 out: its header's page erased first (from there on it is
 *                 no game), then the rest of its pages; with it its record
 *                 and save, unless KEEP (a new version of it is going in).
 *                 "ok", "err argument" (no game file there), "err flash".
 *   BYE           "ok": back to the menu.
 *   anything else "err command"; a line too long "err length"; in a game or
 *                 a tool "err busy".
 *
 * RAM: the port's two 8- and 64-byte buffers and a few flags (usbcdc.h)
 * always, about 100 bytes; the line, the reply's packets and the parse only
 * during a session, in the game pool (no game runs then; the next card
 * starts from zeros, as after another card).
 */
#ifndef KC_USBLINK_H
#define KC_USBLINK_H

#include <stdint.h>

#ifndef KC_USB_LINK
#define KC_USB_LINK 0
#endif

#define LINK_PROTO 3       // the command set above (2: UPDATE, 2026-11-25; 3: UPDATE takes the whole image, 2026-11-26; LIB comes with api=)
#define LINK_LINE_MAX 255  // a command line's characters, its end not counted
#define LINK_SAVES_LINE 64 // bytes of a SAVES line, and the most a WRITE takes

namespace usblink {

#if KC_USB_LINK
/* After input::poll() in the main loop, a round's loop and the two-player
   game's (not in input::poll() itself: it runs from RAM, and RAM is the
   stack's): the port up on USB and down without it; in a round, each
   command answered "err busy". Elsewhere (a ring, an animation) whatever the
   computer sends waits, held off by the chip, until one of those loops
   comes round. Cheap when nothing came. */
void poll();
bool up();  // the port is started

/* The port down, before the board sleeps (B held switches it off on USB
   too): the computer sees it unplugged. The first poll() after the wake
   starts it again. */
void off();

/* A command is waiting and the board isn't in a round: the main loop runs
   session() (main.cpp). */
bool wanted();

/* The waiting commands answered; the first one the page's (a command, not
   a stray line: those get "err command" and no session) brings up the
   connected picture, and the board serves until the session ends (above).
   True if it was a session: the caller brings the menu back. */
bool session();

/* In a round (engine::runGame sets it): commands are answered "err busy". */
void setPlaying(bool on);

#ifdef KC_HOST
extern bool hostOn;  // the host tests' switch: off, poll() does nothing (the test builds' tests own the port)
void hostReset();
#endif
#else
inline bool up() { return false; }
inline void poll() {}
inline void off() {}
inline bool wanted() { return false; }
inline bool session() { return false; }
inline void setPlaying(bool) {}
#endif

}  // namespace usblink

#endif
