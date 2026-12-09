/*
 * test_boot.cpp — our bootloader's portable parts (boot/): the
 * drive's writer (uf2), the disk the computer sees (ghostfat), mass storage
 * (msc) and the pictures (leds); and the games' hand-off to the drive,
 * Down + USB (power.cpp, KC_BOOT). The chip's parts (USB registers, flash
 * commands, the sleep) only run on a board.
 *
 * The flash here is the CH592's CodeFlash as the writer meets it
 * (ch592_flash.h): NOR cells read through a scrambler, so erased flash
 * doesn't read as 0xFF; programming a word twice is counted as a fault.
 */
#include "tests.h"

#include <algorithm>
#include <string>
#include <vector>

#include "board_id.h"
#include "ch592_flash.h"
#include "ghostfat.h"
#include "kcboot.h"
#include "leds.h"
#include "msc.h"
#include "uf2.h"

static const uint32_t OTHER_FAMILY = ~KC_FAMILY;  // another board's UF2 family

/* ---------------------------------------------------------------- *
 *  A flash                                                          *
 * ---------------------------------------------------------------- */

static std::vector<uint8_t>& fl = ch592flash::view;  // what reads see
static int& erases = ch592flash::erases;
static int& programs = ch592flash::programs;
static int& overwrites = ch592flash::overwrites;
static int& failProgramAt = ch592flash::failProgramAt;
static const uf2::Flash FLASH = ch592flash::port;
static void flReset() { ch592flash::reset(); }

/* ---------------------------------------------------------------- *
 *  Images and UF2 files, as tools/kc_image.py makes them           *
 * ---------------------------------------------------------------- */

static uint32_t rd32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }
static void wr32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}

static uint32_t sumOf(const std::vector<uint8_t>& img) {
  std::vector<uint32_t> w(img.size() / 4);
  memcpy(w.data(), img.data(), img.size());
  return kcImageSum(w.data(), (uint32_t)w.size());
}

/* A sealed image of `pages` pages, its bytes from `seed`, for `family`. */
static std::vector<uint8_t> image(uint32_t pages, uint32_t seed, uint32_t family = KC_FAMILY) {
  std::vector<uint8_t> img(pages * KCAPP_PAGE);
  uint32_t x = seed * 2654435761u + 1;
  for (auto& b : img) {
    x = x * 1103515245u + 12345u;
    b = (uint8_t)(x >> 16);
  }
  uint8_t* h = img.data() + (KCAPP_HEADER - KCAPP_BASE);
  wr32(h, KCAPP_MAGIC);
  wr32(h + 4, family);
  wr32(h + 8, KCAPP_BASE);
  wr32(h + 12, (uint32_t)img.size());
  wr32(h + 16, 0);
  wr32(h + 20, 0xFFFFFFFF);
  wr32(h + 16, sumOf(img));
  wr32(img.data() + img.size() - 4, ~sumOf(img));  // the end word
  return img;
}

static const uint32_t COMMIT_AT = KCAPP_HEADER + 20;

struct Block {
  uint8_t s[512];
};

static std::vector<Block> uf2Of(const std::vector<uint8_t>& img, uint32_t family = KC_FAMILY,
                                uint32_t base = KCAPP_BASE) {
  const uint32_t n = (uint32_t)(img.size() / KCAPP_PAGE);
  std::vector<Block> out(n);
  for (uint32_t i = 0; i < n; i++) {
    uint8_t* s = out[i].s;
    memset(s, 0, 512);
    wr32(s, 0x0A324655);
    wr32(s + 4, 0x9E5D5157);
    wr32(s + 8, 0x2000);
    wr32(s + 12, base + i * KCAPP_PAGE);
    wr32(s + 16, KCAPP_PAGE);
    wr32(s + 20, i);
    wr32(s + 24, n);
    wr32(s + 28, family);
    memcpy(s + 32, img.data() + i * KCAPP_PAGE, KCAPP_PAGE);
    wr32(s + 508, 0x0AB16F30);
  }
  return out;
}

static uint32_t ms;
static void feed(const std::vector<Block>& f) {
  for (auto& b : f) uf2::write(100, b.s, ms++);
}

/* The flash holds img as the drive left it: the commit word written. */
static bool holds(const std::vector<uint8_t>& img) {
  std::vector<uint8_t> want = img;
  wr32(want.data() + (COMMIT_AT - KCAPP_BASE), ~sumOf(img));
  return memcmp(fl.data() + KCAPP_BASE, want.data(), want.size()) == 0;
}

static void uf2Start(const std::vector<uint8_t>* old = nullptr) {
  flReset();
  if (old) {  // games already there, committed (as after a ROM-path flash)
    std::vector<uint8_t> o = *old;
    wr32(o.data() + (COMMIT_AT - KCAPP_BASE), ~sumOf(*old));
    ch592flash::put(KCAPP_BASE, o.data(), (uint32_t)o.size());
  }
  uf2::begin(&FLASH, KC_FAMILY);
  ms = 1000;
}

