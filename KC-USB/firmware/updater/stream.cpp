/*
 * stream.cpp — the updater's writer (see stream.h).
 */
#include "stream.h"

#include "kcboot.h"
#include "ram.h"

namespace updstream {

namespace {

constexpr uint32_t MAGIC0 = 0x0A324655u, MAGIC1 = 0x9E5D5157u, MAGIC_END = 0x0AB16F30u;
constexpr uint32_t FLAG_FAMILY = 0x00002000u;
constexpr uint32_t HEADER_PAGE = (KCAPP_HEADER - KCAPP_BASE) / KCAPP_PAGE;  // 1
constexpr uint32_t HEADER_IN_PAGE = KCAPP_HEADER % KCAPP_PAGE;              // 0
static_assert(HEADER_PAGE == 1 && HEADER_IN_PAGE + sizeof(KcAppHeader) <= KCAPP_PAGE, "the header in page 1");

uint32_t len, sum, family;
uint32_t got;    // bytes taken
uint32_t fill;   // of the page being filled
uint32_t page;   // its index
Result res;
/* A UF2 block, as the drive gets them: the header, the page at +32, the end magic at +508. */
__attribute__((aligned(4))) uint8_t blk[512];
/* Pages 0 and 1, held until the header in page 1 checks out. */
__attribute__((aligned(4))) uint8_t held[2 * KCAPP_PAGE];

inline void put32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}

uint8_t* fillAt() { return page < 2 ? held + page * KCAPP_PAGE : blk + 32; }

/* Page p (its bytes in blk + 32) through the drive's writer. */
void write(uint32_t p, uint32_t nowMs) {
  put32(blk + 12, KCAPP_BASE + p * KCAPP_PAGE);
  put32(blk + 20, p);
  uf2::write(p, blk, nowMs);
  const uf2::State st = uf2::state();
  if (st == uf2::DONE) {
    res = DONE;
  } else if (st == uf2::REFUSED) {
    const uf2::Why w = uf2::why();
    res = w == uf2::WHY_SUM ? ERR_SUM : w == uf2::WHY_FLASH ? ERR_FLASH : ERR_HEADER;
  }
}

/* The header in page 1: this board's, at 0x4000, and the image UPDATE announced. The stream may be longer than
   the header's length (proto 3): the system, then the stock game files after it; the sum covers the system only. */
bool headerFits() {
  KcAppHeader h;
  ramCopy(&h, held + KCAPP_PAGE + HEADER_IN_PAGE, sizeof(h));
  return kcHeaderFits(h, family) && h.length <= len && h.sum == sum;
}

/* A page is in (page, its bytes where fillAt() put them). */
void pageIn(uint32_t nowMs) {
  if (res != GOING) return;  // refused: the rest is only counted
  if (page == 0) return;     // held
  if (page == HEADER_PAGE) {
    if (!headerFits()) {
      res = ERR_HEADER;
      return;
    }
    for (uint32_t p = 0; p < 2 && res == GOING; p++) {
      ramCopy(blk + 32, held + p * KCAPP_PAGE, KCAPP_PAGE);
      write(p, nowMs);
    }
    return;
  }
  write(page, nowMs);
}

}  // namespace

void begin(const uf2::Flash* f, uint32_t length, uint32_t s, uint32_t fam) {
  len = length;
  sum = s;
  family = fam;
  got = fill = page = 0;
  res = GOING;
  ramZero(blk, sizeof(blk));
  put32(blk, MAGIC0);
  put32(blk + 4, MAGIC1);
  put32(blk + 8, FLAG_FAMILY);
  put32(blk + 16, KCAPP_PAGE);
  put32(blk + 24, length / KCAPP_PAGE);
  put32(blk + 28, family);
  put32(blk + 508, MAGIC_END);
  uf2::begin(f, family);
  /* A length the drive's writer would refuse block by block, or that holds no header: refused here, at once. */
  if (length % KCAPP_PAGE || length < 2 * KCAPP_PAGE || length > KCAPP_END - KCAPP_BASE) res = ERR_HEADER;
}

void take(const uint8_t* p, uint32_t n, uint32_t nowMs) {
  while (n && got < len) {
    uint32_t k = KCAPP_PAGE - fill;
    if (k > n) k = n;
    if (k > len - got) k = len - got;
    ramCopy(fillAt() + fill, p, k);
    fill += k;
    got += k;
    p += k;
    n -= k;
    if (fill == KCAPP_PAGE) {
      pageIn(nowMs);
      fill = 0;
      page++;
    }
  }
  if (got == len && res == GOING) res = ERR_SUM;  // every page given and the writer never finished: can't be, but never "going"
}

Result result() { return res; }
uint32_t received() { return got; }
bool complete() { return got == len; }
uint32_t pagesDone() { return uf2::done(); }
uint32_t pagesTotal() { return len / KCAPP_PAGE; }

}  // namespace updstream
