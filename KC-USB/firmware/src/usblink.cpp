/*
 * usblink.cpp — the stock firmware's USB link to the page (usblink.h).
 */
#include "usblink.h"

#if KC_USB_LINK

#include <string.h>

#include "board.h"
#include "display.h"
#include "engine.h"
#include "gfx.h"
#include "hw.h"
#include "input.h"
#include "kcboot.h"
#include "radio.h"
#include "save.h"
#include "sound.h"
#include "timers.h"
#include "usbcdc.h"
#include "version.h"
#include "wall.h"
#include "kcapi.h"
#if KC_PICTURES
#include "pictures.h"
#endif

namespace usblink {

/* The link's state in one byte (RAM is the stack's: stack.h). */
static struct {
  bool up : 1;         // the port is started
  bool playing : 1;    // in a round: commands answered "err busy"
  bool serving : 1;    // in session(): poll() leaves the port alone
  bool busyChars : 1;  // a line being answered "err busy" has characters so far
  bool skipLine : 1;   // a round ended in the middle of a line: its rest is thrown away too
  uint8_t owedBusy : 3;  // "err busy" replies not yet sent (the endpoint was busy)
} f;

bool up() { return f.up; }

#ifdef KC_HOST
bool hostOn;
void hostReset() {
  f = {};
  hostOn = false;
}
#endif

#define BLINK_MS 500       // the connected picture's light, idle
#define FLASH_MS 120       // and lit full this long at each command
#define LEAVE_US_MS 300    // off the bus this long before a reset, so the computer sees the port go
#define FIRST_LINE_MS 300  // a first line whose end never comes this long after its last byte: not the page
#define SEND_TRIES 2000    // a packet waits for the endpoint this many times 10 us (20 ms), then the reply is dropped

/* The reply in a round, from RAM (the USB block reads RAM only). */
static const char BUSY[] = "err busy\n";

/* ------------------------------------------------------------------ *
 *  Outside a session: the port's life, and "busy" in a round          *
 * ------------------------------------------------------------------ */

static void portOn() {
  usbcdc::begin();
  f.up = true;
  f.owedBusy = 0;
  f.busyChars = f.skipLine = false;
}

static void portOff() {
  usbcdc::end();
  f.up = false;
  f.owedBusy = 0;
  f.busyChars = f.skipLine = false;
}

/* In a round: every byte read and thrown away, every line that had any
   answered "err busy" (sendBusy()). */
static void takeBusy() {
  int c;
  while ((c = usbcdc::read()) >= 0) {
    if (c == '\n' || c == '\r') {
      if (f.busyChars && f.owedBusy < 7) f.owedBusy++;
      f.busyChars = false;
    } else {
      f.busyChars = true;
    }
  }
}

/* The "err busy" replies owed, one try a pass: the round never waits for
   the host. */
static void sendBusy() {
  if (!usbcdc::configured()) f.owedBusy = 0;  // nobody there
  else if (usbcdc::reply(BUSY, sizeof(BUSY) - 1)) f.owedBusy--;  // else the endpoint is busy: at the next pass
}

void poll() {
#ifdef KC_HOST
  if (!hostOn) return;
#endif
  bool vbus = hw::vbus();
  if (vbus != f.up) {
    if (vbus) portOn();
    else portOff();
  }
  if (!f.up || f.serving) return;
  if (f.playing) takeBusy();
  if (f.owedBusy) sendBusy();
}

void off() {
  if (f.up) portOff();
}

bool wanted() { return f.up && !f.serving && !f.playing && usbcdc::available() > 0; }

void setPlaying(bool on) {
  if (f.playing && !on && f.busyChars) f.skipLine = true;  // the rest of that line isn't a command either
  f.playing = on;
  f.busyChars = false;
}

/* ------------------------------------------------------------------ *
 *  The session                                                        *
 * ------------------------------------------------------------------ */

struct Session {
  char line[LINK_LINE_MAX + 1];
  uint16_t len;
  bool tooLong;
  alignas(4) uint8_t pkt[2][64];  // the reply, a packet at a time: one filled while the other goes
  uint8_t cur, pktLen;
  bool lastFull;    // the reply's last packet was a full one: a zero-length one ends it
  bool deaf;        // a packet wasn't taken: the rest of this reply is dropped
  bool dirty;       // the save area was erased or written: the board starts again at the end
  uint8_t states;   // usbcdc::lineStates() last seen
  const char* parse;  // where the command's parse is
  uint32_t lastByteAt;  // when a byte last came
  uint32_t blinkAt, flashAt;
  bool lit, flashing;
  uint8_t buf[ITEM_MAX];
  alignas(4) uint8_t words[LINK_SAVES_LINE];
};
GAME_POOL_AS(Session, S);

/* ---- the reply ---- */

/* The endpoint free (the last packet taken), waiting up to 20 ms, looking every 10 us. */
static bool waitFree() {
  for (uint16_t i = 0; i < SEND_TRIES; i++) {
    if (usbcdc::canSend()) return true;
    if (!usbcdc::configured()) return false;
    delayMicroseconds(10);
  }
  return false;
}

/* The packet goes from its buffer, and the next is filled in the other: the
   one filled before was taken, since this waited for it. */
static void queue(uint8_t n) {
  if (!S.deaf && !(waitFree() && usbcdc::send(S.pkt[S.cur], n))) S.deaf = true;
  S.cur ^= 1;
  hw::watchdogFeed();
}

static void sendPacket() {
  S.lastFull = S.pktLen == sizeof(S.pkt[0]);
  queue(S.pktLen);
  S.pktLen = 0;
}

static void put(char c) {
  S.pkt[S.cur][S.pktLen++] = (uint8_t)c;
  if (S.pktLen == sizeof(S.pkt[0])) sendPacket();
}

/* n bytes at once: copied a packet's room at a time (memcpy runs from RAM). */
static void put(const char* s, uint16_t n) {
  while (n) {
    uint8_t room = (uint8_t)(sizeof(S.pkt[0]) - S.pktLen);
    uint8_t k = n < room ? (uint8_t)n : room;
    memcpy(&S.pkt[S.cur][S.pktLen], s, k);
    S.pktLen = (uint8_t)(S.pktLen + k);
    s += k;
    n = (uint16_t)(n - k);
    if (S.pktLen == sizeof(S.pkt[0])) sendPacket();
  }
}

static void put(const char* s) { put(s, (uint16_t)strlen(s)); }

static const char HEX[] = "0123456789ABCDEF";

/* Bytes as hex into out (two characters each): one tight loop, the code is in
   flash and a call a character cost SAVES a second (simulator, 2026-11-25). */
static char* hexInto(char* out, const uint8_t* b, uint16_t n) {
  for (uint16_t i = 0; i < n; i++) {
    *out++ = HEX[b[i] >> 4];
    *out++ = HEX[b[i] & 15];
  }
  return out;
}

static void putNum(uint32_t v) {
  char tmp[10];
  uint8_t n = 0;
  do {
    tmp[n++] = (char)('0' + v % 10);
    v /= 10;
  } while (v);
  while (n) put(tmp[--n]);
}

static void putHex(uint32_t v, uint8_t digits) {
  while (digits--) put(HEX[(v >> (4 * digits)) & 15]);
}

static void putBytes(const uint8_t* b, uint16_t n) {
  char t[2 * LINK_SAVES_LINE];
  while (n) {
    uint16_t k = n < LINK_SAVES_LINE ? n : LINK_SAVES_LINE;
    put(t, (uint16_t)(hexInto(t, b, k) - t));
    b += k;
    n = (uint16_t)(n - k);
  }
}

/* The reply is over: what is left goes, a short packet ends the transfer
   (the Mac's CDC driver hands data on only then), or a zero-length one
   after a full packet. One transfer a reply: a long one (SAVES) streams
   in full packets. */
static void endReply() {
  if (S.pktLen) sendPacket();
  else if (S.lastFull) queue(0);
  S.lastFull = S.deaf = false;
}

/* Before the pool goes back to the games or the board resets: the last
   packet taken (it is sent from the pool), or given up. */
static void lastOut() {
  if (!waitFree()) usbcdc::drop();
}

static void say(const char* s) {
  put(s);
  put('\n');
  endReply();
}

/* ---- the connected picture: a screen on its stand, its light blinking ----
   Bright levels only: each USB packet's interrupt holds the scan off ~36 us
   (it runs from flash, and nothing nests: start.S), which
   on a dim LED's few tens of us a frame is half its light again, a twinkle
   while data flows (simulator, 2026-11-25: up to 58 % in a frame at BR_LOW);
   at BR_HIGH and BR_MAX it is a few per cent. */

static void draw() {
  gfx::clear();
  gfx::rect(1, 1, 10, 7, BR_HIGH);
  gfx::fillRect(5, 8, 2, 1, BR_HIGH);
  gfx::hline(3, 8, 9, BR_HIGH);
  uint8_t v = S.flashing || S.lit ? BR_MAX : BR_OFF;
  gfx::hline(3, 4, 5, v);  // the light: a cursor on the screen
  display::flush();
}

static void show() {
  display::setFade(256);
  S.lit = true;
  S.flashing = false;
  S.blinkAt = millis();
  draw();
}

static void flash() {
  S.flashing = true;
  S.flashAt = millis();
  draw();
}

static void animate() {
  uint32_t now = millis();
  if (S.flashing && now - S.flashAt >= FLASH_MS) {
    S.flashing = false;
    S.lit = true;
    S.blinkAt = now;
    draw();
  } else if (!S.flashing && now - S.blinkAt >= BLINK_MS) {
    S.lit = !S.lit;
    S.blinkAt = now;
    draw();
  }
}

/* ---- the line ---- */

enum : uint8_t { NONE, LINE, TOO_LONG };

/* A whole line from the ring into S.line (its end taken too; empty lines
   skipped), or NONE while it isn't all there yet. */
static uint8_t takeLine() {
  for (;;) {
    int c = usbcdc::read();
    if (c < 0) break;
    S.lastByteAt = millis();
    if (c != '\n' && c != '\r') {
      if (f.skipLine) continue;
      if (S.len < LINK_LINE_MAX) S.line[S.len++] = (char)c;
      else S.tooLong = true;
      continue;
    }
    if (f.skipLine) {
      f.skipLine = false;
      S.len = 0;
      continue;
    }
    if (!S.len && !S.tooLong) continue;
    S.line[S.len] = 0;
    uint8_t r = S.tooLong ? TOO_LONG : LINE;
    S.len = 0;
    S.tooLong = false;
    return r;
  }
  return NONE;
}

/* ---- arguments (S.parse: where the parse is) ---- */

static bool word(const char* w) {
  const char* p = S.parse;
  while (*w && *p == *w) p++, w++;
  if (*w || (*p && *p != ' ')) return false;
  S.parse = p;
  return true;
}

static void spaces() {
  while (*S.parse == ' ') S.parse++;
}

static bool atEnd() {
  spaces();
  return !*S.parse;
}

static bool decimal(uint32_t& v) {
  spaces();
  if (*S.parse < '0' || *S.parse > '9') return false;
  uint64_t x = 0;
  while (*S.parse >= '0' && *S.parse <= '9') {
    x = x * 10 + (uint32_t)(*S.parse++ - '0');
    if (x > 0xFFFFFFFFu) return false;
  }
  v = (uint32_t)x;
  return !*S.parse || *S.parse == ' ';
}

static int8_t nibble(char c) {
  if (c >= '0' && c <= '9') return (int8_t)(c - '0');
  if (c >= 'a' && c <= 'f') return (int8_t)(c - 'a' + 10);
  if (c >= 'A' && c <= 'F') return (int8_t)(c - 'A' + 10);
  return -1;
}

static bool hexNum(uint32_t& v) {
  spaces();
  uint8_t digits = 0;
  v = 0;
  for (; *S.parse && *S.parse != ' '; S.parse++, digits++) {
    int8_t d = nibble(*S.parse);
    if (d < 0 || digits >= 8) return false;
    v = (v << 4) | (uint32_t)d;
  }
  return digits > 0;
}

/* Hex bytes into out (at most max): their count, or -1. */
static int16_t hexBytes(uint8_t* out, uint16_t max) {
  spaces();
  uint16_t n = 0;
  while (*S.parse && *S.parse != ' ') {
    int8_t h = nibble(S.parse[0]), l = S.parse[1] ? nibble(S.parse[1]) : -1;
    if (h < 0 || l < 0 || n >= max) return -1;
    out[n++] = (uint8_t)(h << 4 | l);
    S.parse += 2;
  }
  return (int16_t)n;
}

/* ---- the commands ---- */

#define SAVE_BYTES ((uint32_t)FLASH_PAGES * SAVE_PAGE_SIZE)
#define LAST_SECOND 3155759999u  // 2099-12-31 23:59:59, the calendar's end (wall.h)

static void info() {
#if KC_PICTURES
  put("ok fw=pictures proto=");
#else
  put("ok fw=kcusb proto=");
#endif
  putNum(LINK_PROTO);
  put(" ver=" KC_VERSION " family=");
  putHex(KC_FAMILY, 8);
  put(" uid=");
  uint8_t u[8];
  hw::uid(u);
  for (uint8_t i = 0; i < 8; i++) {
    put("0123456789abcdef"[u[i] >> 4]);
    put("0123456789abcdef"[u[i] & 15]);
  }
  put(" image=");
  uint32_t img = hw::imageSum();
  if (img) putHex(img, 8);
  else put("-");
  put(" boot=");
  putHex(hw::romBootloaderSum(), 8);
  put(" saves=");
  putNum(SAVE_BYTES);
  put(" items=");
  putNum(ITEMS);
  put(" item_max=");
  putNum(ITEM_MAX);
#if KC_PICTURES
  put(" pics=");
  putNum(PIC_FORMAT);
#endif
#if KC_API
  put(wall::isSet() ? " clock=1" : " clock=0");
  put(" api=");
  putNum(KC_API_VERSION);
  put('\n');
#else
  put(wall::isSet() ? " clock=1\n" : " clock=0\n");
#endif
  endReply();
}

static void games() {
  uint8_t n = engine::numGames();
#if KC_API
  const uint8_t kcFrom = (uint8_t)(n - kc::count());  // the library's games come last (registry.cpp)
#endif
  for (uint8_t i = 0; i < n; i++) {
    const GameDef& g = engine::game(i);
    uint8_t slot = engine::saveSlot(i);
    put("g ");
    putNum(i);
    put(' ');
    putNum(slot);
    put(' ');
    putHex(g.flags, 2);
    put(' ');
#if KC_API
    putNum((g.flags & GF_KC) ? kc::record((uint8_t)(i - kcFrom)) : save::hiScore(slot));  // a game file keeps its own (kcapi.h)
#else
    putNum(save::hiScore(slot));
#endif
    put(' ');
#if KC_API
    const char* name = engine::gameName(i);
#else
    const char* name = (const char*)pgm_read_ptr(&g.name);
#endif
    for (char c; (c = (char)pgm_read_byte(name)) != 0; name++) put(c);
    put('\n');
  }
  put("ok n=");
  putNum(n);
  put('\n');
  endReply();
}

static void savesOut() {
  const uint8_t* d = hw::flashData();
  char line[8 + 2 * LINK_SAVES_LINE];  // "s 0000 " + the hex + LF
  for (uint32_t off = 0; off < SAVE_BYTES; off += LINK_SAVES_LINE) {
    char* p = line;
    *p++ = 's';
    *p++ = ' ';
    for (int8_t sh = 12; sh >= 0; sh -= 4) *p++ = HEX[(off >> sh) & 15];
    *p++ = ' ';
    p = hexInto(p, d + off, LINK_SAVES_LINE);
    *p++ = '\n';
    put(line, (uint16_t)(p - line));
    if (S.deaf) break;  // nobody is reading: the rest would only wait
  }
  put("ok n=");
  putNum(SAVE_BYTES);
  put('\n');
  endReply();
}

static void eraseSaves() {
  S.dirty = true;  // whatever happens now, the RAM copies of the saves are stale
  bool ok = true;
  const uint32_t* w = (const uint32_t*)hw::flashData();
  for (uint16_t p = 0; p < FLASH_PAGES; p++) {
    bool blank = true;  // a page erased already needn't be
    for (uint16_t k = 0; k < SAVE_PAGE_SIZE / 4 && blank; k++) blank = w[p * (SAVE_PAGE_SIZE / 4) + k] == HW_FLASH_ERASED;
    if (!blank) ok = hw::flashErasePage(p) && ok;  // the picture stays: the flash's waits run the scan
    hw::watchdogFeed();
  }
  say(ok ? "ok" : "err flash");
}

static void writeSaves() {
  uint32_t off;
  if (!hexNum(off)) {
    say("err argument");
    return;
  }
  int16_t n = hexBytes(S.words, sizeof(S.words));
  if (n <= 0 || (n & 3) || (off & 3) || !atEnd() || off > SAVE_BYTES ||
      (uint32_t)n > SAVE_BYTES - off) {  // never off + n: it wraps
    say("err argument");
    return;
  }
  /* Onto erased words only (hw.h: the chip reads them as HW_FLASH_ERASED,
     not 0xFF). A backup's erased words are that value too: writing one
     programs no bit, and it reads back as it was. */
  const uint32_t* d = (const uint32_t*)(hw::flashData() + off);
  for (int16_t k = 0; k < n / 4; k++) {
    if (d[k] != HW_FLASH_ERASED) {
      say("err not_erased");
      return;
    }
  }
  S.dirty = true;
  bool ok = hw::flashWrite(off, (const uint32_t*)S.words, (uint16_t)(n / 4));
  ok = ok && memcmp(hw::flashData() + off, S.words, (size_t)n) == 0;
  say(ok ? "ok" : "err flash");
}

#if KC_API
/* LIB (usblink.h): the library's game files listed, written and taken out. */
static bool libRange(uint32_t a, uint32_t len) {
  return a >= KC_LIB_BASE && a < KC_LIB_END && len > 0 && len <= KC_LIB_END - a;
}

static void libList() {
  uint8_t n = 0;
  for (uint32_t a = kc::seek(KC_LIB_BASE); a < KC_LIB_END; a = kc::seek(kc::spaceEnd(a)), n++) {
    put("l ");
    putHex(a, 5);
    put(' ');
    putHex(kc::lengthAt(a), 5);
    put(' ');
    putNum(kc::kindAt(a));
    put(' ');
    putNum(kc::recordAt(a));
    put(' ');
    put(kc::nameAt(a));
    put('\n');
  }
  put("ok n=");
  putNum(n);
  put(" base=");
  putHex(KC_LIB_BASE, 5);
  put(" end=");
  putHex(KC_LIB_END, 5);
  put(" align=");
  putHex(KC_LIB_ALIGN, 4);
  put('\n');
  endReply();
}

static void libCmd() {
  if (atEnd()) {
    libList();
    return;
  }
  spaces();
  uint32_t a = 0, len = 0;
  if (word("ERASE")) {
    if (!hexNum(a) || !hexNum(len) || !atEnd() || (a % 256) || !libRange(a, len)) return say("err argument");
    if (kc::used(a, len)) return say("err used");
    S.dirty = true;  // the board starts again at the end: the menu reads the library anew
    bool ok = kc::erase(a, len);
    kc::changed();
    say(ok ? "ok" : "err flash");
  } else if (word("WRITE")) {
    int16_t n = hexNum(a) ? hexBytes(S.words, sizeof(S.words)) : -1;
    if (n <= 0 || (n & 3) || (a & 3) || !atEnd() || !libRange(a, (uint32_t)n)) return say("err argument");
    if (kc::used(a, (uint32_t)n)) return say("err used");
    S.dirty = true;
    bool ok = hw::libWrite(a, (const uint32_t*)S.words, (uint16_t)(n / 4));
    kc::changed();
    ok = ok && memcmp(hw::libData(a), S.words, (size_t)n) == 0;
    say(ok ? "ok" : "err flash");
  } else if (word("REMOVE")) {
    if (!hexNum(a)) return say("err argument");
    spaces();
    bool keep = word("KEEP");
    if (!atEnd() || a >= KC_LIB_END || kc::seek(a) != a) return say("err argument");  // seek() says "none" with the end
    S.dirty = true;
    say(kc::remove(a, keep) ? "ok" : "err flash");
  } else {
    say("err command");
  }
}
#endif

#if !KC_PICTURES
static bool badgeText(const uint8_t* b, int16_t n) {
  if (n < 1 || n > BADGE_MAX) return false;
  for (int16_t i = 0; i < n; i++) {
    if (b[i] < 0x20 || b[i] > 0x7F) return false;
  }
  return true;
}
#endif

static void itemCmd() {
  uint32_t id;
  if (!decimal(id) || id >= ITEMS) {
    say("err argument");
    return;
  }
  if (atEnd()) {  // read
    uint8_t n = save::loadItem((uint8_t)id, S.buf, sizeof(S.buf));
    put("ok");
    if (n) put(' ');
    putBytes(S.buf, n);
    put('\n');
    endReply();
    return;
  }
#if KC_PICTURES
  spaces();
  if (word("-")) {  // ITEM <id> -: the item emptied (no hex reads as a read), for a book with fewer drawings
    if (!atEnd() || !pictures::itemOk(id, S.buf, 0)) {
      say("err argument");
      return;
    }
    save::storeItem((uint8_t)id, S.buf, 0);
    say("ok");
    return;
  }
#endif
  int16_t n = hexBytes(S.buf, sizeof(S.buf));
#if KC_PICTURES
  bool fits = n >= 0 && atEnd() && pictures::itemOk(id, S.buf, n);  // the Pictures items only (pictures.h)
#else
  bool fits = n >= 0 && atEnd() &&
              ((id < ITEM_PICTURES && n == PICTURE_BYTES) || (id == ITEM_BADGE && badgeText(S.buf, n)));
#endif
  if (!fits) {
    say("err argument");
    return;
  }
  save::storeItem((uint8_t)id, S.buf, (uint8_t)n);
  say("ok");
}

static void timeCmd() {
  if (atEnd()) {
    put("ok t=");
    if (wall::isSet()) putNum(wall::now());
    else put("-");
    put('\n');
    endReply();
    return;
  }
  uint32_t t;
  if (!decimal(t) || !atEnd() || t > LAST_SECOND) {
    say("err argument");
    return;
  }
  timers::setClock(t);
  say("ok");
}

/* Off the bus cleanly (the "ok" on its way first), so the computer sees the
   port go before the board resets. */
static void leaveBus() {
  lastOut();
  delay(20);  // the computer has the reply before the port goes
  sound::stop();
  usbcdc::end();
  f.up = false;
  delay(LEAVE_US_MS);
}

#if KC_BOOT
/* UPDATE <length> <sum> <family>: checked before anything is touched, then
   "ok", and the updater takes the port and the image (updater/updater.h). */
static void update() {
  uint32_t len, sum, fam;
  if (!hexNum(len) || !hexNum(sum) || !hexNum(fam) || !atEnd()) {
    say("err argument");
    return;
  }
  if (fam != KC_FAMILY) {
    say("err family");  // an image for another board: its matrix pins differ
    return;
  }
  if (len % KCAPP_PAGE || len < 2 * KCAPP_PAGE || len > KCAPP_END - KCAPP_BASE) {
    say("err argument");
    return;
  }
  /* The line may have ended CR LF: its LF is still to read. Nothing else may
     follow it: the page sends the image only after "ok". */
  for (int c; (c = usbcdc::read()) >= 0;) {
    if (c != '\n' && c != '\r') {
      while (usbcdc::read() >= 0) {
      }
      say("err argument");
      return;
    }
  }
  if (!hw::updaterReady()) {
    say("err updater");
    return;
  }
  usbcdc::holdOut();  // the image waits in the computer until the updater opens the endpoint again
  say("ok");
  lastOut();  // the "ok" taken (or given up): its packet leaves from the pool, which the updater overwrites
  sound::stop();
#if KC_RADIO
  if (radio::isOn()) radio::end();  // off in the menu already; its DMA must not write the RAM the updater takes
#endif
  hw::runUpdater(len, sum, fam);
}
#endif

enum : uint8_t { GO_ON, BYE, UNKNOWN };

static uint8_t command() {
  S.parse = S.line;
  if (word("INFO") && atEnd()) {
    info();
  } else if (word("GAMES") && atEnd()) {
    games();
  } else if (word("SAVES") && atEnd()) {
    savesOut();
  } else if (word("ERASE") && atEnd()) {
    eraseSaves();
  } else if (word("WRITE")) {
    writeSaves();
  } else if (word("ITEM")) {
    itemCmd();
  } else if (word("TIME")) {
    timeCmd();
  } else if (word("RESTART") && atEnd()) {
    say("ok");
    leaveBus();
    hw::restart();
  } else if (word("DRIVE") && atEnd()) {
#if KC_BOOT
    say("ok");
    leaveBus();
    hw::enterDrive();
#else
    say("err no_drive");
#endif
  } else if (word("UPDATE")) {
#if KC_BOOT
    update();
#else
    say("err no_drive");
#endif
#if KC_API
  } else if (word("LIB")) {
    libCmd();
#endif
  } else if (word("BYE") && atEnd()) {
    say("ok");
    return BYE;
  } else {
    say("err command");
    return UNKNOWN;
  }
  return GO_ON;
}

bool session() {
  f.serving = true;
  engine::borrowPool();  // the game pool is the session's: no game runs meanwhile
  S.states = usbcdc::lineStates();
  S.lastByteAt = millis();
  bool served = false;
  for (;;) {
    input::poll();  // the watchdog, the buttons
    poll();         // VBUS (the rest it leaves to us)
    if (!f.up) break;  // unplugged
    uint8_t st = usbcdc::lineStates();
    if (st != S.states) {
      S.states = st;
      if (!usbcdc::dtr()) break;  // the browser closed the port
    }
    if (!served) {
      /* Not yet the page's: whatever came is read, and if it isn't a command
         there is no session (and no picture). A line whose end doesn't come
         isn't the page's either. */
      if (!S.len && !S.tooLong && !usbcdc::available()) break;
      if (millis() - S.lastByteAt >= FIRST_LINE_MS) break;
    } else {
      if (!S.dirty && timers::due()) {  // a ring, over the picture (none once the saves are being rewritten)
        timers::service();
        draw();
        continue;
      }
      if (input::pressed(BTN_B)) break;  // the owner takes the board back
      animate();
    }
    uint8_t got = takeLine();
    if (got == NONE) continue;
    uint8_t r;
    if (got == TOO_LONG) {
      say("err length");
      r = UNKNOWN;
    } else {
      r = command();
    }
    if (r == UNKNOWN && !served) continue;  // not the page (yet): no session for it
    if (!served) {
      served = true;
      sound::stop();
      input::flush();
      show();
    }
    if (r == BYE) break;
    flash();
  }
  if (S.dirty) {  // the saves were erased or written: start again, to read them
    leaveBus();
    hw::restart();
  }
  lastOut();  // the last reply leaves from the pool, before a card may zero it
  f.serving = false;
  S.len = 0;
  S.tooLong = false;
  engine::dropPool();
  if (served) {
    gfx::clear();
    display::flush();
    input::flush();
  }
  return served;
}

}  // namespace usblink

#endif
