/*
 * uf2.cpp — the drive's writer (see uf2.h). In the bootloader it runs from
 * RAM with the rest of the drive (DRIVE, ram.h).
 */
#include "uf2.h"

#include <string.h>

#include "kcboot.h"
#include "ram.h"
#if KC_UPDATER
#include "leds.h"
#endif

namespace uf2 {

namespace {

constexpr uint32_t MAGIC0 = 0x0A324655u, MAGIC1 = 0x9E5D5157u, MAGIC_END = 0x0AB16F30u;
constexpr uint32_t FLAG_NOT_MAIN_FLASH = 0x00000001u, FLAG_FAMILY = 0x00002000u;

constexpr uint32_t PAGES = (KCAPP_END - KCAPP_BASE) / KCAPP_PAGE;      // 1728
constexpr uint32_t SECTORS = (KCAPP_END - KCAPP_BASE) / KCAPP_SECTOR;  // 108
constexpr uint32_t PAGES_PER_SECTOR = KCAPP_SECTOR / KCAPP_PAGE;
constexpr uint32_t HEADER_PAGE = (KCAPP_HEADER - KCAPP_BASE) / KCAPP_PAGE;
constexpr uint32_t COMMIT_IN_PAGE = (KCAPP_HEADER % KCAPP_PAGE) + 5 * 4;  // the commit word's byte in its page

const Flash* flash;
uint32_t ourFamily;
State st;
Why whyNot;
uint32_t blocks;  // the file's block count
uint32_t count;   // pages written in this transfer
uint32_t lastBlockMs;
uint32_t foreign;
uint8_t written[(PAGES + 7) / 8];
uint8_t erased[(SECTORS + 7) / 8];
uint8_t page[KCAPP_PAGE];  // the block's payload as it goes into flash
Fail failed;

DRIVE inline uint32_t le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
DRIVE inline bool bit(const uint8_t* m, uint32_t i) { return (m[i >> 3] >> (i & 7)) & 1; }
DRIVE inline void setBit(uint8_t* m, uint32_t i) { m[i >> 3] |= (uint8_t)(1u << (i & 7)); }

DRIVE void refuse(Why w) {
  st = REFUSED;
  whyNot = w;
}

DRIVE bool flashFault(uint32_t addr, uint32_t got, uint32_t want) {
  failed = {addr, got, want};
  return false;
}

DRIVE bool eraseSector(uint32_t s) {
  if (bit(erased, s)) return true;
  if (!flash->erase(KCAPP_BASE + s * KCAPP_SECTOR)) return flashFault(KCAPP_BASE + s * KCAPP_SECTOR, 0, 0);
  setBit(erased, s);
  return true;
}

/* A new transfer: nothing written yet, and the header's sector erased
   straight away, so the old games stop counting before any of the new
   file is in. */
DRIVE bool start(uint32_t nBlocks) {
  memset(written, 0, sizeof(written));
  memset(erased, 0, sizeof(erased));
  blocks = nBlocks;
  count = 0;
  st = WRITING;
  whyNot = WHY_NONE;
  return eraseSector(HEADER_PAGE / PAGES_PER_SECTOR);
}

/* The page as it must be in flash: the block's bytes (on the header page
   the commit word is left out when writing and comparing; the drive writes
   it last, itself). */
DRIVE void prepare(const uint8_t* payload) { ramCopy(page, payload, KCAPP_PAGE); }

/* The page in flash against `page`, word by word (the header page's commit
   word left out: it stays erased until finish()). The first word that
   differs, or -1. */
DRIVE int firstDiff(uint32_t p) {
  const uint8_t* f = flash->read(KCAPP_BASE + p * KCAPP_PAGE);
  for (uint32_t i = 0; i < KCAPP_PAGE; i += 4) {
#if KC_UPDATER
    if ((i & 63) == 0) leds::service();  // the updater's scan is polled: a page read back takes ~180 us
#endif
    if (!(p == HEADER_PAGE && i == COMMIT_IN_PAGE) && le32(f + i) != le32(page + i)) return (int)i;
  }
  return -1;
}
DRIVE bool sameAsFlash(uint32_t p) { return firstDiff(p) < 0; }

/* The page written and read back; the header page in two parts around its
   commit word, which is never written here. */
DRIVE bool programPage(uint32_t p) {
  const uint32_t addr = KCAPP_BASE + p * KCAPP_PAGE;
  bool ok = p != HEADER_PAGE ? flash->program(addr, page, KCAPP_PAGE)
                             : flash->program(addr, page, COMMIT_IN_PAGE) &&
                                   flash->program(addr + COMMIT_IN_PAGE + 4, page + COMMIT_IN_PAGE + 4,
                                                  KCAPP_PAGE - COMMIT_IN_PAGE - 4);
  if (!ok) return flashFault(addr, 0, 0);
  const int i = firstDiff(p);
  if (i >= 0) return flashFault(addr + i, le32(flash->read(addr + i)), le32(page + i));
  return true;
}

/* Every page is in: the header, then the sum and the end word, then the
   commit. */
DRIVE void finish() {
  KcAppHeader h;
  memcpy(&h, flash->read(KCAPP_HEADER), sizeof(h));
  if (!kcHeaderFits(h, ourFamily)) return refuse(WHY_HEADER);
  const uint32_t* image = (const uint32_t*)flash->read(KCAPP_BASE);
  if (kcImageSum(image, h.length / 4) != h.sum) return refuse(WHY_SUM);
  if (le32(flash->read(kcEndWordAt(h))) != ~h.sum) return refuse(WHY_SUM);  // a file made without it
  uint32_t commit = ~h.sum;
  uint8_t w[4] = {(uint8_t)commit, (uint8_t)(commit >> 8), (uint8_t)(commit >> 16), (uint8_t)(commit >> 24)};
  const uint32_t at = KCAPP_HEADER + 5 * 4;
  if (!flash->program(at, w, 4)) {
    flashFault(at, 0, 0);
    return refuse(WHY_FLASH);
  }
  if (le32(flash->read(at)) != commit) {
    flashFault(at, le32(flash->read(at)), commit);
    return refuse(WHY_FLASH);
  }
  st = DONE;
}

}  // namespace

DRIVE void begin(const Flash* f, uint32_t family) {
  flash = f;
  ourFamily = family;
  st = IDLE;
  whyNot = WHY_NONE;
  blocks = count = 0;
  foreign = 0;
  lastBlockMs = 0;
  failed = {0, 0, 0};
}

DRIVE void write(uint32_t lba, const uint8_t* s, uint32_t nowMs) {
  (void)lba;  // where the computer put it doesn't matter: the block says where it goes
  if (le32(s) != MAGIC0 || le32(s + 4) != MAGIC1 || le32(s + 508) != MAGIC_END) return;
  lastBlockMs = nowMs;
  const uint32_t flags = le32(s + 8), addr = le32(s + 12), size = le32(s + 16);
  const uint32_t nBlocks = le32(s + 24), family = le32(s + 28);
  if (!(flags & FLAG_FAMILY) || family != ourFamily) {
    foreign++;
    return;
  }
  if (flags & FLAG_NOT_MAIN_FLASH) return;  // a block for something else (UF2's "not main flash")
  if (st == DONE || st == REFUSED) return;  // restarting; or the rest of a refused file

  if (size != KCAPP_PAGE || (addr % KCAPP_PAGE)) return refuse(WHY_BLOCK);
  if (addr < KCAPP_BASE || addr >= KCAPP_END) return refuse(WHY_ADDRESS);
  if (nBlocks == 0 || nBlocks > PAGES) return refuse(WHY_COUNT);

  const uint32_t p = (addr - KCAPP_BASE) / KCAPP_PAGE;
  prepare(s + 32);
  if (st == IDLE || nBlocks != blocks) {
    if (!start(nBlocks)) return refuse(WHY_FLASH);
  } else if (bit(written, p)) {
    if (sameAsFlash(p)) return;  // the same file again
    if (!start(nBlocks)) return refuse(WHY_FLASH);  // another file with as many blocks
  }

  if (!eraseSector(p / PAGES_PER_SECTOR) || !programPage(p)) return refuse(WHY_FLASH);
  setBit(written, p);
  if (++count == blocks) finish();
}

DRIVE void tick(uint32_t nowMs) {
  if (st == REFUSED && nowMs - lastBlockMs >= UF2_QUIET_MS) {
    st = IDLE;
    blocks = count = 0;
  }
}

DRIVE State state() { return st; }
DRIVE Why why() { return whyNot; }
DRIVE Fail fail() { return failed; }
DRIVE uint32_t done() { return count; }
DRIVE uint32_t total() { return blocks; }

DRIVE uint32_t takeForeign() {
  uint32_t n = foreign;
  foreign = 0;
  return n;
}

DRIVE bool committed(const Flash* f, uint32_t family) {
  KcAppHeader h;
  memcpy(&h, f->read(KCAPP_HEADER), sizeof(h));
  return kcHeaderFits(h, family) && kcCommitted(h, le32(f->read(kcEndWordAt(h))), family);
}

}  // namespace uf2
