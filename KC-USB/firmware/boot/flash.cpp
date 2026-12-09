/*
 * flash.cpp — erase and program the games' area of the CodeFlash.
 *
 * The commands are the games' own (src/flashctl.cpp: from RAM, interrupts off meanwhile and put back
 * after, the code area opened); here: the window (only 0x4000-0x6FFFF), the erase's check, and the
 * words staged in RAM. The matrix's scan carries on while the flash works: the chain's waits call
 * leds::service() (RAM too), which takes the line the scan's timer is due for.
 *
 * Erase: the 4 KB sector command (0x20). Erased CodeFlash can't be read
 * back as blank: its reads go through a scrambler, so an erased word reads
 * as a 4-byte pattern, not 0xFFFFFFFF (three CH59x write-ups agree; the
 * first version here checked for 0xFF and refused every file on the
 * first boards, 2026-11-24). What shows an erase ran is the flash busy after it:
 * 6-30 ms a sector (datasheet), where an ignored command reads idle at
 * once. So a sector erase that never read busy is done again 256 bytes at a
 * time (0x81, the page erase the DataFlash writes use, proven on a board).
 * Only a flash still busy after a second fails here: whether the pages then
 * hold what was written is what counts, and uf2.cpp reads each one back.
 * The figures of the last erase go to INFO_UF2.TXT (lastErase).
 */
#include "flash.h"

#include "flashctl.h"
#include "kcboot.h"
#include "ram.h"

namespace bootflash {

namespace {

inline bool inGames(uint32_t addr, uint32_t len) {
  return addr >= KCAPP_BASE && addr < KCAPP_END && len <= KCAPP_END - addr;
}

bool erase(uint32_t addr) {
  if ((addr % KCAPP_SECTOR) || !inGames(addr, KCAPP_SECTOR)) return false;
  EraseStats e = {0, -1, 0, -1};
  e.sectorBusy = flashctl::erase(addr, flashctl::SECTOR_ERASE, &e.status);
  bool ok = e.sectorBusy >= 0;
  if (e.sectorBusy == 0) {  // never read busy: maybe not done, so page by page
    for (uint32_t a = addr; a < addr + KCAPP_SECTOR && ok; a += KCAPP_PAGE) {
      const int32_t busy = flashctl::erase(a, flashctl::PAGE_ERASE);
      ok = busy >= 0;
      e.pages++;
      if (e.pageBusy < 0 || busy < e.pageBusy) e.pageBusy = busy;
    }
  }
  lastErase = e;
  return ok;
}

/* Words from a RAM copy, so the program loop reads nothing in flash. */
uint32_t staged[KCAPP_PAGE / 4];

bool program(uint32_t addr, const uint8_t* data, uint32_t len) {
  if ((addr & 3) || (len & 3) || len == 0 || len > KCAPP_PAGE || (addr & 0xFF) + len > KCAPP_PAGE) return false;
  if (!inGames(addr, len)) return false;
  ramCopy(staged, data, len);
  return flashctl::program(addr, staged, len / 4);
}

const uint8_t* read(uint32_t addr) { return (const uint8_t*)addr; }

}  // namespace

const uf2::Flash port = {erase, program, read};
EraseStats lastErase;

}  // namespace bootflash