/* ---------------------------------------------------------------- *
 *  The writer                                                       *
 * ---------------------------------------------------------------- */

KC_TEST(boot_uf2_in_order) {
  auto old = image(40, 1), img = image(60, 2);
  uf2Start(&old);
  CHECK(uf2::committed(&FLASH, KC_FAMILY), "the old games count before");
  auto f = uf2Of(img);
  uf2::write(5, f[3].s, ms++);
  CHECK(uf2::state() == uf2::WRITING, "the first block starts a transfer");
  CHECK(!uf2::committed(&FLASH, KC_FAMILY), "and the old games stop counting at once");
  feed(f);
  CHECK(uf2::state() == uf2::DONE, "state %d why %d", uf2::state(), uf2::why());
  CHECK(holds(img), "the flash holds the new image, commit written");
  CHECK(uf2::committed(&FLASH, KC_FAMILY), "complete and committed");
  CHECK(overwrites == 0, "never programmed over data: %d", overwrites);
  CHECK(erases == 4, "each 4 KB sector erased once (60 pages = 4 sectors): %d", erases);
  CHECK(uf2::done() == 60 && uf2::total() == 60, "%u of %u", uf2::done(), uf2::total());
}

KC_TEST(boot_uf2_any_order_and_repeats) {
  auto img = image(77, 3);
  auto f = uf2Of(img);
  std::vector<Block> g = f;
  std::reverse(g.begin(), g.end());
  for (size_t i = 0; i < f.size(); i += 3) g.push_back(f[i]);  // some again
  uint32_t x = 7;
  for (size_t i = g.size() - 1; i > 0; i--) {  // shuffled
    x = x * 1103515245u + 12345u;
    std::swap(g[i], g[(x >> 8) % (i + 1)]);
  }
  uf2Start();
  feed(g);
  CHECK(uf2::state() == uf2::DONE, "state %d why %d", uf2::state(), uf2::why());
  CHECK(holds(img), "any order, blocks repeated: the same image");
  CHECK(overwrites == 0, "never programmed over data: %d", overwrites);
}

KC_TEST(boot_uf2_cut_short) {
  auto old = image(40, 1), img = image(60, 2);
  uf2Start(&old);
  auto f = uf2Of(img);
  f.resize(59);  // the last block never comes (unplugged, or the copy cancelled)
  feed(f);
  CHECK(uf2::state() == uf2::WRITING, "still waiting for the rest");
  CHECK(!uf2::committed(&FLASH, KC_FAMILY), "neither image counts: the drive opens at the next start");
  /* The same file copied again: the pages already in are skipped. */
  int before = programs;
  feed(uf2Of(img));
  CHECK(uf2::state() == uf2::DONE && holds(img), "the copy repeated finishes it");
  CHECK(programs - before == 2, "only the missing page and the commit written again: %d", programs - before);
}

KC_TEST(boot_uf2_another_file_after_a_partial_one) {
  auto a = image(50, 4), b = image(70, 5), c = image(50, 6);
  uf2Start();
  auto fa = uf2Of(a);
  fa.resize(20);
  feed(fa);
  feed(uf2Of(b));  // another block count: a new transfer
  CHECK(uf2::state() == uf2::DONE && holds(b), "b written: state %d why %d", uf2::state(), uf2::why());
  CHECK(overwrites == 0, "never programmed over data: %d", overwrites);

  uf2Start();
  fa = uf2Of(a);
  fa.resize(20);
  feed(fa);
  feed(uf2Of(c));  // as many blocks, other bytes: a new transfer at the first page that differs
  CHECK(uf2::state() == uf2::DONE && holds(c), "c written: state %d why %d", uf2::state(), uf2::why());
  CHECK(overwrites == 0, "never programmed over data: %d", overwrites);
}

KC_TEST(boot_uf2_other_board_refused) {
  auto old = image(40, 1), img = image(60, 2, OTHER_FAMILY);
  uf2Start(&old);
  feed(uf2Of(img, OTHER_FAMILY));
  CHECK(uf2::state() == uf2::IDLE, "another board's file: nothing taken");
  CHECK(uf2::takeForeign() == 60, "each block counted as another board's");
  CHECK(uf2::takeForeign() == 0, "and the count cleared");
  CHECK(erases == 0 && programs == 0, "nothing erased or written");
  CHECK(uf2::committed(&FLASH, KC_FAMILY), "the old games still count");
}

