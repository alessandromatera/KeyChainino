#include "save.h"

#include <stddef.h>

#include "display.h"
#include "hw.h"

namespace save {

#define SAVE_MAGIC 0x4B43  // "KC"
#define SAVE_LAYOUT 2      // bump if Record changes: old records are ignored
#define MAX_GAMES SAVE_SCORE_SLOTS  // high-score slots (save.h)

struct Record {
  uint16_t magic;
  uint8_t layout;
  uint8_t lastGame;
  uint32_t seq;  // +1 per write: the highest valid one is current
  Settings set;
  uint16_t hi[MAX_GAMES];
  uint8_t wdogResets;  // watchdog resets seen, saturating at 255 (was reserved: 0 in older records)
  uint8_t vs[VERSUS_SLOTS][4];  // two-player records: tag (low, high), mine, theirs; newest first
                                // (was reserved: all 0 = none in older records)
  uint8_t wdogWhy[3];  // why the last of them (keep.h's 24 bits, lowest byte first; was reserved: 0 = unknown)
  uint32_t crc;  // CRC-32 of everything above
};
static_assert(sizeof(Settings) == 4, "settings take one word");
static_assert(sizeof(Record) == 128, "a page must hold whole records");

#define RECS_PER_PAGE (SAVE_PAGE_SIZE / sizeof(Record))
#define N_RECS (SAVE_PAGES * RECS_PER_PAGE)

static Record cur;

static Settings defaults() {
  Settings d;
  d.volume = 2;
  d.unused = 0;
  d.sleep = 0;  // 15 s (a round still waits 60 s, engine.cpp)
  d.unused2 = 0;
  return d;
}
static int16_t slot = -1;  // log index of cur, -1 = nothing written yet

static uint32_t crc32(const void* data, size_t len) {
  const uint8_t* p = (const uint8_t*)data;
  uint32_t c = 0xFFFFFFFF;
  while (len--) {
    c ^= *p++;
    for (uint8_t k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320 & -(c & 1));
  }
  return ~c;
}

/* A record of either log, by its index in the whole DataFlash. */
static const uint8_t* storedAt(uint16_t i) { return hw::flashData() + i * sizeof(Record); }
static const Record* stored(uint16_t i) { return (const Record*)storedAt(i); }

static bool valid(const Record* r) {
  return r->magic == SAVE_MAGIC && r->layout == SAVE_LAYOUT &&
         r->crc == crc32(r, offsetof(Record, crc));
}

/* Erased, as the chip reads erased flash (hw.h). Until 2026-11-25 this
   asked for 0xFFFFFFFF, which the chip never reads: no record looked blank,
   so every write after a page's first record moved on to the next page and
   erased it (twice the erases the log is built for; nothing lost). */
static bool blank(uint16_t i) {
  const uint32_t* w = (const uint32_t*)storedAt(i);
  for (uint8_t k = 0; k < sizeof(Record) / 4; k++) {
    if (w[k] != HW_FLASH_ERASED) return false;
  }
  return true;
}

/* The state log: the records after the first log's. */
#define STATE_MAGIC 0x5354  // "ST"
#define STATE_FIRST N_RECS

struct StateRec {
  uint16_t magic;
  uint16_t tag;  // the game it belongs to
  uint32_t seq;
  uint8_t len;   // 0 = cleared
  uint8_t pad[3];
  uint8_t data[STATE_MAX];
  uint32_t crc;
};
static_assert(sizeof(StateRec) == sizeof(Record), "both logs use one record size");
static_assert(STATE_PAGES == SAVE_PAGES, "both logs are the same length");

static StateRec st;
static int16_t stSlot = -1;

static bool validState(const StateRec* r) {
  return r->magic == STATE_MAGIC && r->len <= STATE_MAX &&
         r->crc == crc32(r, offsetof(StateRec, crc));
}

/* The items: ITEMS small logs after the state log, ITEM_RECS records each.
   No RAM copy: a slot's newest record is read where it is stored. */
#define ITEM_MAGIC 0x4954  // "IT"
#define ITEM_FIRST (STATE_FIRST + N_RECS)
#define ITEM_RECS (ITEM_PAGES / ITEMS * RECS_PER_PAGE)

struct ItemRec {
  uint16_t magic;
  uint8_t id;   // the slot it belongs to
  uint8_t len;  // 0 = empty
  uint32_t seq;
  uint8_t data[ITEM_MAX];
  uint32_t crc;
};
static_assert(sizeof(ItemRec) == sizeof(Record), "every log uses one record size");
static_assert(ITEM_PAGES % ITEMS == 0 && ITEM_PAGES / ITEMS >= 2,
              "each item has its own log of two pages or more (one is always the current record's)");
static_assert(FLASH_PAGES * SAVE_PAGE_SIZE <= 32768, "the chip has 32 KB of DataFlash");

static int16_t itemAt[ITEMS];  // record index of each slot's newest record, -1 = none

static uint16_t itemFirst(uint8_t id) { return (uint16_t)(ITEM_FIRST + id * ITEM_RECS); }

static bool validItem(const ItemRec* r, uint8_t id) {
  return r->magic == ITEM_MAGIC && r->id == id && r->len <= ITEM_MAX &&
         r->crc == crc32(r, offsetof(ItemRec, crc));
}

void begin(uint8_t numGames) {
  (void)numGames;  // slots beyond MAX_GAMES read as 0 and never save
  slot = -1;
  for (uint16_t i = 0; i < N_RECS; i++) {
    const Record* r = stored(i);
    if (valid(r) && (slot < 0 || (int32_t)(r->seq - cur.seq) > 0)) {
      memcpy(&cur, r, sizeof(cur));
      slot = (int16_t)i;
    }
  }
  if (slot < 0) {  // first boot, or nothing readable: defaults
    memset(&cur, 0, sizeof(cur));
    cur.magic = SAVE_MAGIC;
    cur.layout = SAVE_LAYOUT;
    cur.set = defaults();
  }
  stSlot = -1;
  memset(&st, 0, sizeof(st));
  for (uint16_t i = STATE_FIRST; i < STATE_FIRST + N_RECS; i++) {
    const StateRec* r = (const StateRec*)storedAt(i);
    if (validState(r) && (stSlot < 0 || (int32_t)(r->seq - st.seq) > 0)) {
      memcpy(&st, r, sizeof(st));
      stSlot = (int16_t)i;
    }
  }
  st.magic = STATE_MAGIC;
  for (uint8_t id = 0; id < ITEMS; id++) {
    itemAt[id] = -1;
    uint16_t first = itemFirst(id);
    for (uint16_t i = first; i < first + ITEM_RECS; i++) {
      const ItemRec* r = (const ItemRec*)storedAt(i);
      if (validItem(r, id) &&
          (itemAt[id] < 0 || (int32_t)(r->seq - ((const ItemRec*)storedAt((uint16_t)itemAt[id]))->seq) > 0)) {
        itemAt[id] = (int16_t)i;
      }
    }
  }
}

/* Write rec as the next record of the log of n records that starts at
   record `first` (slot = where its current record is, -1 = none yet). The
   picture stays on meanwhile: the flash's waits run the scan
   (display::service). */
static void logWrite(uint16_t first, uint16_t n, int16_t* slot, const void* rec) {
  const uint16_t pages = (uint16_t)(n / RECS_PER_PAGE);
  uint16_t at = (uint16_t)(first + (*slot < 0 ? 0 : (*slot - first + 1) % n));
  for (uint8_t attempt = 0; attempt < 2; attempt++) {
    bool ok = true;
    uint16_t nextPage = (uint16_t)(first + ((at - first) / RECS_PER_PAGE + 1) % pages * RECS_PER_PAGE);
    /* A page is erased when the log reaches its first record. A dirty
       record anywhere else (a cut write) moves us on to a fresh page,
       never back over the current record. */
    if (at % RECS_PER_PAGE && !blank(at)) {
      at = nextPage;
      nextPage = (uint16_t)(first + ((at - first) / RECS_PER_PAGE + 1) % pages * RECS_PER_PAGE);
    }
    if (at % RECS_PER_PAGE == 0) {
      bool clean = true;
      for (uint8_t k = 0; k < RECS_PER_PAGE; k++) clean = clean && blank(at + k);
      if (!clean) ok = hw::flashErasePage((uint16_t)(at / RECS_PER_PAGE));
    }
    if (ok) {
      ok = hw::flashWrite(at * sizeof(Record), (const uint32_t*)rec, sizeof(Record) / 4);
    }
    if (ok && memcmp(storedAt(at), rec, sizeof(Record)) == 0) {
      *slot = (int16_t)at;
      return;
    }
    /* The retry goes to the next page, unless that page holds the current
       record (a log of two pages): erasing it would lose the record the
       failed write was meant to replace. */
    if (*slot >= 0 && (uint16_t)*slot / RECS_PER_PAGE == nextPage / RECS_PER_PAGE) return;
    at = nextPage;
  }
  /* Both attempts failed (a flat cell?): keep playing on the RAM copy
     (an item keeps its last stored bytes). */
}

static void commit() {
  cur.seq++;
  cur.crc = crc32(&cur, offsetof(Record, crc));
  logWrite(0, N_RECS, &slot, &cur);
}

bool loadState(uint16_t tag, void* buf, uint8_t len) {
  if (st.tag != tag || st.len != len || len == 0) return false;
  memcpy(buf, st.data, len);
  return true;
}

void storeState(uint16_t tag, const void* buf, uint8_t len) {
  if (len > STATE_MAX) return;
  if (st.tag == tag && st.len == len && memcmp(st.data, buf, len) == 0) return;
  st.tag = tag;
  st.len = len;
  memset(st.data, 0, sizeof(st.data));
  memcpy(st.data, buf, len);
  st.seq++;
  st.crc = crc32(&st, offsetof(StateRec, crc));
  logWrite(STATE_FIRST, N_RECS, &stSlot, &st);
}

void clearState(uint16_t tag) {
  if (st.tag == tag && st.len) storeState(tag, "", 0);
}

uint8_t loadItem(uint8_t id, void* buf, uint8_t max) {
  if (id >= ITEMS || itemAt[id] < 0) return 0;
  const ItemRec* r = (const ItemRec*)storedAt((uint16_t)itemAt[id]);
  memcpy(buf, r->data, r->len < max ? r->len : max);
  return r->len;
}

void storeItem(uint8_t id, const void* buf, uint8_t len) {
  if (id >= ITEMS || len > ITEM_MAX) return;
  const ItemRec* old = itemAt[id] < 0 ? nullptr : (const ItemRec*)storedAt((uint16_t)itemAt[id]);
  uint8_t oldLen = old ? old->len : 0;
  if (oldLen == len && (len == 0 || memcmp(old->data, buf, len) == 0)) return;  // nothing new
  ItemRec r;  // on the stack: the items keep no RAM copy
  memset(&r, 0, sizeof(r));
  r.magic = ITEM_MAGIC;
  r.id = id;
  r.len = len;
  r.seq = old ? old->seq + 1 : 1;
  if (len) memcpy(r.data, buf, len);
  r.crc = crc32(&r, offsetof(ItemRec, crc));
  logWrite(itemFirst(id), ITEM_RECS, &itemAt[id], &r);
}

#if KC_API
/* The library's logs (save.h, KC_LOGS): item records with ids ITEMS.., after the items' logs. */
#define LOG_FIRST (ITEM_FIRST + ITEMS * ITEM_RECS)
static_assert(KC_LOG_PAGES == KC_LOGS * (ITEM_PAGES / ITEMS) && ITEMS + KC_LOGS < 256,
              "each of the library's logs is as long as an item's (hw.h, KC_LOG_PAGES)");

static uint16_t logFirst(uint8_t k) { return (uint16_t)(LOG_FIRST + k * ITEM_RECS); }

/* The log's newest whole record, or -1. The cheap checks first: an erased record fails its
   magic, so only the written ones pay for their CRC. */
static int16_t logNewest(uint8_t k) {
  const uint8_t id = (uint8_t)(ITEMS + k);
  int16_t at = -1;
  for (uint16_t i = logFirst(k); i < logFirst(k) + ITEM_RECS; i++) {
    const ItemRec* r = (const ItemRec*)storedAt(i);
    if (r->magic != ITEM_MAGIC || r->id != id) continue;
    if (at >= 0 && (int32_t)(r->seq - ((const ItemRec*)storedAt((uint16_t)at))->seq) <= 0) continue;
    if (validItem(r, id)) at = (int16_t)i;
  }
  return at;
}

const uint8_t* peekLog(uint8_t k, uint8_t& len) {
  int16_t at = k < KC_LOGS ? logNewest(k) : -1;
  const ItemRec* r = at < 0 ? nullptr : (const ItemRec*)storedAt((uint16_t)at);
  len = r ? r->len : 0;
  return len ? r->data : nullptr;
}

void storeLog(uint8_t k, const void* head, uint8_t headLen, const void* tail, uint8_t tailLen) {
  const uint16_t len = (uint16_t)(headLen + tailLen);
  if (k >= KC_LOGS || len > ITEM_MAX) return;
  int16_t at = logNewest(k);
  const ItemRec* old = at < 0 ? nullptr : (const ItemRec*)storedAt((uint16_t)at);
  ItemRec r;
  memset(&r, 0, sizeof(r));
  if (headLen) memcpy(r.data, head, headLen);
  if (tailLen) memcpy(r.data + headLen, tail, tailLen);  // before any erase: tail may be the old record's
  if ((old ? old->len : 0) == len && (len == 0 || memcmp(old->data, r.data, len) == 0)) return;  // nothing new
  r.magic = ITEM_MAGIC;
  r.id = (uint8_t)(ITEMS + k);
  r.len = (uint8_t)len;
  r.seq = old ? old->seq + 1 : 1;
  r.crc = crc32(&r, offsetof(ItemRec, crc));
  logWrite(logFirst(k), ITEM_RECS, &at, &r);
}
#endif

uint8_t lastGame() { return cur.lastGame; }

void setLastGame(uint8_t idx) {
  if (cur.lastGame == idx) return;
  cur.lastGame = idx;
  commit();
}

const Settings& settings() { return cur.set; }

void setSettings(const Settings& s) {
  if (memcmp(&s, &cur.set, sizeof(s)) == 0) return;
  cur.set = s;
  commit();
}

void clearScores() {
  memset(cur.hi, 0, sizeof(cur.hi));
  memset(cur.vs, 0, sizeof(cur.vs));
  cur.wdogResets = 0;
  memset(cur.wdogWhy, 0, sizeof(cur.wdogWhy));
  commit();
}

void clearScore(uint8_t slot) {
  if (slot >= MAX_GAMES || !cur.hi[slot]) return;
  cur.hi[slot] = 0;
  commit();
}

uint8_t watchdogResets() { return cur.wdogResets; }

void countWatchdogReset(uint32_t why) {
  if (cur.wdogResets == 255) return;  // saturated: no write, so a reset loop can't wear the flash
  cur.wdogResets++;
  cur.wdogWhy[0] = (uint8_t)why;
  cur.wdogWhy[1] = (uint8_t)(why >> 8);
  cur.wdogWhy[2] = (uint8_t)(why >> 16);
  commit();
}

uint32_t watchdogWhy() { return cur.wdogWhy[0] | (cur.wdogWhy[1] << 8) | ((uint32_t)cur.wdogWhy[2] << 16); }

static int8_t versusSlot(uint16_t tag) {
  for (uint8_t i = 0; i < VERSUS_SLOTS; i++) {
    if (tag && (uint16_t)(cur.vs[i][0] | (cur.vs[i][1] << 8)) == tag) return (int8_t)i;
  }
  return -1;
}

bool versus(uint16_t tag, uint8_t& mine, uint8_t& theirs) {
  int8_t i = versusSlot(tag);
  if (i < 0) {
    mine = theirs = 0;
    return false;
  }
  mine = cur.vs[i][2];
  theirs = cur.vs[i][3];
  return true;
}

void setVersus(uint16_t tag, uint8_t mine, uint8_t theirs) {
  if (!tag) return;
  int8_t i = versusSlot(tag);
  if (i >= 0 && cur.vs[i][2] == mine && cur.vs[i][3] == theirs) return;
  if (i < 0 && !mine && !theirs) return;  // nothing to keep yet
  uint8_t last = (uint8_t)(i < 0 ? VERSUS_SLOTS - 1 : i);  // the oldest goes, or this pair's old place
  memmove(cur.vs[1], cur.vs[0], (size_t)last * sizeof(cur.vs[0]));
  cur.vs[0][0] = (uint8_t)tag;
  cur.vs[0][1] = (uint8_t)(tag >> 8);
  cur.vs[0][2] = mine;
  cur.vs[0][3] = theirs;
  commit();
}

uint16_t hiScore(uint8_t gameIdx) {
  return gameIdx < MAX_GAMES ? cur.hi[gameIdx] : 0;
}

bool submitScore(uint8_t gameIdx, uint16_t score) {
  if (gameIdx >= MAX_GAMES || score <= cur.hi[gameIdx]) return false;
  cur.hi[gameIdx] = score;
  commit();
  return true;
}

}  // namespace save
