/*
 * test_updater.cpp — the firmware update over the USB link's writer
 * (updater/stream.h): the image as a stream of bytes into the CodeFlash
 * model (ch592_flash.h) through the drive's own writer (boot/uf2.cpp), in
 * packets of any size; the header checked before anything is erased; the
 * order (the header's sector first, the commit word last); a stream cut at
 * every page never leaving a committed image; a flash fault and a wrong sum
 * never committed. The USB and the chip's side (updater/main.cpp) run on the
 * simulator (simulator/test/update.test.mjs) and the boards.
 */
#include "tests.h"

#include <vector>

#include "board_id.h"
#include "ch592_flash.h"
#include "kcboot.h"
#include "stream.h"
#include "uf2.h"

static const uint32_t OTHER_FAMILY = ~KC_FAMILY;  // another board's UF2 family

static const uf2::Flash FL = ch592flash::port;
static const uint32_t FAM = KC_FAMILY;
static const uint32_t COMMIT = KCAPP_HEADER + 20;

static void w32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}
static uint32_t r32(const uint8_t* p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((uint32_t)p[3] << 24); }

static uint32_t sumOf(const std::vector<uint8_t>& img) {
  std::vector<uint32_t> w(img.size() / 4);
  memcpy(w.data(), img.data(), img.size());
  return kcImageSum(w.data(), (uint32_t)w.size());
}

/* A sealed image as kc_image.py makes it (the commit erased, the end word in). */
static std::vector<uint8_t> image(uint32_t pages, uint32_t seed, uint32_t family = FAM) {
  std::vector<uint8_t> img(pages * KCAPP_PAGE);
  uint32_t x = seed * 2654435761u + 7;
  for (auto& b : img) {
    x = x * 1103515245u + 12345u;
    b = (uint8_t)(x >> 16);
  }
  uint8_t* h = img.data() + (KCAPP_HEADER - KCAPP_BASE);
  w32(h, KCAPP_MAGIC);
  w32(h + 4, family);
  w32(h + 8, KCAPP_BASE);
  w32(h + 12, (uint32_t)img.size());
  w32(h + 16, 0);
  w32(h + 20, 0xFFFFFFFF);
  w32(h + 16, sumOf(img));
  w32(img.data() + img.size() - 4, ~sumOf(img));
  return img;
}
static uint32_t sumIn(const std::vector<uint8_t>& img) { return r32(img.data() + (KCAPP_HEADER - KCAPP_BASE) + 16); }

/* The flash holding `old`, committed (as after the ROM path or the drive). */
static void hold(const std::vector<uint8_t>& old) {
  ch592flash::reset();
  std::vector<uint8_t> o = old;
  w32(o.data() + (COMMIT - KCAPP_BASE), ~sumIn(old));
  ch592flash::put(KCAPP_BASE, o.data(), (uint32_t)o.size());
  ch592flash::erases = ch592flash::programs = ch592flash::overwrites = 0;
}

static bool committed() { return uf2::committed(&FL, FAM); }

/* The flash holds img as the updater leaves it: the commit word written. */
static bool holds(const std::vector<uint8_t>& img) {
  std::vector<uint8_t> want = img;
  w32(want.data() + (COMMIT - KCAPP_BASE), ~sumIn(img));
  return memcmp(ch592flash::view.data() + KCAPP_BASE, want.data(), want.size()) == 0;
}

/* The stream fed in packets of `pkt` bytes (the last shorter), up to `upTo` bytes. */
static void feed(const std::vector<uint8_t>& img, uint32_t pkt, size_t upTo = SIZE_MAX) {
  size_t n = img.size() < upTo ? img.size() : upTo;
  for (size_t at = 0; at < n; at += pkt) updstream::take(img.data() + at, (uint32_t)(n - at < pkt ? n - at : pkt), 0);
}

KC_TEST(updater_writes_and_commits) {
  auto old = image(40, 1), img = image(60, 2);
  for (uint32_t pkt : {64u, 1u, 7u, 256u, 1000u}) {
    hold(old);
    updstream::begin(&FL, (uint32_t)img.size(), sumIn(img), FAM);
    feed(img, pkt);
    CHECK(updstream::result() == updstream::DONE, "packets of %u: result %d", pkt, updstream::result());
    CHECK(holds(img) && committed(), "packets of %u: the new image, committed", pkt);
    CHECK(ch592flash::overwrites == 0, "never programmed over data: %d", ch592flash::overwrites);
    CHECK(ch592flash::erases == 4, "each sector erased once (60 pages: 4): %d", ch592flash::erases);
    CHECK(updstream::pagesDone() == 60 && updstream::pagesTotal() == 60, "%u of %u", updstream::pagesDone(),
          updstream::pagesTotal());
  }
}