KC_TEST(boot_uf2_image_for_address_0_refused) {
  auto old = image(40, 1), img = image(60, 2);
  uf2Start(&old);
  feed(uf2Of(img, KC_FAMILY, 0));  // a build without the move: blocks from 0
  CHECK(uf2::state() == uf2::REFUSED && uf2::why() == uf2::WHY_ADDRESS, "refused: state %d why %d", uf2::state(),
        uf2::why());
  CHECK(erases == 0 && programs == 0, "nothing erased or written");
  CHECK(uf2::committed(&FLASH, KC_FAMILY), "the old games still count");
  /* A file with the bootloader in it: the first blocks are below 0x4000,
     the rest inside. Refused at the first; the rest are ignored. */
  uf2Start(&old);
  std::vector<uint8_t> both(KCAPP_BASE, 0xFF);
  both.insert(both.end(), img.begin(), img.end());
  feed(uf2Of(both, KC_FAMILY, 0));
  CHECK(uf2::state() == uf2::REFUSED && erases == 0 && programs == 0, "a full image as UF2: refused, nothing written");
  /* Once the blocks stop, the drive waits for a file again. */
  const uint32_t last = ms - 1;  // feed() took the last block at ms - 1
  uf2::tick(last + UF2_QUIET_MS - 1);
  CHECK(uf2::state() == uf2::REFUSED, "the cross while the rest of the file still comes");
  uf2::tick(last + UF2_QUIET_MS);
  CHECK(uf2::state() == uf2::IDLE, "then waiting again");
  ms += UF2_QUIET_MS;
  feed(uf2Of(img));
  CHECK(uf2::state() == uf2::DONE && holds(img), "and a good file goes in");
}

KC_TEST(boot_uf2_bad_image_never_counts) {
  /* One byte changed after sealing: the sum is wrong. */
  auto img = image(60, 2);
  auto f = uf2Of(img);
  f[30].s[32 + 7] ^= 0x10;
  uf2Start();
  feed(f);
  CHECK(uf2::state() == uf2::REFUSED && uf2::why() == uf2::WHY_SUM, "state %d why %d", uf2::state(), uf2::why());
  CHECK(!uf2::committed(&FLASH, KC_FAMILY), "not committed");
  CHECK(ch592flash::erasedWord(COMMIT_AT), "the commit word left erased");

  /* No header: random data where the header should be. */
  auto raw = image(30, 8);
  memset(raw.data() + (KCAPP_HEADER - KCAPP_BASE), 0x5A, 32);
  uf2Start();
  feed(uf2Of(raw));
  CHECK(uf2::state() == uf2::REFUSED && uf2::why() == uf2::WHY_HEADER, "state %d why %d", uf2::state(), uf2::why());

  /* A header for the other board inside a file flagged for this one. */
  auto other = image(30, 9, OTHER_FAMILY);
  uf2Start();
  feed(uf2Of(other, KC_FAMILY));
  CHECK(uf2::state() == uf2::REFUSED && uf2::why() == uf2::WHY_HEADER, "state %d why %d", uf2::state(), uf2::why());

  /* A block with another payload size. */
  uf2Start();
  auto g = uf2Of(img);
  wr32(g[5].s + 16, 476);
  feed(g);
  CHECK(uf2::state() == uf2::REFUSED && uf2::why() == uf2::WHY_BLOCK, "state %d why %d", uf2::state(), uf2::why());
}

KC_TEST(boot_uf2_commit_only_by_the_drive) {
  /* A file whose header already carries the commit (made from a full
     image): the drive writes the page with it erased, and commits only at
     the end. */
  auto img = image(60, 2);
  auto withCommit = img;
  wr32(withCommit.data() + (COMMIT_AT - KCAPP_BASE), ~sumOf(img));
  auto f = uf2Of(withCommit);
  uf2Start();
  for (uint32_t i = 0; i < 59; i++) uf2::write(0, f[i].s, ms++);
  CHECK(ch592flash::erasedWord(COMMIT_AT), "the header page went in without the commit");
  CHECK(!uf2::committed(&FLASH, KC_FAMILY), "so an upload cut short never counts");
  uf2::write(0, f[59].s, ms++);
  CHECK(uf2::state() == uf2::DONE && holds(img), "complete: committed by the drive");
}

KC_TEST(boot_rom_path_cut_short_never_counts) {
  /* B + USB (WCH's ROM bootloader: the pages, wch_flash.py) writes
     the full image in order from 0, the commit already in its header:
     cut anywhere before the end, the end word isn't there. */
  auto img = image(60, 4);
  wr32(img.data() + (COMMIT_AT - KCAPP_BASE), ~sumOf(img));
  const uint32_t cuts[] = {KCAPP_PAGE * 2, KCAPP_PAGE * 30, (uint32_t)img.size() - 56, (uint32_t)img.size() - 4};
  for (uint32_t cut : cuts) {
    flReset();
    ch592flash::put(KCAPP_BASE, img.data(), cut);
    CHECK(!uf2::committed(&FLASH, KC_FAMILY), "cut %u bytes into %u: the header says committed, but it isn't",
          cut, (unsigned)img.size());
  }
  flReset();
  ch592flash::put(KCAPP_BASE, img.data(), (uint32_t)img.size());
  CHECK(uf2::committed(&FLASH, KC_FAMILY), "written to the end: it counts");
}

