/*
 * uf2.h — the drive's writer: every sector the computer writes comes here;
 * the UF2 blocks for this board's games are written to flash, everything
 * else (the file system's own sectors, other files) is ignored. Portable:
 * the flash is reached through uf2::Flash, so the host tests run it on a
 * flash of their own (test/test_boot.cpp).
 *
 * A UF2 block is one 512-byte sector: a header, 256 bytes for an address,
 * and a closing magic (github.com/microsoft/uf2). A block is taken when:
 *   - both magics and the family flag are there, and the family is ours
 *     (another board's file: foreign(), nothing written);
 *   - it carries 256 bytes for a 256-byte aligned address inside the games'
 *     area, 0x4000-0x6FFFF. Any block of ours outside it (an image built for
 *     address 0, or one with the bootloader in it) refuses the whole file
 *     before anything of it is written past that point.
 *
 * A transfer starts with the first block taken: the header's 4 KB sector is
 * erased at once, so the old games no longer count, whatever happens next.
 * Each sector is erased the first time a block lands in it; each page is
 * written once and read back. The header page goes in around its commit
 * word, which is left erased (not written as 0xFF: on the CH592 that would
 * write bits, see Flash). When as many pages as the file has blocks are in,
 * the header, the sum over the image and its end word are checked, and only
 * then is the commit word written: the image is complete (kcboot.h).
 *
 * Blocks may come in any order (macOS and Windows don't always write a file
 * front to back) and more than once (a copy repeated): a page already
 * written with the same bytes is skipped. A page already written with other
 * bytes, or a block count that differs, means another file: the transfer
 * starts again. After a refused file, blocks are ignored until UF2 blocks
 * have stopped coming for QUIET_MS (the rest of that file), then the drive
 * waits for a new one.
 */
#ifndef KC_BOOT_UF2_H
#define KC_BOOT_UF2_H

#include <stdint.h>

namespace uf2 {

/* The flash below. Addresses are absolute; erase is one 4 KB sector,
   program writes len bytes (a multiple of 4, inside one 256-byte page) onto
   erased flash, each word once between erases; read maps the flash.
   Erased flash needn't read as 0xFF, and here it doesn't: the CH592's
   CodeFlash reads through a scrambler, so an erased word reads as a 4-byte
   pattern, and a word written as 0xFFFFFFFF has bits written (found on the
   first boards, 2026-11-24). So nothing here reads erased flash for a value,
   and no word is written twice. */
struct Flash {
  bool (*erase)(uint32_t addr);
  bool (*program)(uint32_t addr, const uint8_t* data, uint32_t len);
  const uint8_t* (*read)(uint32_t addr);
};

enum State : uint8_t {
  IDLE,     // waiting for a file
  WRITING,  // a file is coming in
  DONE,     // complete, checked and committed: restart into it
  REFUSED,  // the file was refused, or didn't check out: the cross
};

/* Why a transfer ended REFUSED (for the tests and the notes). */
enum Why : uint8_t {
  WHY_NONE,
  WHY_ADDRESS,   // a block of ours outside the games' area
  WHY_BLOCK,     // a block of ours with a payload other than 256 aligned bytes
  WHY_COUNT,     // more blocks than the games' area holds
  WHY_FLASH,     // an erase or a page didn't read back
  WHY_HEADER,    // complete, but no header for this board at 0x4100
  WHY_SUM,       // complete, but the sum over it is wrong (or its end word: an older build's file)
};

#define UF2_QUIET_MS 1500

void begin(const Flash* f, uint32_t family);

/* Every sector the computer writes, with the time in ms. */
void write(uint32_t lba, const uint8_t* sector, uint32_t nowMs);

/* Called often: ends a refusal once the blocks have stopped. */
void tick(uint32_t nowMs);

State state();
Why why();
/* For WHY_FLASH: the address that failed, and the word read there against
   the word wanted (both 0 when the erase itself failed). The drive's
   INFO_UF2.TXT shows it. */
struct Fail {
  uint32_t addr, got, want;
};
Fail fail();
/* Pages in so far, out of the file's blocks (0 of 0 when idle). */
uint32_t done();
uint32_t total();
/* UF2 blocks for another board seen since the last call (the cross, when
   nothing of ours came). */
uint32_t takeForeign();

/* Is the image at KCAPP_BASE complete and committed for this family (its
   commit and its end word, kcboot.h)? Reads only. */
bool committed(const Flash* f, uint32_t family);

}  // namespace uf2

#endif
