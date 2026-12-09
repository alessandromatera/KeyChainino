/*
 * ch592_flash.h — the games' area of the CH592's CodeFlash, as the
 * bootloader's writer (boot/uf2.cpp) meets it, for the host tests
 * (test_boot.cpp) and tools/drive_image.cpp.
 *
 * Cells with NOR rules (erase sets a 4 KB sector to all ones, program can
 * only clear bits) read through a scrambler, as the CH59x's CodeFlash is
 * read: each word reads as its cells XOR a key. So erased flash reads as a
 * 4-byte pattern (one per sector here), not 0xFF, and a word written as
 * 0xFFFFFFFF has bits written. Three CH59x write-ups describe the pattern
 * (one shows "a9 bd f9 f3" at 0x5000), and the first boards refused every
 * file while the writer still read erased flash as 0xFF (2026-11-24). The
 * real key is unknown; any key nonzero in every byte catches the same
 * mistakes.
 *
 * Writing a word whose cells aren't all erased is counted (overwrites): on
 * the chip its result is undefined, and the writer must never do it.
 */
#ifndef KC_TEST_CH592_FLASH_H
#define KC_TEST_CH592_FLASH_H

#include <stdint.h>
#include <string.h>

#include <vector>

#include "kcboot.h"
#include "uf2.h"

namespace ch592flash {

inline std::vector<uint8_t> cells(KCAPP_END, 0xFF), view(KCAPP_END);
inline int erases, programs, overwrites;
inline int failProgramAt = -1;  // this program (0 = the first) says done and writes nothing

inline uint8_t key(uint32_t a) {
  static const uint8_t PATTERN[4] = {0xA9, 0xBD, 0xF9, 0xF3};  // erased, read: one write-up's
  return (uint8_t)~PATTERN[(a + a / KCAPP_SECTOR) & 3];  // turned a byte each sector
}
inline void sync(uint32_t a, uint32_t n) {
  for (uint32_t i = a; i < a + n; i++) view[i] = cells[i] ^ key(i);
}

inline void reset() {
  std::fill(cells.begin(), cells.end(), 0xFF);
  sync(0, KCAPP_END);
  erases = programs = overwrites = 0;
  failProgramAt = -1;
}

/* Bytes put in as a flasher would have written them (erase, then program
   once): a test's starting state. */
inline void put(uint32_t a, const uint8_t* d, uint32_t n) {
  for (uint32_t i = 0; i < n; i++) cells[a + i] = d[i] ^ key(a + i);
  sync(a, n);
}
inline void put32(uint32_t a, uint32_t v) {
  uint8_t b[4] = {(uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24)};
  put(a, b, 4);
}

/* Is the word at a still erased (never written since its sector's erase)? */
inline bool erasedWord(uint32_t a) {
  return cells[a] == 0xFF && cells[a + 1] == 0xFF && cells[a + 2] == 0xFF && cells[a + 3] == 0xFF;
}

inline bool erase(uint32_t addr) {
  if (addr % KCAPP_SECTOR || addr < KCAPP_BASE || addr + KCAPP_SECTOR > KCAPP_END) return false;
  std::fill(cells.begin() + addr, cells.begin() + addr + KCAPP_SECTOR, 0xFF);
  sync(addr, KCAPP_SECTOR);
  erases++;
  return true;
}

inline bool program(uint32_t addr, const uint8_t* d, uint32_t len) {
  if (addr < KCAPP_BASE || addr + len > KCAPP_END || (addr & 3) || (len & 3) || len == 0 ||
      (addr & 0xFF) + len > KCAPP_PAGE)
    return false;
  if (failProgramAt >= 0 && programs == failProgramAt) {
    programs++;
    return true;  // says done, wrote nothing: the read-back must catch it
  }
  for (uint32_t w = addr; w < addr + len; w += 4)
    if (!erasedWord(w)) overwrites++;
  for (uint32_t i = 0; i < len; i++) cells[addr + i] &= d[i] ^ key(addr + i);
  sync(addr, len);
  programs++;
  return true;
}

inline const uint8_t* read(uint32_t addr) { return view.data() + addr; }

inline const uf2::Flash port = {erase, program, read};

}  // namespace ch592flash

#endif