KC_TEST(boot_uf2_without_the_end_word_refused) {
  /* A file built before the end word (the last word not ~sum): the sum
     itself left out, the image would otherwise check out. */
  auto img = image(60, 5);
  wr32(img.data() + img.size() - 4, 0xFFFFFFFF);
  uf2Start();
  feed(uf2Of(img));
  CHECK(uf2::state() == uf2::REFUSED && uf2::why() == uf2::WHY_SUM, "state %d why %d", uf2::state(), uf2::why());
  CHECK(ch592flash::erasedWord(COMMIT_AT) && !uf2::committed(&FLASH, KC_FAMILY), "never committed");
}

KC_TEST(boot_uf2_flash_fault) {
  auto img = image(60, 2);
  uf2Start();
  failProgramAt = 10;  // the 11th program reports done but writes nothing
  feed(uf2Of(img));
  CHECK(uf2::state() == uf2::REFUSED && uf2::why() == uf2::WHY_FLASH, "a page that didn't read back: state %d why %d",
        uf2::state(), uf2::why());
  CHECK(!uf2::committed(&FLASH, KC_FAMILY), "not committed");
  /* The 11th program is page 9 (the header page takes two, around its
     commit word): its first word, read as erased, against the image's. */
  const uf2::Fail f = uf2::fail();
  const uint32_t at = KCAPP_BASE + 9 * KCAPP_PAGE;
  CHECK(f.addr == at && f.got == rd32(fl.data() + at) && f.want == rd32(img.data() + 9 * KCAPP_PAGE) && f.got != f.want,
        "the fault says where, what was read and what was wanted: %05X %08X %08X", f.addr, f.got, f.want);
}

KC_TEST(boot_uf2_erased_flash_is_never_read_as_ff) {
  /* The CH592 reads erased CodeFlash as a pattern (ch592_flash.h): the
     first version took an erased commit word to read 0xFFFFFFFF, wrote it
     so with the header page, and wrote it again at the end. */
  auto img = image(60, 2);
  uf2Start();
  CHECK(rd32(fl.data() + COMMIT_AT) != 0xFFFFFFFF && ch592flash::erasedWord(COMMIT_AT),
        "here erased flash doesn't read as 0xFF either: %08X", rd32(fl.data() + COMMIT_AT));
  feed(uf2Of(img));
  CHECK(uf2::state() == uf2::DONE && holds(img), "the file goes in: state %d why %d", uf2::state(), uf2::why());
  CHECK(overwrites == 0, "no word written twice: %d", overwrites);
  CHECK(uf2::committed(&FLASH, KC_FAMILY), "committed");
  flReset();
  CHECK(!uf2::committed(&FLASH, KC_FAMILY), "an erased flash isn't");
}

KC_TEST(boot_uf2_ignores_everything_else) {
  uf2Start();
  uint8_t s[512];
  for (int k = 0; k < 64; k++) {  // the file system's own sectors, other files
    memset(s, k * 37, sizeof(s));
    uf2::write(k, s, ms++);
  }
  auto f = uf2Of(image(10, 1));
  memcpy(s, f[0].s, 512);
  wr32(s + 508, 0);  // no closing magic
  uf2::write(0, s, ms++);
  memcpy(s, f[0].s, 512);
  wr32(s + 8, 0);  // no family flag
  uf2::write(0, s, ms++);
  CHECK(uf2::state() == uf2::IDLE && erases == 0 && programs == 0, "nothing taken");
  CHECK(uf2::takeForeign() == 1, "a block without a family is another board's");
  /* After DONE, nothing more is taken (the drive restarts). */
  feed(f);
  CHECK(uf2::state() == uf2::DONE, "a small image goes in");
  int p = programs;
  feed(uf2Of(image(12, 2)));
  CHECK(uf2::state() == uf2::DONE && programs == p, "then nothing until the restart");
}

/* The image the build makes (kc_image.py), through the C++ writer: both
   sides agree on the header, the sum and the blocks. Skipped without a
   BOOT=1 build. */
static std::vector<uint8_t> fileBytes(const char* path) {
  std::vector<uint8_t> v;
  FILE* f = fopen(path, "rb");
  if (!f) return v;
  int c;
  while ((c = fgetc(f)) != EOF) v.push_back((uint8_t)c);
  fclose(f);
  return v;
}

KC_TEST(boot_uf2_the_built_file) {
  auto u = fileBytes("build/kcusb.uf2"), full = fileBytes("build/kcusb.bin");
  if (u.empty() || full.empty()) {
    printf("  (skipped: no build/kcusb.uf2; make first)\n");
    return;
  }
  uf2Start();
  for (size_t off = 0; off + 512 <= u.size(); off += 512) uf2::write(0, u.data() + off, ms++);
  CHECK(uf2::state() == uf2::DONE, "the built .uf2 goes in: state %d why %d", uf2::state(), uf2::why());
  /* the stock game files lie in the library past the system, with gaps (erased: 0xFF in the image) between them */
  bool same = full.size() <= fl.size();
  for (size_t i = KCAPP_BASE; same && i < full.size(); i++)
    if (full[i] != 0xFF && fl[i] != full[i]) same = false;
  CHECK(same, "and the flash then holds what kcusb.bin (the full image) puts there, the commit included");
}

