/*
 * kcboot.h — what our bootloader (boot/) and the games agree on (started
 * 2026-11-24). The bootloader can't be replaced by an upload, so once
 * boards ship every number here is frozen: games built later must keep them.
 *
 * The flash:
 *   0x00000-0x03FFF  the bootloader (16 KB). The ROM bootloader starts it at
 *                    every reset; it starts the games, or opens the drive.
 *   0x04000-0x6FFFF  the games (432 KB), linked at 0x4000 (make BOOT=1).
 *   0x70000-0x77FFF  DataFlash: the saves. No upload touches it.
 *
 * The games carry a header at KCAPP_HEADER (base + 0x100, right after the
 * vector table; the linker script puts it there). An image counts only when
 * its header is complete and committed:
 *   magic    KCAPP_MAGIC
 *   family   the UF2 family of the board it is built for (board_id.h)
 *   base     KCAPP_BASE: where it is linked (a build for address 0 has no
 *            header, so it never counts)
 *   length   bytes from base, a multiple of 256 (the image padded with 0xFF)
 *   sum      kcImageSum() over those bytes
 *   commit   ~sum once the whole image is in flash and checks out; 0xFFFFFFFF
 *            (erased) in a .bin or .uf2. The drive writes it after an upload
 *            has been checked; tools/kc_image.py writes it into the one image
 *            the ROM path flashes (bootloader + games, from address 0).
 * And the image's last word (base + length - 4), the end word, is ~sum too,
 * in every image (.bin and .uf2: the linker leaves room for it, section
 * .kc_end, and kc_image.py fills it in). The sum leaves it out, as it leaves
 * out its own word and the commit.
 * So the bootloader's start-up only reads: a half-written upload is never
 * started. Through the drive it has no commit (its header page is erased
 * first, the commit goes in last). Through the ROM path (B + USB, our flasher or
 * WCH's tools) the image goes in from address 0 in order with its commit
 * already in, about 16.6 KB in: cut after that, it has no end word yet
 *.
 */
#ifndef KC_KCBOOT_H
#define KC_KCBOOT_H

#include <stdint.h>

/* The fingerprint of WCH's ROM bootloader that the B + USB jump (src/kcrom.h)
   is written for: version 2.30, as on the chips the boards are built with,
   measured 2026-11-24. The games (src/hw_ch592.cpp) and the
   bootloader (boot/rom.cpp) both check it; 0 would let every one through. */
#define KC_ROM_BOOT_SUM 0xC493D19Au

/* 1 in a build of the games linked behind the bootloader (make BOOT=1): the
   header goes in (app_header.cpp) and Down + USB opens the drive
   (power.cpp, hw::enterDrive()). 0: the games from address 0, as before. */
#ifndef KC_BOOT
#define KC_BOOT 0
#endif

#define KCBOOT_BASE 0x00000u
#define KCBOOT_SIZE 0x04000u
#define KCAPP_BASE 0x04000u
#define KCAPP_END 0x70000u  // the end of the CodeFlash (448 KB)
#define KCAPP_HEADER (KCAPP_BASE + 0x100u)
#define KCAPP_PAGE 256u      // a UF2 block's payload, and the flash's program page
#define KCAPP_SECTOR 4096u   // the erase the drive uses
#define KCAPP_MAGIC 0x3150414Bu  // "KAP1"

/* The UF2 family of the board a build is for, KC_FAMILY, is in board_id.h:
   a file for another board is refused (its matrix pins differ). */

/* R8_GLOB_RESET_KEEP (a register a software or watchdog reset leaves alone;
   only power-on and a wake from shutdown clear it, datasheet 4.1): the games
   write this before a software reset to have the bootloader open the drive
   (Down + USB with the cell in, when a plug-in resets nothing). */
#define KCBOOT_KEEP_DRIVE 0xD5u

struct KcAppHeader {
  uint32_t magic, family, base, length, sum, commit, version, spare;
};

/* Word indexes, from base, of the two header words the sum leaves out (the
   third is the image's last word, the end word). */
#define KCAPP_SUM_WORD ((KCAPP_HEADER - KCAPP_BASE) / 4u + 4u)
#define KCAPP_COMMIT_WORD ((KCAPP_HEADER - KCAPP_BASE) / 4u + 5u)

/* The image's fingerprint: each 32-bit word times an odd weight (2i + 1),
   added up, starting from the length in words; the header's sum and commit
   words and the end word count as 0. Any other word changed changes it (the
   weight is odd, so invertible modulo 2^32), and so do two words swapped or
   an erased page. Not a defence against anyone, a check that what was
   written is the image. tools/kc_image.py has the same in Python. */
template <class P>
inline uint32_t kcImageSum(P words, uint32_t nWords) {
  uint32_t s = nWords;
  for (uint32_t i = 0; i < nWords; i++) {
    if (i == KCAPP_SUM_WORD || i == KCAPP_COMMIT_WORD || i + 1 == nWords) continue;
    s += (uint32_t)words[i] * (2u * i + 1u);
  }
  return s;
}

/* The header's own checks (the sum aside): written for this board, at this
   address, a length that fits. */
inline bool kcHeaderFits(const KcAppHeader& h, uint32_t family) {
  return h.magic == KCAPP_MAGIC && h.family == family && h.base == KCAPP_BASE &&
         h.length > KCAPP_HEADER - KCAPP_BASE + sizeof(KcAppHeader) && h.length <= KCAPP_END - KCAPP_BASE &&
         (h.length % KCAPP_PAGE) == 0;
}

/* Where the end word is (the header must fit first: then it lies past the
   header, inside the games' area). */
inline uint32_t kcEndWordAt(const KcAppHeader& h) { return KCAPP_BASE + h.length - 4u; }

/* The image counts: its header fits, the commit is written, and so is the
   end word (read from kcEndWordAt(h)). */
inline bool kcCommitted(const KcAppHeader& h, uint32_t endWord, uint32_t family) {
  return kcHeaderFits(h, family) && h.commit == ~h.sum && endWord == ~h.sum;
}

#endif