KC_TEST(updater_header_checked_before_anything_is_erased) {
  auto old = image(40, 1), img = image(60, 2), other = image(60, 2, OTHER_FAMILY);
  struct Case {
    const std::vector<uint8_t>* img;
    uint32_t len, sum;
    const char* what;
  } cases[] = {
      {&img, (uint32_t)img.size(), sumIn(img) ^ 1, "another sum announced"},
      {&img, (uint32_t)img.size() - 256, sumIn(img), "a shorter length announced"},
      {&other, (uint32_t)other.size(), sumIn(other), "another board's image"},
  };
  for (auto& c : cases) {
    hold(old);
    updstream::begin(&FL, c.len, c.sum, FAM);
    feed(*c.img, 64);
    CHECK(updstream::result() == updstream::ERR_HEADER, "%s: result %d", c.what, updstream::result());
    CHECK(ch592flash::erases == 0 && ch592flash::programs == 0, "%s: nothing erased or written (%d, %d)", c.what,
          ch592flash::erases, ch592flash::programs);
    CHECK(committed(), "%s: the old games still start", c.what);
    CHECK(updstream::complete(), "%s: the rest still counted (%u of %u)", c.what, updstream::received(), c.len);
  }
  /* A length that can't be an image: refused at begin(). */
  hold(old);
  updstream::begin(&FL, 300, 0, FAM);
  CHECK(updstream::result() == updstream::ERR_HEADER, "300 bytes: refused at once");
}

KC_TEST(updater_cut_anywhere_never_commits) {
  auto old = image(40, 1), img = image(24, 3);
  for (size_t cut = 0; cut < img.size(); cut += 64) {
    hold(old);
    updstream::begin(&FL, (uint32_t)img.size(), sumIn(img), FAM);
    feed(img, 64, cut);
    CHECK(updstream::result() == updstream::GOING, "cut at %zu: still going", cut);
    bool before = cut < 2 * KCAPP_PAGE;  // pages 0 and 1 held: nothing erased yet
    CHECK(committed() == before, "cut at %zu: %s", cut, before ? "the old games still count" : "nothing counts");
    if (!committed()) {
      /* the bootloader's own start-up read (boot/main.cpp gamesCommitted) */
      KcAppHeader h;
      memcpy(&h, FL.read(KCAPP_HEADER), sizeof(h));
      CHECK(!kcCommitted(h, r32(FL.read(kcEndWordAt(h))), FAM) || !kcHeaderFits(h, FAM),
            "cut at %zu: the bootloader opens the drive", cut);
    }
  }
}

KC_TEST(updater_flash_fault_never_commits) {
  auto old = image(40, 1), img = image(60, 2);
  for (int at : {0, 1, 2, 30, 61}) {  // 61: the commit word itself
    hold(old);
    ch592flash::failProgramAt = at;
    updstream::begin(&FL, (uint32_t)img.size(), sumIn(img), FAM);
    feed(img, 64);
    CHECK(updstream::result() == updstream::ERR_FLASH, "a page that didn't take (%d): result %d", at,
          updstream::result());
    CHECK(!committed(), "%d: not committed", at);
    CHECK(updstream::complete(), "%d: the rest counted, so the page gets its answer after the stream", at);
  }
}

KC_TEST(updater_wrong_sum_never_commits) {
  auto old = image(40, 1), img = image(60, 2);
  img[30 * KCAPP_PAGE + 9] ^= 0x10;  // a byte changed after sealing: the header as announced, the sum wrong
  hold(old);
  updstream::begin(&FL, (uint32_t)img.size(), sumIn(img), FAM);
  feed(img, 64);
  CHECK(updstream::result() == updstream::ERR_SUM, "result %d", updstream::result());
  CHECK(!committed(), "not committed: the bootloader opens the drive");
}

KC_TEST(updater_bytes_past_the_length_ignored) {
  auto old = image(40, 1), img = image(20, 4);
  std::vector<uint8_t> more = img;
  more.resize(img.size() + 100, 0x5A);
  hold(old);
  updstream::begin(&FL, (uint32_t)img.size(), sumIn(img), FAM);
  feed(more, 64);
  CHECK(updstream::result() == updstream::DONE && holds(img), "written as announced");
  CHECK(updstream::received() == img.size(), "%u taken", updstream::received());
}