/* ---------------------------------------------------------------- *
 *  The disk                                                         *
 * ---------------------------------------------------------------- */

static uint16_t rd16(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }

/* Reads a file the way a FAT16 driver would: boot sector, root, FAT chain. */
static std::string fatFile(const char* name83) {
  uint8_t b[512];
  ghostfat::read(0, b);
  const uint32_t reserved = rd16(b + 14), fats = b[16], rootEntries = rd16(b + 17), fatSectors = rd16(b + 22);
  const uint32_t root = reserved + fats * fatSectors, data = root + rootEntries * 32 / 512;
  for (uint32_t s = 0; s < rootEntries * 32 / 512; s++) {
    uint8_t d[512];
    ghostfat::read(root + s, d);
    for (int e = 0; e < 16; e++) {
      const uint8_t* ent = d + 32 * e;
      if (memcmp(ent, name83, 11) != 0) continue;
      uint32_t size = rd32(ent + 28), cluster = rd16(ent + 26);
      std::string out;
      while (out.size() < size) {
        uint8_t c[512];
        ghostfat::read(data + cluster - 2, c);
        out.append((const char*)c, std::min<size_t>(512, size - out.size()));
        uint8_t f[512];
        ghostfat::read(reserved + cluster * 2 / 512, f);
        cluster = rd16(f + (cluster * 2) % 512);
        if (cluster >= 0xFFF8) break;
      }
      return out;
    }
  }
  return "(none)";
}

KC_TEST(boot_disk_is_fat16) {
  uint8_t b[512];
  ghostfat::read(0, b);
  CHECK(b[510] == 0x55 && b[511] == 0xAA, "boot signature");
  CHECK(rd16(b + 11) == 512 && b[13] == 1 && rd16(b + 19) == ghostfat::BLOCKS, "512-byte sectors, %u of them",
        rd16(b + 19));
  CHECK(memcmp(b + 54, "FAT16   ", 8) == 0 && memcmp(b + 43, "KC-USB     ", 11) == 0, "FAT16, labelled KC-USB");
  const uint32_t fatSectors = rd16(b + 22), root = rd16(b + 14) + b[16] * fatSectors;
  uint8_t f0[512], f1[512];
  ghostfat::read(1, f0);
  ghostfat::read(1 + fatSectors, f1);
  CHECK(memcmp(f0, f1, 512) == 0 && rd16(f0) == 0xFFF8, "two equal FATs");
  uint8_t d[512];
  ghostfat::read(root, d);
  CHECK(memcmp(d, "KC-USB     ", 11) == 0 && d[11] == 0x08, "the volume label first in the root");
  std::string info = fatFile("INFO_UF2TXT");
  CHECK(info.rfind("UF2 Bootloader", 0) == 0, "INFO_UF2.TXT starts as UF2 tools expect: %s", info.c_str());
  CHECK(info.find("Board-ID: " KC_BOARD_ID "\r\n") != std::string::npos, "and names the board");
  CHECK(fatFile("INDEX   HTM").find("https://keychainino.com/") != std::string::npos, "INDEX.HTM links the website");

  /* The last line: what became of the last file, always the same length. */
  ghostfat::status("Last file: none yet.");
  std::string none = fatFile("INFO_UF2TXT");
  ghostfat::status("Last file: refused at block 0 of 810, the flash did not take it at 04000: read 0, wanted 1.");
  std::string refused = fatFile("INFO_UF2TXT");
  ghostfat::status(std::string(300, 'x').c_str());
  std::string longer = fatFile("INFO_UF2TXT");
  CHECK(none.size() == refused.size() && refused.size() == longer.size() && none.size() <= 512,
        "the file's size never changes: %zu %zu %zu", none.size(), refused.size(), longer.size());
  CHECK(none.find("\r\nLast file: none yet. ") != std::string::npos && none.substr(none.size() - 2) == "\r\n",
        "the line padded, then CR LF");
  CHECK(refused.find("Last file: refused at block 0 of 810") != std::string::npos, "the line as set");
  CHECK(longer.find(std::string(ghostfat::STATUS_LEN, 'x') + "\r\n") != std::string::npos, "a long line cut");
  ghostfat::status("Last file: none yet.");
  ghostfat::read(ghostfat::BLOCKS + 5, d);
  bool zero = true;
  for (int i = 0; i < 512; i++) zero = zero && d[i] == 0;
  CHECK(zero, "past the end: zeros");
}

/* ---------------------------------------------------------------- *
 *  Mass storage: a computer's commands                              *
 * ---------------------------------------------------------------- */

