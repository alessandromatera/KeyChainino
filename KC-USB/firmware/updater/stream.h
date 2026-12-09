/*
 * stream.h — the updater's writer: the image as it comes from the page, a
 * plain stream of bytes from 0x4000 (the .bin's games, the .uf2's payloads
 * in order), into flash through the bootloader's own drive writer
 * (boot/uf2.cpp), each 256-byte page handed to it as the UF2 block the drive
 * would have got. So the order is the drive's, proven on the boards: the
 * header's 4 KB sector erased at the first page (the old games stop counting
 * there), each sector erased once, each page written once and read back,
 * the header page around its commit word, then the sum over the whole image
 * and its end word checked, and only then the commit word written.
 *
 * Before any of that, the first two pages are held: the header is in the
 * second (0x4100), and it must be the one UPDATE announced (its length and
 * sum) for this board (its family, at 0x4000). A different file is refused
 * with nothing erased: the old games still start.
 *
 * Portable (the flash is a uf2::Flash): the host tests run it on the
 * CodeFlash model (test/test_updater.cpp).
 */
#ifndef KC_UPDATER_STREAM_H
#define KC_UPDATER_STREAM_H

#include <stdint.h>

#include "uf2.h"

namespace updstream {

enum Result : uint8_t {
  GOING,       // pages still to come
  DONE,        // written, checked, committed
  ERR_HEADER,  // not the image announced, or not for this board: nothing written
  ERR_FLASH,   // a page or an erase didn't read back
  ERR_SUM,     // all in, but the sum over it (or its end word) is wrong: not committed
};

/* A new stream: length bytes (a multiple of 256), the header's sum, the board's family. */
void begin(const uf2::Flash* f, uint32_t length, uint32_t sum, uint32_t family);

/* The next n bytes of the image; any past the length are ignored. */
void take(const uint8_t* p, uint32_t n, uint32_t nowMs);

Result result();
uint32_t received();  // bytes taken so far (at most the length)
bool complete();      // all of them
/* For the picture: pages written, of all of them. */
uint32_t pagesDone();
uint32_t pagesTotal();

}  // namespace updstream

#endif
