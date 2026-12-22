/*
 * kcapi.cpp — the KC API's calls on the system's functions, the table a game file reaches them
 * through (kcabi.h), the library (the game files in the flash, their records and saves), and the
 * adapter that runs a game file as a card (kcapi.h).
 *
 * RAM: one byte of its own (the selected game). What a game needs from the system while it runs (the loop's button
 * events, game time, a Slide, the two numbers, an effect list) is KcRun, at the pool's end
 * (KC_GAME_RAM onwards); the game's variables take the pool before it. Small constant tables are
 * put in flash by hand (KC_FLASH): GCC copies the small ones to RAM otherwise (-msmall-data-limit).
 */
#include "kcapi.h"

#if KC_API
#include "display.h"
#include "engine.h"
#include "gfx.h"
#include "hw.h"
#include "input.h"
#include "save.h"
#include "sound.h"
#include "sys.h"
#include "text.h"
#include "wall.h"

static_assert(KC_POOL_BYTES == POOL_BYTES, "kcabi.h's pool is engine.h's");
static_assert(KC_GAME_RAM % 8 == 0, "KcRun starts 8-aligned");

#ifdef KC_HOST
#define KC_FLASH
#else
#define KC_FLASH __attribute__((section(".rodata.kcapi")))
#endif

namespace kc {

#define KC_FX_SEGMENTS 8   // an effect up to 2 s: segments of up to 250 ms
#define KC_SEGMENT_MS 250
#define KC_TONE_MAX_MS 2000
#define KC_TWO_ID 29       // GameDef::twoId of a game file for two (TENNIS FOR TWO's is 28); its link game is linkGame()'s

struct KcRun {
  uint8_t pressed, released, repeated;  // this loop's events, taken once before loop()
  uint8_t result;                       // GAME_ON, or win() / lose()
  uint8_t held, heldBefore;             // two players: the buttons down, as the session hands them
  engine::Slide slide;
  uint32_t frames, ms;  // game time (stands still in the pause)
  int32_t sent, heard;  // two players: this board's number, the other's
  Sfx fx[KC_FX_SEGMENTS + 1];
};
static_assert(sizeof(KcRun) <= KC_RUN_BYTES, "KcRun outgrew its part of the pool (kcabi.h, KC_RUN_BYTES)");
static KcRun& R = *reinterpret_cast<KcRun*>(engine::pool + KC_GAME_RAM);

/* The selected game (select()): its 4 KB sector from KC_LIB_BASE. */
static uint8_t cur;

#ifdef KC_HOST
HostGame hostLib[8];
uint8_t hostGames;
static const KcGame* rawAt(uint32_t a) {
  for (uint8_t i = 0; i < hostGames; i++)
    if (hostLib[i].at == a) return hostLib[i].game;
  return nullptr;
}
uint32_t lengthAt(uint32_t a) {
  for (uint8_t i = 0; i < hostGames; i++)
    if (hostLib[i].at == a) return hostLib[i].length ? hostLib[i].length : 256;
  return 0;
}
#else
static const KcGame* rawAt(uint32_t a) { return reinterpret_cast<const KcGame*>(a); }
uint32_t lengthAt(uint32_t a) { return (uint32_t)((uintptr_t)rawAt(a)->end - a); }
static bool inPool(const void* p, uint32_t len) {
  uintptr_t a = (uintptr_t)p;
  return a >= KC_POOL_BASE && a + len <= KC_POOL_BASE + KC_GAME_RAM;
}
#endif
static const KcGame& G() { return *rawAt(KC_LIB_BASE + (uint32_t)cur * KC_LIB_ALIGN); }
/* A stock game's (format 2) extension, right after its KcGame. */
static const KcGameExt& X(const KcGame& g) { return *reinterpret_cast<const KcGameExt*>(&g + 1); }

/* ---- Lights: kc.h's five steps on the system's eight levels ---- */

static uint8_t level(uint8_t light) {
  switch (light) {
    case 0: return BR_OFF;
    case 1: return BR_LOW;
    case 2: return BR_MID;
    case 3: return BR_HIGH;
    default: return BR_MAX;
  }
}
static uint8_t lightOf(uint8_t lv) {
  return lv == 0 ? 0 : lv <= BR_LOW ? 1 : lv == BR_MID ? 2 : lv < BR_MAX ? 3 : 4;
}

/* ---- The library ---- */

/* A valid game file at a: the header as the menu needs it (no sum: cheap enough for every scan),
   every pointer inside the file or the pool, the name as GAME() allows. A damaged or half-written
   file (the installer writes the header's page last) is none. */
static bool valid(uint32_t a) {
  const KcGame* p = rawAt(a);
#ifdef KC_HOST
  if (!p) return false;
#endif
  const KcGame& g = *p;
  if (g.magic != KC_GAME_MAGIC || (g.format != 1 && g.format != 2) || g.api < 1 || g.api > KC_API_VERSION ||
      g.kind > KC_KIND_TWO)
    return false;
#ifndef KC_HOST
  const uint32_t len = (uint32_t)((uintptr_t)g.end - a);
  if ((uintptr_t)g.base != a || (uintptr_t)g.end <= a || len > KC_GAME_MAX || (uintptr_t)g.end > KC_LIB_END)
    return false;
  auto in = [a, len](const void* q) { return (uint32_t)((uintptr_t)q - a) < len; };
  if (g.format == 2) {  // a stock game: its own GameDef; its variables are the pool's and the keep area's, no starting values
    const KcGameExt& x = X(g);
    if (!in(x.def) || g.dataLoad != g.end) return false;
    const uint32_t ram = (uint32_t)((uintptr_t)x.ramEnd - (uintptr_t)x.ramStart);
    if (ram && ((uintptr_t)x.ramStart != KC_CODE_BASE || ram > KC_CODE_BYTES || (uintptr_t)x.ramLoad < a ||
                (uintptr_t)x.ramLoad + ram > (uintptr_t)g.end))
      return false;
  } else {
    if ((uintptr_t)g.dataStart != KC_POOL_BASE || g.dataEnd < g.dataStart || g.bssEnd < g.dataEnd ||
        !inPool(g.dataStart, (uint32_t)((uintptr_t)g.bssEnd - (uintptr_t)g.dataStart)))
      return false;
    uint32_t dataLen = (uint32_t)((uintptr_t)g.dataEnd - (uintptr_t)g.dataStart);
    if ((uint32_t)((uintptr_t)g.dataLoad - a) > len || (uintptr_t)g.dataLoad + dataLen > (uintptr_t)g.end)
      return false;  // (at the end itself when there are none)
    if (g.initEnd < g.initStart || (g.initStart != g.initEnd && (!in(g.initStart) || !in(g.initEnd - 1))))
      return false;
    if (!in((const void*)g.setup) || !in((const void*)g.loop) || (g.leave && !in((const void*)g.leave))) return false;
    if (!inPool(g.score, 2)) return false;
    if ((g.icon && !in(g.icon)) || (g.intro && !in(g.intro)) || (g.win && !in(g.win)) || (g.lose && !in(g.lose)))
      return false;
  }
  if (!in(g.name)) return false;
#endif
  for (uint8_t n = 0; n <= 16; n++) {
    char c = g.name[n];
    if (!c) return n > 0;
    if (!((c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == ' ')) return false;
  }
  return false;
}

/* The first valid game file at or after a (rounded up to a 4 KB boundary), looked for place by place. */
static uint32_t seekPlain(uint32_t a) {
  a = (a + KC_LIB_ALIGN - 1) & ~(KC_LIB_ALIGN - 1);
  if (a < KC_LIB_BASE) a = KC_LIB_BASE;
  for (; a < KC_LIB_END; a += KC_LIB_ALIGN)
    if (valid(a)) return a;
  return KC_LIB_END;
}

uint32_t spaceEnd(uint32_t a) { return (a + lengthAt(a) + KC_LIB_ALIGN - 1) & ~(KC_LIB_ALIGN - 1); }

/* With the stock games in the library (28 of them) the menu asks for the k-th game, its name, its icon and its kind
   many times a pass, and each ask walked the 80 places from the start (valid() reads the header's words from the
   flash): the board took 0.3 s to reach the menu. So the starts are found once (one bit a 4 KB place, 10 bytes of
   RAM) and again after the library changed (changed(): taking a game out, the link's erases and writes). The host
   looks again at every ask: its stand-in library changes under the tests' hands. */
static uint8_t starts[(KC_LIB_END - KC_LIB_BASE) / KC_LIB_ALIGN / 8];
static bool scanned;
static uint8_t ngames;

void changed() { scanned = false; }

static bool inSession();
static bool eraseFile(uint32_t a, uint32_t len);

/* The scan also drops the stock game files an update left behind. An update (the link's, or the drive's) writes the
   system and the stock games from KC_LIB_BASE to the new image's end and nothing past it: when the stock games
   shrink, the old copies of the last ones stay there (2026-12-06: DICE and LIFE twice in the menu). So a stock file
   (format 2) whose record slot an earlier stock file already has is a copy left behind (each stock game has its own
   slot, and the image's copies come first); so is one with a retired slot (save.h: a game taken out of the stock
   firmware, whose calls into the system may be gone). It is erased, its record and state kept, as LIB REMOVE KEEP
   does: they are the live copy's. The owner's own games (format 1) are never touched. In a two-player session (no
   flash writes with the radio on) it is only left out, and erased at the next scan. */
static void rescan() {
  memset(starts, 0, sizeof(starts));
  ngames = 0;
  uint64_t slots = SAVE_SLOTS_RETIRED;  // the slots a stock file may no longer take: retired, or met already
  for (uint32_t a = seekPlain(KC_LIB_BASE); a < KC_LIB_END;) {
    const uint32_t next = spaceEnd(a);  // past the game's own space
    const uint8_t s = rawAt(a)->format == 2 ? X(*rawAt(a)).slot : 0xFF;
    if (s < SAVE_SCORE_SLOTS && ((slots >> s) & 1)) {
      if (!inSession()) eraseFile(a, lengthAt(a));
    } else {
      if (s < SAVE_SCORE_SLOTS) slots |= 1ull << s;
      const uint32_t p = (a - KC_LIB_BASE) / KC_LIB_ALIGN;
      starts[p / 8] |= (uint8_t)(1u << (p % 8));
      ngames++;
    }
    a = seekPlain(next);
  }
  scanned = true;
}

static uint8_t pop8(uint8_t v) {
  v = (uint8_t)(v - ((v >> 1) & 0x55));
  v = (uint8_t)((v & 0x33) + ((v >> 2) & 0x33));
  return (uint8_t)((v + (v >> 4)) & 0x0F);
}

uint32_t seek(uint32_t a) {
#ifdef KC_HOST
  scanned = false;
#endif
  if (!scanned) rescan();
  a = (a + KC_LIB_ALIGN - 1) & ~(KC_LIB_ALIGN - 1);
  if (a < KC_LIB_BASE) a = KC_LIB_BASE;
  for (uint32_t p = (a - KC_LIB_BASE) / KC_LIB_ALIGN; KC_LIB_BASE + p * KC_LIB_ALIGN < KC_LIB_END; p++)
    if (starts[p / 8] & (1u << (p % 8))) return KC_LIB_BASE + p * KC_LIB_ALIGN;
  return KC_LIB_END;
}

#define EACH_GAME(a) for (uint32_t a = seek(KC_LIB_BASE); a < KC_LIB_END; a = seek(spaceEnd(a)))

/* The k-th game file's address (KC_LIB_END: none): the bitmap's bytes are skipped by their popcount (the menu asks
   for the k-th of 28 many times as it starts). */
static uint32_t nth(uint8_t k) {
  seek(KC_LIB_BASE);  // (the scan, if it is due)
  for (uint8_t b = 0; b < sizeof(starts); b++) {
    uint8_t c = pop8(starts[b]);
    if (k >= c) {
      k = (uint8_t)(k - c);
      continue;
    }
    for (uint8_t i = 0; i < 8; i++)
      if ((starts[b] >> i) & 1 && !k--) return KC_LIB_BASE + (uint32_t)(b * 8 + i) * KC_LIB_ALIGN;
  }
  return KC_LIB_END;
}

uint32_t addr(uint8_t k) { return nth(k); }

uint8_t count() {
  seek(KC_LIB_BASE);
  return ngames;
}

uint8_t tools() {
  uint8_t n = 0;
  EACH_GAME(a) n += rawAt(a)->kind == KC_KIND_TOOL;
  return n;
}

uint8_t tool(uint8_t i) {
  uint8_t k = 0;
  EACH_GAME(a) {
    if (rawAt(a)->kind == KC_KIND_TOOL && !i--) return k;
    k++;
  }
  return 0;
}

bool used(uint32_t a, uint32_t len) {
  EACH_GAME(g) {
    if (g < a + len && a < spaceEnd(g)) return true;
  }
  return false;
}

void select(uint8_t k) {
  cur = (uint8_t)((nth(k) - KC_LIB_BASE) / KC_LIB_ALIGN);
#ifndef KC_HOST
  const KcGame& g = G();
  if (g.format == 2 && X(g).ramEnd != X(g).ramStart)  // a stock game's hot code, into the code area (kcabi.h)
    memcpy(X(g).ramStart, X(g).ramLoad, (size_t)((uintptr_t)X(g).ramEnd - (uintptr_t)X(g).ramStart));
#endif
}

const char* nameAt(uint32_t a) { return rawAt(a)->name; }
uint8_t kindAt(uint32_t a) { return rawAt(a)->kind; }
const char* name(uint8_t k) { return nameAt(nth(k)); }

static uint32_t idOf(const KcGame& g) {
  uint32_t h = 2166136261u;
  for (const char* s = g.name; *s; s++) h = (h ^ (uint8_t)*s) * 16777619u;
  return h;
}
uint32_t id() { return idOf(G()); }
uint8_t linkGame() { return (uint8_t)(0x80 | (id() & 0x7F)); }

/* ---- The record and the save: one log a game (save.h, KC_LOGS) ---- */

/* A log's bytes (save.h, peekLog): this head, then the save's bytes. Read where they lie in the
   flash, never copied to the stack (the stack's floor): only the write builds its record. */
struct KeptHead {
  uint32_t id;
  uint16_t record;
  uint8_t len;  // the save's bytes after the head (0: none)
  uint8_t zero;
};
#define KC_SAVE_MAX 100
static_assert(sizeof(KeptHead) + KC_SAVE_MAX <= ITEM_MAX, "the KC API's log record outgrew ITEM_MAX");

/* The log holding game gid's record and save (h: its head in the flash), or KC_LOGS (h null). */
static uint8_t findKept(uint32_t gid, const KeptHead*& h) {
  for (uint8_t i = 0; i < KC_LOGS; i++) {
    uint8_t n;
    const KeptHead* k = (const KeptHead*)save::peekLog(i, n);
    if (k && n >= sizeof(KeptHead) && k->id == gid && k->len <= KC_SAVE_MAX && n >= sizeof(KeptHead) + k->len) {
      h = k;
      return i;
    }
  }
  h = nullptr;
  return KC_LOGS;
}
static const uint8_t* saveOf(const KeptHead* h) { return (const uint8_t*)(h + 1); }

static bool installed(uint32_t gid) {
  EACH_GAME(a) {
    if (idOf(*rawAt(a)) == gid) return true;
  }
  return false;
}

/* Game gid's record and save into its log, or (none yet) an empty one, or else one whose game is no
   longer in the library. With all of them in use by games still there, nothing is kept. */
static void storeKept(uint8_t log, uint32_t gid, uint16_t record, const void* data, uint8_t len) {
  for (uint8_t pass = 0; log >= KC_LOGS && pass < 2; pass++)
    for (uint8_t i = 0; i < KC_LOGS && log >= KC_LOGS; i++) {
      uint8_t n;
      const KeptHead* k = (const KeptHead*)save::peekLog(i, n);
      if (pass == 0 ? (!k || n < sizeof(KeptHead)) : !installed(k->id)) log = i;
    }
  const KeptHead h = {gid, record, len, 0};
  if (log < KC_LOGS) save::storeLog(log, &h, sizeof(h), data, len);
}

uint8_t slot(uint8_t k) {
  const KcGame& g = *rawAt(nth(k));
  return g.format == 2 ? X(g).slot : 0xFF;
}

uint16_t recordAt(uint32_t a) {
  if (seek(a) != a) return 0;  // no game file there
  if (rawAt(a)->format == 2) return X(*rawAt(a)).slot == 0xFF ? 0 : save::hiScore(X(*rawAt(a)).slot);  // a stock game: its slot
  const KeptHead* h;
  findKept(idOf(*rawAt(a)), h);
  return h ? h->record : 0;
}
uint16_t record(uint8_t k) { return recordAt(nth(k)); }

uint16_t record() {
  const KeptHead* h;
  findKept(id(), h);
  return h ? h->record : 0;
}

bool submitScore(uint16_t score) {
  const KeptHead* h;
  const uint32_t gid = id();
  uint8_t log = findKept(gid, h);
  if (score == 0 || score <= (h ? h->record : 0)) return false;
  storeKept(log, gid, score, h ? saveOf(h) : nullptr, h ? h->len : 0);
  return true;
}

void clearRecords() {
  for (uint8_t i = 0; i < KC_LOGS; i++) {
    uint8_t n;
    const KeptHead* k = (const KeptHead*)save::peekLog(i, n);
    if (!k || n < sizeof(KeptHead) || !k->record || n < sizeof(KeptHead) + k->len) continue;
    storeKept(i, k->id, 0, saveOf(k), k->len);
  }
}

bool erase(uint32_t a, uint32_t len) {
  const uint32_t end = a + len;
  for (uint32_t p = a; p < end;) {
    /* a whole 4 KB sector in one command (16 pages in one 16 ms erase); the pages one by one for the rest, and for
       a sector the chip didn't take (the command read idle at once: boot/flash.cpp) */
    const bool sector = p % KC_LIB_ALIGN == 0 && end - p >= KC_LIB_ALIGN;
    if (sector) {
      const int32_t busy = hw::libEraseSector(p);
      if (busy < 0) return false;
      if (busy > 0) {
        p += KC_LIB_ALIGN;
        hw::watchdogFeed();
        continue;
      }
    }
    for (const uint32_t stop = sector ? p + KC_LIB_ALIGN : p + 256; p < stop; p += 256) {
      const bool ok = hw::libErase(p);
      if (!ok) return false;
      hw::watchdogFeed();
    }
  }
  return true;
}

/* A game file's bytes erased, the header's page first: from there on it is no game. Its record and save untouched. */
static bool eraseFile(uint32_t a, uint32_t len) {
  const bool ok = erase(a, len);
  changed();
#ifdef KC_HOST
  for (uint8_t i = 0; i < hostGames; i++)  // a game erased is no game: its host stand-in goes too
    if (hostLib[i].at == a) hostLib[i] = hostLib[--hostGames];
#endif
  return ok;
}

bool remove(uint32_t a, bool keep) {
  if (a >= KC_LIB_END || seek(a) != a) return false;  // seek() answers KC_LIB_END for "none"
  const uint32_t gid = idOf(*rawAt(a)), end = a + lengthAt(a);
  const bool stockFile = rawAt(a)->format == 2;  // a stock game's slot and state, read before the erase
  const uint8_t stockSlot = stockFile ? X(*rawAt(a)).slot : 0xFF;
  const uint16_t stockTag = stockFile ? X(*rawAt(a)).stateTag : 0;
  const uint8_t stockItem = stockFile ? X(*rawAt(a)).item : 0xFF;
  const bool ok = eraseFile(a, end - a);
  if (!keep) {
    if (stockFile) {  // a stock game: its record in the stock saves, its saved state
      if (stockSlot != 0xFF) save::clearScore(stockSlot);
      if (stockTag) save::clearState(stockTag);
      if (stockItem < ITEMS) save::storeItem(stockItem, nullptr, 0);  // its progress (PALACE's)
      else if (stockItem != 0xFF) save::clearScore((uint8_t)(stockItem - SAVE_MARK));  // or its mark (LEAP's)
    } else {
      const KeptHead* h;
      uint8_t log = findKept(gid, h);
      if (log < KC_LOGS) save::storeLog(log, nullptr, 0, nullptr, 0);
    }
  }
  return ok;
}

static void saveBytes(const void* data, uint8_t len) {
  if (inSession()) return;  // no flash writes with the radio on (engine.h, "Two players")
  if (len > KC_SAVE_MAX) len = KC_SAVE_MAX;
  const KeptHead* h;
  const uint32_t gid = id();
  uint8_t log = findKept(gid, h);
  storeKept(log, gid, h ? h->record : 0, data, len);
}

static uint8_t loadBytes(void* data, uint8_t len) {
  const KeptHead* h;
  if (findKept(id(), h) >= KC_LOGS || !h->len || h->len != len) return 0;
  memcpy(data, saveOf(h), len);
  return 1;
}

static void forgetSave() {
  if (inSession()) return;
  const KeptHead* h;
  const uint32_t gid = id();
  uint8_t log = findKept(gid, h);
  if (log >= KC_LOGS || !h->len) return;
  storeKept(log, gid, h->record, nullptr, 0);
}

/* ---- The round ---- */

static void win() {
  if (R.result == GAME_ON) R.result = GAME_WIN;
}
static void lose() {
  if (R.result == GAME_ON) R.result = GAME_LOSE;
}
static uint16_t recordNow() { return record(); }
static void keepAwake(uint8_t on) { engine::keepAwake = on; }

/* ---- The screen ---- */

static inline void put(int16_t x, int16_t y, uint8_t lv) {
  if ((uint16_t)x < MATRIX_W && (uint16_t)y < MATRIX_H) display::fb[x * MATRIX_H + y] = lv;
}

static void clear() { gfx::clear(); }
static void fillScreen(uint8_t light) { gfx::fillAll(level(light)); }
static void drawPixel(int16_t x, int16_t y, uint8_t light) { put(x, y, level(light)); }
static uint8_t getPixel(int16_t x, int16_t y) {
  if ((uint16_t)x >= MATRIX_W || (uint16_t)y >= MATRIX_H) return 0;
  return lightOf(display::fb[x * MATRIX_H + y]);
}

/* Bresenham on whole ints; points off the screen are only skipped, so a line from far outside
   still lands where it should. Clipped to a box round the screen first, so it never runs long. */
static void drawLine(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t light) {
  uint8_t lv = level(light);
  int32_t dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y0 - y1 : y1 - y0;
  int32_t sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
  int32_t x = x0, y = y0;
  bool was = false;  // it has crossed the screen: a straight line never comes back
  for (;;) {
    bool on = (uint32_t)x < MATRIX_W && (uint32_t)y < MATRIX_H;
    if (on) display::fb[x * MATRIX_H + y] = lv;
    else if (was) return;
    was = was || on;
    if (x == x1 && y == y1) return;
    int32_t e2 = 2 * e;
    if (e2 >= dy) {
      e += dy;
      x += sx;
    }
    if (e2 <= dx) {
      e += dx;
      y += sy;
    }
  }
}

static void fillRect(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t light) {
  if (w <= 0 || h <= 0) return;
  int32_t x0 = x < 0 ? 0 : x, y0 = y < 0 ? 0 : y;
  int32_t x1 = (int32_t)x + w, y1 = (int32_t)y + h;
  if (x1 > MATRIX_W) x1 = MATRIX_W;
  if (y1 > MATRIX_H) y1 = MATRIX_H;
  uint8_t lv = level(light);
  for (int32_t i = x0; i < x1; i++)
    for (int32_t j = y0; j < y1; j++) display::fb[i * MATRIX_H + j] = lv;
}

static void drawRect(int16_t x, int16_t y, int16_t w, int16_t h, uint8_t light) {
  if (w <= 0 || h <= 0) return;
  fillRect(x, y, w, 1, light);
  fillRect(x, (int16_t)(y + h - 1), w, 1, light);
  fillRect(x, y, 1, h, light);
  fillRect((int16_t)(x + w - 1), y, 1, h, light);
}

/* A circle by its distance: the pixels whose centre lies within half a pixel of the radius
   (the outline) or inside it (filled). Only the part on the screen is looked at. */
static void circle(int16_t cx, int16_t cy, int16_t r, uint8_t light, bool fill) {
  if (r < 0) return;
  uint8_t lv = level(light);
  int32_t rr = (int32_t)r * r;
  for (int16_t x = 0; x < MATRIX_W; x++) {
    int32_t dx = x - cx;
    if (dx > r || -dx > r) continue;
    for (int16_t y = 0; y < MATRIX_H; y++) {
      int32_t dy = y - cy;
      if (dy > r || -dy > r) continue;
      int32_t d = dx * dx + dy * dy;
      if (fill ? d <= rr : (d - rr <= r && rr - d <= r)) display::fb[x * MATRIX_H + y] = lv;
    }
  }
}
static void drawCircle(int16_t x, int16_t y, int16_t r, uint8_t light) { circle(x, y, r, light, false); }
static void fillCircle(int16_t x, int16_t y, int16_t r, uint8_t light) { circle(x, y, r, light, true); }

/* A picture as text (kc.h, drawImage): '.' and ' ' leave what is there, '0' to '4' a step, '#'
   FULL; light (not 0xFF) draws every lit character at that step. */
static void drawImage(int16_t x, int16_t y, int16_t width, const char* p, uint8_t light) {
  if (!p || width <= 0) return;
  int16_t cx = 0, cy = 0;
  for (; *p; p++) {
    char c = *p;
    int8_t step = c == '#' ? 4 : (c >= '0' && c <= '4') ? (int8_t)(c - '0') : -1;
    if (step >= 0) {
      if (light != 0xFF && step) step = (int8_t)light;
      put((int16_t)(x + cx), (int16_t)(y + cy), level((uint8_t)step));
    }
    if (++cx == width) {
      cx = 0;
      if (++cy + y >= MATRIX_H) return;  // the rest is below the screen
    }
  }
}

static void drawChar(int16_t x, char c, uint8_t light) {
  if (x < -8 || x >= MATRIX_W) return;
  text::drawCharAt(c, (int8_t)x, level(light));
}

static int16_t drawText(int16_t x0, const char* t, uint8_t light) {
  int32_t x = x0;
  if (t)
    for (; *t && x < 32767; t++) {
      uint8_t w = text::charWidth(*t);
      if (!w) continue;
      if (x > -8 && x < MATRIX_W) drawChar((int16_t)x, *t, light);
      x += w + 1;
    }
  return (int16_t)(x > 32767 ? 32767 : x);
}

static void drawNumber(int16_t xRight, int16_t y, uint16_t n, uint8_t light) {
  if (xRight < 0 || xRight > 40 || y <= -5 || y >= MATRIX_H) return;  // all of it off the screen (5 digits at most)
  gfx::number((int8_t)xRight, (int8_t)y, n, level(light));
}

/* scroll(): the engine's scroller (any button skips), but B + A held leaves the scroll without
   taking the exit from the round, which then sees it and leaves too. */
static void scrollRun() {
  uint32_t last = millis(), from = last;
  input::flush();
  while (text::active()) {
    input::poll();
    if (input::exitFrozen()) break;
    if (input::pressed(BTN_ALL)) break;
    if (millis() - last >= TEXT_STEP_MS) {
      last += TEXT_STEP_MS;
      text::step();
    }
  }
  text::stop();
  input::pressed(BTN_ALL);
  gfx::clear();
  display::flush();
  R.ms += millis() - from;  // the game waited: its time went on (as delay())
}
static void scroll(const char* t) {
  if (!t) return;
  gfx::clear();
  display::flush();
  text::startP(t);
  scrollRun();
}
static void scrollNumber(uint16_t n) {
  char num[6];
  utoa(n, num, 10);
  gfx::clear();
  display::flush();
  text::startR(num, BR_MAX);
  scrollRun();
}

/* Bright for dark: each lit step becomes its opposite (DIM <-> FULL, MEDIUM <-> BRIGHT). */
static void invertScreen() {
  for (uint8_t i = 0; i < MATRIX_W * MATRIX_H; i++) {
    uint8_t lv = display::fb[i];
    if (lv) display::fb[i] = level((uint8_t)(5 - lightOf(lv)));
  }
}

static void shiftScreen(int16_t dx, int16_t dy) {
  if (dx <= -MATRIX_W || dx >= MATRIX_W || dy <= -MATRIX_H || dy >= MATRIX_H) {
    gfx::clear();
    return;
  }
  gfx::shift((int8_t)dx, (int8_t)dy);
}

/* ---- The buttons: this loop's events (frame() takes them before loop()) ---- */

static uint8_t pressed(uint8_t b) { return (R.pressed & b) != 0; }
static uint8_t released(uint8_t b) { return (R.released & b) != 0; }
/* In a session the buttons come from the session (the host's a little late, as the other
   player's are), so held() is the session's too. */
#if KC_RADIO
static bool inSession() { return engine::twoCur != nullptr; }
#else
static bool inSession() { return false; }
#endif
static uint8_t heldNow(uint8_t b) { return inSession() ? (R.held & b) : input::held(b); }
static uint8_t held(uint8_t b) { return heldNow(b) != 0; }
static uint8_t repeated(uint8_t b) { return (R.repeated & b) != 0; }
static uint16_t heldTime(uint8_t b) {
  for (uint8_t i = 0; i < 6; i++)
    if (b & (1 << i)) return input::heldMs((uint8_t)(1 << i));  // the lowest one named
  return 0;
}
static int8_t slide(uint16_t everyMs) {
  if (everyMs < FRAME_MS) everyMs = FRAME_MS;
  return engine::slideFrom(R.slide, R.pressed & BTN_LEFT, R.pressed & BTN_RIGHT, heldNow(BTN_LEFT),
                           heldNow(BTN_RIGHT), 120, everyMs);
}

/* ---- Time, chance ---- */

static uint32_t gameMillis() { return R.ms; }
static uint32_t gameFrames() { return R.frames; }
static void delayMs(uint16_t ms) {
  if (ms > 5000) ms = 5000;
  display::flush();
  engine::wait(ms);
  R.ms += ms;
}
static int32_t randomIn(int32_t lo, int32_t hi) { return hi > lo ? (int32_t)::random((long)lo, (long)hi) : lo; }

/* ---- Sound ---- */

static uint16_t hz(uint16_t h) { return h < 50 ? 50 : h > 20000 ? 20000 : h; }

/* An effect of up to 2 s as segments of up to 250 ms in KcRun (sound.h's effects take 255 ms a
   segment), the pitch carried from one to the next. */
static void effect(uint16_t from, uint16_t to, uint16_t ms, uint8_t kind) {
  if (!ms) return;
  if (ms > KC_TONE_MAX_MS) ms = KC_TONE_MAX_MS;
  from = hz(from), to = hz(to);
  sound::forget(R.fx, sizeof(R.fx));  // the one playing from it, if any, stops first
  uint8_t n = (uint8_t)((ms + KC_SEGMENT_MS - 1) / KC_SEGMENT_MS);
  uint16_t done = 0;
  for (uint8_t i = 0; i < n; i++) {
    uint16_t len = (uint16_t)(ms - done > KC_SEGMENT_MS ? KC_SEGMENT_MS : ms - done);
    int32_t a = from + ((int32_t)to - from) * done / ms;
    done = (uint16_t)(done + len);
    int32_t b = from + ((int32_t)to - from) * done / ms;
    R.fx[i] = {(uint16_t)a, (uint16_t)b, (uint8_t)len, kind};
  }
  R.fx[n] = {0, 0, 0, 0};
  sound::sfx(R.fx);
}
static void tone(uint16_t h, uint16_t ms) { effect(h, h, ms, SFX_TONE); }
static void sweep(uint16_t a, uint16_t b, uint16_t ms) { effect(a, b, ms, SFX_TONE); }
static void noise(uint16_t h, uint16_t ms) { effect(h, h, ms, SFX_NOISE); }
static void play(const char* m) {
  if (m) sound::melody(m);
}
static uint8_t playing() { return sound::busy(); }
static void stopSound() { sound::stop(); }
static void noteOn(uint16_t h) { sound::holdHz(hz(h)); }
static void noteOff() { sound::release(); }

/* ---- Two players (engine_two.cpp runs the session; the numbers go with each frame) ---- */

static uint8_t player() {
#if KC_RADIO
  if (engine::twoCur) return engine::twoHost() ? 1 : 2;
#endif
  return 1;
}
static void send(int32_t n) { R.sent = n; }
static int32_t received() { return R.heard; }

/* ---- The clock ---- */

static uint8_t clockIsSet() { return wall::isSet(); }
static uint8_t clockPart(uint8_t which) {
  if (!wall::isSet()) return 0;
  wall::Date d;
  wall::split(wall::now(), d);
  return which == 0 ? d.hour : which == 1 ? d.minute : d.second;
}
static uint8_t hour() { return clockPart(0); }
static uint8_t minute() { return clockPart(1); }
static uint8_t second() { return clockPart(2); }

static void* memcpyApi(void* d, const void* s, size_t n) { return memcpy(d, s, n); }
static void* memsetApi(void* d, int c, size_t n) { return memset(d, c, n); }
static void* memmoveApi(void* d, const void* s, size_t n) { return memmove(d, s, n); }

/* ---- The table ---- */

#if KC_STOCK_LIB && !defined(KC_HOST)
#include "stockabi.h"  // build/: KC_STOCK_COUNT and kc_stock_table, from tools/stock_abi.py (src/stockabi.txt)
#endif
extern "C" const KcApi kc_api_table = {
    KC_API_VERSION, KC_API_ENTRIES,
    win, lose, recordNow, keepAwake,
    clear, fillScreen, drawPixel, getPixel, drawLine, drawRect, fillRect, drawCircle, fillCircle, drawImage,
    drawChar, drawText, drawNumber, scroll, scrollNumber, invertScreen, shiftScreen,
    pressed, released, held, repeated, heldTime, slide,
    gameMillis, gameFrames, delayMs, randomIn,
    tone, sweep, noise, play, playing, stopSound, noteOn, noteOff,
    saveBytes, loadBytes, forgetSave,
    player, send, received,
    clockIsSet, hour, minute, second,
    memcpyApi, memsetApi, memmoveApi,
#if KC_STOCK_LIB && !defined(KC_HOST)
    kc_stock_table, KC_STOCK_COUNT,
#else
    nullptr, 0,
#endif
};
#ifndef KC_HOST
/* KC_API_PTR (0x4120, right after the image header): tools/boot_ld.py puts the section there. */
extern "C" __attribute__((used, retain, section(".kc_api"))) const KcApi* const kc_api_ptr = &kc_api_table;
#endif

/* ---- The adapter: the slot's game as a card ---- */

static void leaveGame() {
  if (G().leave) G().leave();
}

static void reset() {
  const KcGame& g = G();
  /* The variables as written in the file, as if the board had just been switched on. */
  uint32_t dataLen = (uint32_t)((uintptr_t)g.dataEnd - (uintptr_t)g.dataStart);
  memcpy(g.dataStart, g.dataLoad, dataLen);
  memset(g.dataEnd, 0, (uintptr_t)g.bssEnd - (uintptr_t)g.dataEnd);
  memset(&R, 0, sizeof(R));
  for (void (*const* f)(void) = g.initStart; f < g.initEnd; f++) (*f)();
  if (g.leave) engine::onLeave = leaveGame;
  g.setup();
  if (g.intro && g.intro[0]) sound::melody(g.intro);
}

/* This loop's events, taken once: pressed() and the rest give the same answer however often
   loop() asks, and a press quicker than a loop is never lost (input:: latches it). */
static void takeEvents() {
  R.pressed = R.released = R.repeated = 0;
  for (uint8_t b = 1; b < 0x40; b <<= 1) {
    if (input::pressed(b)) R.pressed |= b;
    if (input::released(b)) R.released |= b;
    if (input::repeated(b)) R.repeated |= b;
  }
}

#if KC_RADIO
/* A frame of a session (engine_two.cpp): this board's buttons from the session (it has taken
   input's presses), the other board's number in, loop(), this board's number out. Once the match
   has ended here (win() or lose()) loop() stops; the number still goes out while the engine
   lets the other board hear the news. */
static uint8_t sessionFrame(const KcGame& g) {
  const engine::Pad& me = engine::twoPad(0);
  R.heldBefore = R.held;
  R.held = me.held;
  R.pressed = R.repeated = me.pressed;
  R.released = (uint8_t)(R.heldBefore & ~R.held);
  const uint8_t* d = nullptr;
  uint8_t n = 0;
  if (engine::twoHost()) engine::twoGuestIn(d, n);
  else engine::twoIn(d, n);
  if (d && n >= 4) memcpy(&R.heard, d, 4);
  if (R.result == GAME_ON) {
    g.loop();
    R.frames++;
    R.ms += FRAME_MS;
  }
  if (engine::twoHost()) engine::twoOut((const uint8_t*)&R.sent, 4);
  else engine::twoGuestOut((const uint8_t*)&R.sent, 4);
  return R.result;
}
#endif

static uint8_t frame() {
  const KcGame& g = G();
#if KC_RADIO
  if (inSession()) return sessionFrame(g);
#endif
  takeEvents();
  g.loop();
  R.frames++;
  R.ms += FRAME_MS;
  engine::score = *g.score;
  return R.result;
}

static const char LBL_SCORE[] = "SCORE ";

static const GameDef DEF_GAME = {reset, frame, nullptr, LBL_SCORE, nullptr, nullptr, nullptr, nullptr, GF_KC, 0};
static const GameDef DEF_TOOL = {reset, frame, nullptr, LBL_SCORE, nullptr, nullptr, nullptr, nullptr,
                                GF_KC | GF_SCORELESS | GF_TOOL, 0};
static const GameDef DEF_TWO = {reset, frame, nullptr, LBL_SCORE, nullptr, nullptr, nullptr, nullptr, GF_KC | GF_TWO,
                                KC_TWO_ID};

const GameDef& def(uint8_t k) {
  const KcGame& g = *rawAt(nth(k));
  if (g.format == 2) return *(const GameDef*)X(g).def;  // a stock game: its own
  uint8_t kind = g.kind;
  return kind == KC_KIND_TOOL ? DEF_TOOL : kind == KC_KIND_TWO ? DEF_TWO : DEF_GAME;
}

void endTune(bool won) {
  const char* t = won ? G().win : G().lose;
  if (t && t[0]) sound::melody(t);
  else sound::cue(won ? sound::CUE_WIN : sound::CUE_LOSE);
}

const uint16_t* icon(uint8_t k, uint16_t rows[MATRIX_H]) {
  memset(rows, 0, MATRIX_H * sizeof(uint16_t));
  const KcGame& g = *rawAt(nth(k));
  if (g.format == 2) return ((const GameDef*)X(g).def)->icon;  // a stock game's: the packed rows the menu draws
  const char* p = g.icon;
  if (p && p[0]) {
    for (uint8_t i = 0; i < 11 * 12 && p[i]; i++) {
      char c = p[i];
      if (c == '#' || (c >= '1' && c <= '4')) rows[i / 12] |= (uint16_t)(1u << (i % 12));
    }
    return rows;
  }
  /* No ICON: the name's first letter, as text draws it (rows 2..8), across the middle. */
  const uint8_t* gl = text::glyphOf(g.name[0]);
  if (!gl) return rows;
  uint8_t w = gl[0], x0 = (uint8_t)((MATRIX_W - w) / 2);
  for (uint8_t col = 0; col < w; col++)
    for (uint8_t b = 0; b < 7; b++)
      if (gl[1 + col] & (1 << b)) rows[2 + b] |= (uint16_t)(1u << (x0 + col));
  return rows;
}

}  // namespace kc
#endif