static std::vector<std::pair<uint32_t, std::vector<uint8_t>>> diskWrites;
static void diskWrite(uint32_t lba, const uint8_t* s) { diskWrites.push_back({lba, std::vector<uint8_t>(s, s + 512)}); }
static const msc::Disk DISK = {ghostfat::BLOCKS, ghostfat::read, diskWrite};

struct Csw {
  uint32_t tag = 0, residue = 0;
  int status = -1;
};

/* One command: the CBW, the data (IN: hostLen bytes read; OUT: `out` sent),
   the CSW. */
static Csw command(const std::vector<uint8_t>& cb, uint32_t hostLen, bool dirIn, std::vector<uint8_t>* in,
                   const std::vector<uint8_t>& out = {}) {
  static uint32_t tag = 100;
  uint8_t cbw[31] = {0};
  wr32(cbw, 0x43425355);
  wr32(cbw + 4, ++tag);
  wr32(cbw + 8, hostLen);
  cbw[12] = dirIn ? 0x80 : 0;
  cbw[14] = (uint8_t)cb.size();
  memcpy(cbw + 15, cb.data(), cb.size());
  msc::out(cbw, 31);
  uint8_t p[64];
  if (dirIn) {
    while (in && in->size() < hostLen) {
      int n = msc::in(p);
      if (n <= 0 || n > 64) break;
      in->insert(in->end(), p, p + n);
    }
  } else {
    for (size_t i = 0; i < out.size(); i += 64) msc::out(out.data() + i, (uint32_t)std::min<size_t>(64, out.size() - i));
  }
  Csw c;
  int n = msc::in(p);
  if (n == 13 && rd32(p) == 0x53425355) {
    c.tag = rd32(p + 4);
    c.residue = rd32(p + 8);
    c.status = p[12];
  }
  CHECK(c.tag == tag, "the CSW answers the CBW's tag");
  CHECK(msc::in(p) == -1, "and nothing more is due");
  return c;
}

KC_TEST(boot_msc_commands) {
  msc::begin(&DISK);
  std::vector<uint8_t> d;
  Csw c = command({0x12, 0, 0, 0, 36, 0}, 36, true, &d);
  CHECK(c.status == 0 && c.residue == 0 && d.size() == 36, "INQUIRY: %d %u %zu", c.status, c.residue, d.size());
  CHECK(d[1] == 0x80 && memcmp(d.data() + 16, "KC-USB UF2", 10) == 0, "removable, named");
  d.clear();
  c = command({0x12, 0, 0, 0, 0xFF, 0}, 255, true, &d);
  CHECK(c.status == 0 && c.residue == 255 - 36 && d.size() == 255, "INQUIRY for 255: padded, residue %u", c.residue);
  c = command({0x00, 0, 0, 0, 0, 0}, 0, false, nullptr);
  CHECK(c.status == 0, "TEST UNIT READY");
  d.clear();
  c = command({0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0}, 8, true, &d);
  CHECK(c.status == 0 && d.size() == 8 && d[2] == (ghostfat::BLOCKS - 1) >> 8 && d[3] == ((ghostfat::BLOCKS - 1) & 0xFF) &&
            d[6] == 2 && d[7] == 0,
        "READ CAPACITY: the last sector and 512");
  d.clear();
  c = command({0x1A, 0, 0x3F, 0, 192, 0}, 192, true, &d);
  CHECK(c.status == 0 && d[0] == 3 && !(d[2] & 0x80), "MODE SENSE (6): not write-protected");
  d.clear();
  c = command({0x28, 0, 0, 0, 0, 0, 0, 0, 2, 0}, 1024, true, &d);
  uint8_t b0[512], b1[512];
  ghostfat::read(0, b0);
  ghostfat::read(1, b1);
  CHECK(c.status == 0 && c.residue == 0 && d.size() == 1024 && memcmp(d.data(), b0, 512) == 0 &&
            memcmp(d.data() + 512, b1, 512) == 0,
        "READ (10) of sectors 0-1: the disk's");
  d.clear();
  c = command({0x28, 0, 0, 0, 0x1F, 0x40, 0, 0, 1, 0}, 512, true, &d);  // sector 8000
  CHECK(c.status == 1 && c.residue == 512 && d.size() == 512, "READ past the end fails, padded");
  d.clear();
  c = command({0x03, 0, 0, 0, 18, 0}, 18, true, &d);
  CHECK(c.status == 0 && d[2] == 0x05 && d[12] == 0x21, "REQUEST SENSE: illegal request, LBA out of range");
  d.clear();
  c = command({0x4A, 0, 0, 0, 0, 0, 0, 0, 8, 0}, 8, true, &d);
  CHECK(c.status == 1 && c.residue == 8 && d.size() == 8, "an unknown command with data in: padded, failed");
  c = command({0xEE, 0}, 64, false, nullptr, std::vector<uint8_t>(64, 1));
  CHECK(c.status == 1 && c.residue == 64, "an unknown command with data out: read and dropped, failed");
  d.clear();
  c = command({0x12, 0, 0, 0, 36, 0}, 20, true, &d);
  CHECK(c.status == 2 && d.size() == 20, "the computer expects less than INQUIRY has: phase error, its length");
}

KC_TEST(boot_msc_write_and_recover) {
  msc::begin(&DISK);
  diskWrites.clear();
  std::vector<uint8_t> data(1024);
  for (size_t i = 0; i < data.size(); i++) data[i] = (uint8_t)(i * 7);
  Csw c = command({0x2A, 0, 0, 0, 0x01, 0x00, 0, 0, 2, 0}, 1024, false, nullptr, data);  // sectors 256, 257
  CHECK(c.status == 0 && c.residue == 0, "WRITE (10)");
  CHECK(diskWrites.size() == 2 && diskWrites[0].first == 256 && diskWrites[1].first == 257, "two sectors, in place");
  CHECK(diskWrites.size() == 2 && memcmp(diskWrites[1].second.data(), data.data() + 512, 512) == 0, "with the data");
  /* A computer that gives up mid-reply and sends the next CBW. */
  uint8_t cbw[31] = {0};
  wr32(cbw, 0x43425355);
  wr32(cbw + 4, 1);
  wr32(cbw + 8, 1024);
  cbw[12] = 0x80;
  uint8_t cb[10] = {0x28, 0, 0, 0, 0, 0, 0, 0, 2, 0};
  memcpy(cbw + 15, cb, 10);
  msc::out(cbw, 31);
  uint8_t p[64];
  msc::in(p);
  std::vector<uint8_t> d;
  c = command({0x00, 0, 0, 0, 0, 0}, 0, false, nullptr);
  CHECK(c.status == 0, "the new command is answered");
  /* A Bulk-Only reset drops whatever was under way. */
  msc::out(cbw, 31);
  msc::reset();
  CHECK(msc::in(p) == -1, "after a reset nothing is due");
}

/* The whole path: a .uf2 written through WRITE (10) at the sectors a FAT
   driver might pick, the disk unchanged for every read. */
static void uf2Sector(uint32_t lba, const uint8_t* s) { uf2::write(lba, s, ms++); }
static const msc::Disk UF2DISK = {ghostfat::BLOCKS, ghostfat::read, uf2Sector};

KC_TEST(boot_msc_uf2_through_the_disk) {
  auto img = image(64, 11);
  auto f = uf2Of(img);
  uf2Start();
  msc::begin(&UF2DISK);
  std::vector<uint8_t> chunk;
  uint32_t lba = 300;
  for (size_t i = 0; i < f.size(); i += 8) {  // 4 KB at a time, as a driver does
    chunk.clear();
    size_t n = std::min<size_t>(8, f.size() - i);
    for (size_t k = 0; k < n; k++) chunk.insert(chunk.end(), f[i + k].s, f[i + k].s + 512);
    Csw c = command({0x2A, 0, 0, 0, (uint8_t)(lba >> 8), (uint8_t)lba, 0, 0, (uint8_t)n, 0}, (uint32_t)chunk.size(),
                    false, nullptr, chunk);
    CHECK(c.status == 0, "WRITE at %u", lba);
    lba += (uint32_t)n;
  }
  CHECK(uf2::state() == uf2::DONE && holds(img), "written through the disk: state %d why %d", uf2::state(), uf2::why());
  std::vector<uint8_t> d;
  command({0x28, 0, 0, 0, 0, 0, 0, 0, 1, 0}, 512, true, &d);
  uint8_t b0[512];
  ghostfat::read(0, b0);
  CHECK(memcmp(d.data(), b0, 512) == 0, "and the disk reads as before");
}

/* ---------------------------------------------------------------- *
 *  The pictures                                                     *
 * ---------------------------------------------------------------- */

KC_TEST(boot_leds_table_is_the_games) {
  int bad = 0;
  for (uint8_t i = 0; i < MATRIX_W * MATRIX_H; i++) {
    uint8_t a1, c1, a2, c2;
    leds::lines(i, a1, c1);
    display::ledLines(i, a2, c2);
    if (a1 != a2 || c1 != c2) bad++;
  }
  CHECK(bad == 0, "%d LEDs differ from display.cpp's table", bad);
}

static int lit(const leds::Picture p) {
  int n = 0;
  for (int y = 0; y < 12; y++)
    for (int x = 0; x < 12; x++) n += (p[y] >> x) & 1;
  return n;
}

KC_TEST(boot_leds_pictures) {
  CHECK(lit(leds::WAIT) > 20 && lit(leds::TICK) > 10 && lit(leds::CROSS) == 16, "%d %d %d", lit(leds::WAIT),
        lit(leds::TICK), lit(leds::CROSS));
  for (int k = 2; k <= 9; k++)
    CHECK(((leds::CROSS[k] >> k) & 1) && ((leds::CROSS[k] >> (11 - k)) & 1), "the games' cross, row %d", k);
  CHECK(leds::WAIT[11] != 0, "the arrow points at a bar on the bottom row (the plug)");
  leds::Picture p;
  CHECK(leds::level(0, 810) == 0 && leds::level(405, 810) == 72 && leds::level(810, 810) == 144 &&
            leds::level(900, 810) == 144 && leds::level(5, 0) == 0 && leds::level(1728, 1728) == 144,
        "the level: 0-144 pixels");
  leds::pile(p, 0);
  CHECK(lit(p) == 0, "nothing in: dark");
  leds::pile(p, 72);
  CHECK(lit(p) == 72 && p[11] == 0xFFF && p[6] == 0xFFF && p[5] == 0, "half: the bottom six rows");
  leds::pile(p, 144);
  CHECK(lit(p) == 144, "all in: full");

  /* The pile grows a pixel at a time, each where spot() says, each row
     filled in a scattered order (no run of three side by side as it
     starts), the rows unlike each other. */
  bool scattered = true, oneEach = true;
  uint16_t firstThree[12] = {0};
  for (uint32_t n = 0; n < 144; n++) {
    leds::Picture a, b;
    leds::pile(a, n);
    leds::pile(b, n + 1);
    uint8_t x, y;
    leds::spot(n, x, y);
    int changed = 0;
    for (int r = 0; r < 12; r++) changed += __builtin_popcount(a[r] ^ b[r]);
    oneEach = oneEach && changed == 1 && !((a[y] >> x) & 1) && ((b[y] >> x) & 1) && y == 11 - n / 12;
    if (n % 12 == 2) {
      firstThree[y] = b[y];
      if (b[y] & (b[y] >> 1) & (b[y] >> 2)) scattered = false;
    }
  }
  CHECK(oneEach, "one pixel more each time, in its row, bottom up");
  CHECK(scattered, "a row starts scattered");
  CHECK(firstThree[11] != firstThree[10] && firstThree[10] != firstThree[9], "and no two rows alike");

  /* The drop: from the top, a row every DROP_MS, down to where pixel n
     lands, and it stays there; none once the pile is full. */
  uint8_t x, y, lx, ly;
  leds::spot(30, lx, ly);  // row 9
  CHECK(leds::drop(30, 0, x, y) && x == lx && y == 0, "it starts at the top, in its column");
  CHECK(leds::drop(30, 3 * DROP_MS, x, y) && y == 3, "falls a row every DROP_MS");
  CHECK(leds::drop(30, 100 * DROP_MS, x, y) && y == ly && x == lx, "and stops where the pixel goes");
  CHECK(!leds::drop(144, 0, x, y), "none once the pile is full");
}

/* ---------------------------------------------------------------- *
 *  The games: Down + USB opens the drive                            *
 * ---------------------------------------------------------------- */

static int handOff(bool asleep) {
  try {
    if (asleep) power::sleepUntilWake();
    else
      for (int i = 0; i < 200; i++) {
        power::service();
        delay(5);
      }
  } catch (host::Drive&) {
    return 1;
  } catch (host::Bootloader&) {
    return 2;
  }
  return 0;
}

KC_TEST(boot_down_usb_opens_the_drive) {
  boot();
  script({{0, 9000, BTN_DOWN}});
  scriptVbusFrom(300);
  CHECK(handOff(false) == 1, "awake: Down held when USB comes -> the drive");

  boot();
  script({{0, 9000, BTN_DOWN | BTN_B}});
  scriptVbusFrom(300);
  CHECK(handOff(false) == 2, "B and Down: B (WCH's rescue) wins");

  boot();
  script({{2000, 9000, BTN_DOWN}});
  scriptVbusFrom(2500);
  CHECK(handOff(true) == 1, "asleep: the same");

  boot();
  scriptVbusFrom(300);
  CHECK(handOff(false) == 0, "USB without Down: no hand-off");

  boot();
  script({{0, 9000, BTN_DOWN}});
  scriptVbusFrom(0);
  bool drive = false;
  try {
    power::begin();
  } catch (host::Drive&) {
    drive = true;
  }
  CHECK(drive, "at start-up with USB there and Down held");

  /* Up keeps the drive shut (Up at the start is the factory self-test's button, selftest.h). */
  boot();
  script({{0, 9000, BTN_DOWN | BTN_UP}});
  scriptVbusFrom(300);
  CHECK(handOff(false) == 0, "awake: Up + Down held when USB comes -> no hand-off");

  boot();
  script({{0, 9000, BTN_DOWN | BTN_UP}});
  scriptVbusFrom(0);
  drive = false;
  try {
    power::begin();
  } catch (host::Drive&) {
    drive = true;
  }
  CHECK(!drive, "at start-up with USB there and Up + Down held: not the drive");
}
