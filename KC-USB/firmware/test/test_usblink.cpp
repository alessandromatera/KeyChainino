/*
 * test_usblink.cpp — the stock firmware's USB link to the page (src/usblink.h):
 * the port following VBUS, the session (what starts it, what ends it, the
 * connected picture), "busy" in a round, and every command, with the computer
 * scripted over virtual time (usb_host.h) and the main loop as main.cpp runs it.
 */
#include <string>
#include <vector>

#include "engine.h"
#include "gfx.h"
#include "input.h"
#include "kcapi.h"
#include "kcboot.h"
#include "save.h"
#include "tests.h"
#include "version.h"
#include "timers.h"
#include "usb_host.h"
#include "usblink.h"
#include "wall.h"

/* The board's UF2 family as the link prints it (8 hex, upper case), and a
   line with FAM in it for that, OTHER for another board's. */
static std::string famHex(uint32_t f) {
  char t[9];
  snprintf(t, sizeof t, "%08X", (unsigned)f);
  return t;
}
static std::string fam(std::string s) {
  for (size_t i; (i = s.find("FAM")) != std::string::npos;) s.replace(i, 3, famHex(KC_FAMILY));
  for (size_t i; (i = s.find("OTHER")) != std::string::npos;) s.replace(i, 5, famHex(~KC_FAMILY));
  return s;
}

/* ---- the board, on USB, with the main loop of main.cpp ---- */

static int sessions;  // usblink::session() calls that were sessions
static uint32_t snapAt = UINT32_MAX;
static uint8_t snap[MATRIX_W * MATRIX_H];  // the screen at snapAt
static bool snapped;
static uint32_t vOn, vOff;  // USB in between these times (ms)
static bool linkVbus(uint32_t ms) { return ms >= vOn && ms < vOff; }

static void linkBoot(uint32_t plugAt = 0, uint32_t unplugAt = UINT32_MAX) {
  boot();
  host::deadlineMs = 400000;
  usbHostReset();
  usbMaxPacket = 64;  // the link sends full packets, a short (or zero-length) one ends each reply
  usblink::hostOn = true;
  vOn = plugAt;
  vOff = unplugAt;
  host::vbusScript = linkVbus;
  host::buttonScript = [](uint32_t) -> uint8_t { return 0; };
  sessions = 0;
  snapAt = UINT32_MAX;
  snapped = false;
  menu::enter();
}

/* Buttons scripted (tests.h's script(), which also takes USB out: put back). */
static void keys(std::initializer_list<Seg> s) {
  script(s);
  host::vbusScript = linkVbus;
}


static void look() {
  if (!snapped && host::nowMs() >= snapAt) {
    memcpy(snap, display::fb, sizeof(snap));
    snapped = true;
  }
}

/* main.cpp's loop until untilMs (a session or a round may run past it). */
static void mainUntil(uint32_t untilMs) {
  input::passHook = look;
  while (host::nowMs() < untilMs) {
    input::poll();
    usblink::poll();
    if (usblink::wanted() && usblink::session()) {
      sessions++;
      menu::enter();
      continue;
    }
    int8_t sel = menu::tick();
    if (sel >= 0) {
      engine::runGame((uint8_t)sel);
      menu::enter();
    }
  }
  input::passHook = nullptr;
}

static void lookAt(uint32_t ms) {
  snapAt = ms;
  snapped = false;
}

static void send(uint32_t at, const std::string& bytes, int dtr = -1) { usbScript.push_back({at, bytes, dtr}); }

static std::vector<std::string> lines() {
  std::vector<std::string> r;
  std::string cur;
  for (char c : usbOut) {
    if (c == '\n') {
      r.push_back(cur);
      cur.clear();
    } else {
      cur += c;
    }
  }
  if (!cur.empty()) r.push_back(cur);
  return r;
}

static bool starts(const std::string& s, const char* p) { return s.compare(0, strlen(p), p) == 0; }
static uint8_t px(const uint8_t* fb, int x, int y) { return fb[x * MATRIX_H + y]; }

/* The connected picture: the screen's frame (rows 1 and 7, columns 1 and 10) and its stand. */
static bool connectedPicture(const uint8_t* fb) {
  for (int x = 1; x <= 10; x++) {
    if (px(fb, x, 1) != BR_HIGH || px(fb, x, 7) != BR_HIGH) return false;
  }
  for (int y = 1; y <= 7; y++) {
    if (px(fb, 1, y) != BR_HIGH || px(fb, 10, y) != BR_HIGH) return false;
  }
  return px(fb, 5, 8) == BR_HIGH && px(fb, 6, 8) == BR_HIGH && px(fb, 3, 9) == BR_HIGH && px(fb, 8, 9) == BR_HIGH;
}

static std::string hex(const uint8_t* b, size_t n) {
  std::string s;
  for (size_t i = 0; i < n; i++) {
    char t[3];
    snprintf(t, sizeof(t), "%02X", b[i]);
    s += t;
  }
  return s;
}

/* Every reply one transfer: full packets, then one shorter (zero-length after
   a full one). n = how many replies were sent. */
static bool transfersEndEachReply(size_t replies) {
  size_t ends = 0;
  for (int len : usbPackets) {
    if (len < 64) ends++;
  }
  return ends == replies && !usbPackets.empty() && usbPackets.back() < 64;
}

/* ------------------------------------------------------------------ *
 *  The port                                                           *
 * ------------------------------------------------------------------ */

KC_TEST(usblink_port_follows_vbus) {
  linkBoot(1000, 3000);
  mainUntil(900);
  CHECK(usbInits == 0, "no USB, no port: %d starts", usbInits);
  mainUntil(1100);
  CHECK(usbInits == 1 && usblink::up(), "plugged in: the port starts (%d)", usbInits);
  mainUntil(3100);
  CHECK(usbOffs == 1 && !usblink::up(), "unplugged: the port goes (%d)", usbOffs);
  CHECK(usbInits == 1, "and doesn't start again on the cell (%d)", usbInits);
  CHECK(sessions == 0, "nothing sent, no session");
}

KC_TEST(usblink_never_on_the_cell) {
  linkBoot(UINT32_MAX);
  send(500, "INFO\n");
  mainUntil(2000);
  CHECK(usbInits == 0 && usbOut.empty() && sessions == 0, "on the cell the link isn't there: %d starts, %zu bytes out",
        usbInits, usbOut.size());
}

/* ------------------------------------------------------------------ *
 *  The session                                                        *
 * ------------------------------------------------------------------ */

KC_TEST(usblink_info_brings_up_the_connected_picture) {
  linkBoot();
  send(400, "", 1);  // the browser opens the port: DTR up
  send(500, "INFO\n");
  send(2500, "BYE\n");
  lookAt(1500);
  mainUntil(4000);
  std::vector<std::string> l = lines();
  CHECK(l.size() == 2, "two replies: %zu", l.size());
  if (l.size() == 2) {
    CHECK(l[0] == std::string("ok fw=kcusb proto=3 ver=" KC_VERSION " family=") + famHex(KC_FAMILY) + " uid=1206ca506c5448ab image=1A2B3C4D boot=0B0072E0 "
#if KC_API
                  "saves=28672 items=16 item_max=116 clock=0"
                  " api=1"  // the system with the KC API says so, and its saves carry the library's logs (save.h)
#else
                  "saves=16384 items=16 item_max=116 clock=0"
#endif
          ,
          "INFO: %s", l[0].c_str());
    CHECK(l[1] == "ok", "BYE: %s", l[1].c_str());
  }
  CHECK(sessions == 1, "one session: %d", sessions);
  CHECK(snapped && connectedPicture(snap), "the connected picture meanwhile");
  CHECK(!connectedPicture(display::fb), "the menu after BYE");
  CHECK(transfersEndEachReply(2), "each reply one transfer");
}

KC_TEST(usblink_a_stray_line_gets_no_session) {
  linkBoot();
  send(500, "AT\r");  // a modem prober, a terminal's Enter
  lookAt(1500);
  mainUntil(2000);
  CHECK(usbOut == "err command\n", "answered: %s", usbOut.c_str());
  CHECK(sessions == 0, "but no session");
  CHECK(snapped && !connectedPicture(snap), "the menu stays");
}

KC_TEST(usblink_session_ends_on_b) {
  linkBoot();
  send(500, "INFO\n");
  keys({{2000, 2080, BTN_B}});
  lookAt(2500);
  mainUntil(3000);
  CHECK(sessions == 1, "a session: %d", sessions);
  CHECK(snapped && !connectedPicture(snap), "B gives the board back: the menu at 2.5 s");
  usbOut.clear();
  send(3500, "INFO\n");
  send(4000, "BYE\n");
  mainUntil(5000);
  CHECK(sessions == 2 && starts(usbOut, "ok fw=kcusb"), "the page's next command comes back in: %d, %s", sessions,
        usbOut.c_str());
}

KC_TEST(usblink_session_ends_when_the_browser_closes_the_port) {
  linkBoot();
  send(400, "", 1);
  send(500, "INFO\n");
  send(2000, "", 0);  // the tab closed: DTR down
  lookAt(2500);
  mainUntil(3000);
  CHECK(sessions == 1, "a session: %d", sessions);
  CHECK(snapped && !connectedPicture(snap), "DTR down ends it");
}

KC_TEST(usblink_session_ends_on_unplug) {
  linkBoot(0, 2000);
  send(500, "INFO\n");
  lookAt(1500);
  mainUntil(3000);
  CHECK(sessions == 1, "a session: %d", sessions);
  CHECK(snapped && connectedPicture(snap), "connected at 1.5 s");
  CHECK(!connectedPicture(display::fb) && usbOffs == 1, "unplugged: the menu, the port down");
}

KC_TEST(usblink_busy_in_a_round) {
  linkBoot();
  keys({{400, 460, BTN_A}, {2500, 4200, (uint8_t)(BTN_B | BTN_A)}});  // play the first card, then leave it
  send(1500, "INFO\n");
  send(1600, "GAMES\n");
  send(6000, "INFO\n");
  send(6500, "BYE\n");
  lookAt(1700);
  mainUntil(7000);
  std::vector<std::string> l = lines();
  CHECK(l.size() >= 4, "four replies: %zu", l.size());
  if (l.size() >= 4) {
    CHECK(l[0] == "err busy" && l[1] == "err busy", "in the round: %s / %s", l[0].c_str(), l[1].c_str());
    CHECK(starts(l[2], "ok fw=kcusb") && l[3] == "ok", "back in the menu, served: %s", l[2].c_str());
  }
  CHECK(snapped && !connectedPicture(snap), "the round went on");
  CHECK(sessions == 1, "one session, after the round: %d", sessions);
}

KC_TEST(usblink_a_line_cut_by_a_round_is_thrown_away) {
  linkBoot();
  keys({{400, 460, BTN_A}, {2500, 4200, (uint8_t)(BTN_B | BTN_A)}});
  send(1500, "IN");     // the start of a line, in the round ...
  send(5500, "FO\n");   // ... its end, in the menu: not a command
  send(6000, "INFO\n");
  send(6500, "BYE\n");
  mainUntil(7000);
  std::vector<std::string> l = lines();
  CHECK(l.size() == 2 && starts(l[0], "ok fw=kcusb") && l[1] == "ok", "only INFO and BYE answered: %s", usbOut.c_str());
}

KC_TEST(usblink_line_ends_and_lengths) {
  linkBoot();
  send(500, "INFO\r");  // CR alone
  send(700, "INFO\r\n");  // CR LF: one command
  send(900, std::string(300, 'X') + "\n");
  send(1100, "INFO\n");
  send(1300, "\n\nBYE\n");  // empty lines skipped
  mainUntil(2000);
  std::vector<std::string> l = lines();
  CHECK(l.size() == 5, "five replies: %zu (%s)", l.size(), usbOut.c_str());
  if (l.size() == 5) {
    CHECK(starts(l[0], "ok fw") && starts(l[1], "ok fw"), "CR and CR LF");
    CHECK(l[2] == "err length", "too long: %s", l[2].c_str());
    CHECK(starts(l[3], "ok fw") && l[4] == "ok", "then on as before");
  }
}

KC_TEST(usblink_junk_with_no_line_end_is_dropped) {
  linkBoot();
  send(500, std::string(480, 'x'));  // fills the ring, no line end
  send(1000, "INFO\n");
  send(1500, "BYE\n");
  mainUntil(2000);
  std::vector<std::string> l = lines();
  CHECK(l.size() == 2 && starts(l[0], "ok fw=kcusb"), "the page's command still gets through: %s", usbOut.c_str());
}

KC_TEST(usblink_switched_off_on_usb_leaves_the_bus) {
  linkBoot();
  /* B held 1.5 s switches the board off (menu.cpp), on USB too; Left + A wakes it */
  keys({{1000, 2800, BTN_B}, {4000, 4500, (uint8_t)(BTN_LEFT | BTN_A)}});
  mainUntil(7000);
  CHECK(host::sleeps >= 1, "it slept");
  CHECK(usbOffs == 1 && usbLastOffMs >= 2500 && usbLastOffMs < 3500, "off the bus as it went to sleep: %d, at %u ms",
        usbOffs, usbLastOffMs);
  CHECK(usbInits == 2 && usblink::up(), "awake: the port back (%d)", usbInits);
}

KC_TEST(usblink_session_leaves_the_pool_zeroed_for_the_next_card) {
  linkBoot();
  const GameDef& g = engine::game(0);
  engine::claimPool(g);
  engine::pool[0] = 0x55;
  send(500, "INFO\n");
  send(1000, "BYE\n");
  mainUntil(1500);
  engine::claimPool(g);
  bool zero = true;
  for (uint16_t i = 0; i < POOL_BYTES; i++) zero = zero && !engine::pool[i];
  CHECK(zero, "the card played after a session starts from zeros");
}

/* ------------------------------------------------------------------ *
 *  The commands                                                       *
 * ------------------------------------------------------------------ */

KC_TEST(usblink_games_lists_every_card) {
  linkBoot();
  save::submitScore(engine::saveSlot(0), 1234);
  send(500, "GAMES\n");
  send(1000, "BYE\n");
  mainUntil(1500);
  std::vector<std::string> l = lines();
  uint8_t n = engine::numGames();
  CHECK(l.size() == (size_t)n + 2, "a line a card, ok, BYE: %zu for %u cards", l.size(), n);
  for (uint8_t i = 0; i < n && i < l.size(); i++) {
    const GameDef& g = engine::game(i);
    char want[64];
    snprintf(want, sizeof(want), "g %u %u %02X %u %s", i, engine::saveSlot(i), g.flags,
             save::hiScore(engine::saveSlot(i)), g.name);
    CHECK(l[i] == want, "card %u: %s (want %s)", i, l[i].c_str(), want);
  }
  if (l.size() > n) CHECK(l[n] == "ok n=" + std::to_string(n), "%s", l[n].c_str());
  CHECK(l.size() > 0 && l[0].find(" 1234 ") != std::string::npos, "the record in it: %s", l[0].c_str());
}

KC_TEST(usblink_items) {
  linkBoot();
  uint8_t pic[PICTURE_BYTES];
  for (uint8_t i = 0; i < PICTURE_BYTES; i++) pic[i] = (uint8_t)(i * 7);
  send(500, "ITEM 8 48454C4C4F7F\n");  // HELLO and the heart
  send(600, "ITEM 8\n");
  send(700, "ITEM 3 " + hex(pic, sizeof(pic)) + "\n");
  send(800, "ITEM 3\n");
  send(900, "ITEM 0\n");                         // empty
  send(1000, "ITEM 8 48450A\n");                 // a line feed in a badge
  send(1100, "ITEM 8 " + std::string(66, 'A') + "\n");  // 33 bytes
  send(1200, "ITEM 2 " + hex(pic, 71) + "\n");   // a picture one short
  send(1300, "ITEM 9 0102030405060708\n");       // the clock's settings: the firmware's own
  send(1400, "ITEM 16\n");
  send(1500, "ITEM 8 4G\n");
  send(1600, "BYE\n");
  mainUntil(2000);
  std::vector<std::string> l = lines();
  CHECK(l.size() == 12, "twelve replies: %zu", l.size());
  if (l.size() == 12) {
    CHECK(l[0] == "ok" && l[1] == "ok 48454C4C4F7F", "badge stored and read: %s", l[1].c_str());
    CHECK(l[2] == "ok" && l[3] == "ok " + hex(pic, sizeof(pic)), "picture stored and read");
    CHECK(l[4] == "ok", "an empty slot: %s", l[4].c_str());
    for (int i = 5; i <= 10; i++) CHECK(l[i] == "err argument", "refused %d: %s", i, l[i].c_str());
  }
  uint8_t b[ITEM_MAX];
  CHECK(save::loadItem(ITEM_BADGE, b, sizeof(b)) == 6 && !memcmp(b, "HELLO\x7f", 6), "BADGE's text is in the saves");
  CHECK(save::loadItem(ITEM_PICTURE(3), b, sizeof(b)) == PICTURE_BYTES && !memcmp(b, pic, PICTURE_BYTES),
        "DRAW's picture 3 is in the saves");
  CHECK(save::loadItem(ITEM_TIME, b, sizeof(b)) == 0, "the clock's slot untouched");
}

KC_TEST(usblink_time) {
  linkBoot();
  send(500, "TIME\n");
  send(600, "TIME 789000000\n");  // 2025-01-01 ...
  send(3600, "TIME\n");
  send(3700, "INFO\n");
  send(3800, "TIME 3155760000\n");  // 2100: past the calendar
  send(3900, "TIME 12x\n");
  send(4000, "BYE\n");
  mainUntil(4500);
  std::vector<std::string> l = lines();
  CHECK(l.size() == 7, "seven replies: %zu", l.size());
  if (l.size() == 7) {
    CHECK(l[0] == "ok t=-", "not set: %s", l[0].c_str());
    CHECK(l[1] == "ok", "set: %s", l[1].c_str());
    CHECK(l[2] == "ok t=789000003", "3 s later: %s", l[2].c_str());
    CHECK(l[3].find(" clock=1") != std::string::npos, "INFO says so: %s", l[3].c_str());
    CHECK(l[4] == "err argument" && l[5] == "err argument", "refused: %s, %s", l[4].c_str(), l[5].c_str());
  }
  CHECK(wall::isSet(), "the clock is set");
}

KC_TEST(usblink_saves_backup) {
  linkBoot();
  save::submitScore(engine::saveSlot(1), 77);
  const char* text = "KC";
  save::storeItem(ITEM_BADGE, text, 2);
  send(500, "SAVES\n");
  send(3000, "BYE\n");
  mainUntil(3500);
  std::vector<std::string> l = lines();
  uint32_t total = FLASH_PAGES * SAVE_PAGE_SIZE;
  CHECK(l.size() == total / 64 + 2, "a line every 64 bytes, ok, BYE: %zu", l.size());
  std::vector<uint8_t> got;
  bool form = true;
  for (size_t i = 0; i + 2 < l.size(); i++) {
    char head[8];
    snprintf(head, sizeof(head), "s %04zX ", i * 64);
    form = form && starts(l[i], head) && l[i].size() == 7 + 128;
    for (size_t k = 7; k + 1 < l[i].size(); k += 2) got.push_back((uint8_t)strtoul(l[i].substr(k, 2).c_str(), nullptr, 16));
  }
  CHECK(form, "every line s <offset> <128 hex>");
  CHECK(got.size() == total && !memcmp(got.data(), host::flash, total), "the save area, byte for byte");
  CHECK(l.size() >= 2 && l[l.size() - 2] == "ok n=" + std::to_string(total), "%s", l.size() >= 2 ? l[l.size() - 2].c_str() : "");
  CHECK(transfersEndEachReply(2), "SAVES one transfer of full packets, BYE another");
  CHECK(host::worstFeedGapMs < 500, "the watchdog fed: %u ms", host::worstFeedGapMs);
}

KC_TEST(usblink_saves_to_a_deaf_computer_gives_up) {
  linkBoot();
  usbDeaf = true;  // the port open, nobody reading
  send(500, "SAVES\n");
  send(600, "BYE\n");
  mainUntil(1000);
  CHECK(host::nowMs() < 1100, "the first packet not taken ends the reply (else 550 x 20 ms): back by %u ms",
        host::nowMs());
  CHECK(sessions == 1, "BYE served after it: %d", sessions);
}

static std::vector<UsbEvent> restoreScript(uint32_t from, const uint8_t* img, uint32_t n, uint32_t& t) {
  std::vector<UsbEvent> s;
  t = from;
  s.push_back({t, "ERASE\n", -1});
  for (uint32_t off = 0; off < n; off += 64) {
    bool blank = true;
    for (uint32_t k = 0; k < 64; k += 4) {  // erased words, as the chip reads them (hw.h): not worth a WRITE
      uint32_t w;
      memcpy(&w, img + off + k, 4);
      blank = blank && w == HW_FLASH_ERASED;
    }
    if (blank) continue;
    char head[16];
    snprintf(head, sizeof(head), "WRITE %X ", off);
    t += 20;
    s.push_back({t, head + hex(img + off, 64) + "\n", -1});
  }
  return s;
}

KC_TEST(usblink_saves_restore) {
  linkBoot();
  save::submitScore(engine::saveSlot(2), 500);
  save::storeItem(ITEM_BADGE, "OLD", 3);
  uint32_t total = FLASH_PAGES * SAVE_PAGE_SIZE;
  std::vector<uint8_t> backup(host::flash, host::flash + total);
  /* later: more played, the badge changed */
  save::submitScore(engine::saveSlot(2), 900);
  save::storeItem(ITEM_BADGE, "NEW", 3);
  uint32_t t;
  std::vector<UsbEvent> s = restoreScript(500, backup.data(), total, t);
  for (auto& e : s) usbScript.push_back(e);
  send(t + 50, "RESTART\n");
  bool restarted = false;
  try {
    mainUntil(t + 2000);
  } catch (host::Restart&) {
    restarted = true;
  }
  usblink::hostReset();
  CHECK(restarted, "RESTART: the board starts again");
  std::vector<std::string> l = lines();
  bool allOk = !l.empty();
  for (auto& x : l) allOk = allOk && x == "ok";
  CHECK(allOk && l.size() == s.size() + 1, "every step ok: %zu replies for %zu", l.size(), s.size() + 1);
  CHECK(!memcmp(host::flash, backup.data(), total), "the save area is the backup again");
  CHECK(usbOffs >= 1, "off the bus before the reset");
  save::begin(engine::numGames());  // what the start-up reads
  uint8_t b[ITEM_MAX];
  CHECK(save::hiScore(engine::saveSlot(2)) == 500, "the old record: %u", save::hiScore(engine::saveSlot(2)));
  CHECK(save::loadItem(ITEM_BADGE, b, sizeof(b)) == 3 && !memcmp(b, "OLD", 3), "the old badge");
}

KC_TEST(usblink_write_only_onto_erased_flash) {
  linkBoot();
  save::submitScore(engine::saveSlot(0), 5);  // the first record: bytes at 0
  send(500, "WRITE 0 00000000\n");
  send(600, "WRITE 2 00000000\n");             // unaligned
  char end[40];
  snprintf(end, sizeof(end), "WRITE %X 00000000\n", (unsigned)(FLASH_PAGES * SAVE_PAGE_SIZE));
  send(700, "WRITE 3FFC 0000000000\n");        // 5 bytes
  send(800, end);                              // past the end
  send(900, "WRITE 1000 " + std::string(130, '0') + "\n");  // 65 bytes
  send(1000, "BYE\n");
  bool restarted = false;
  try {
    mainUntil(1500);
  } catch (host::Restart&) {
    restarted = true;
  }
  usblink::hostReset();
  std::vector<std::string> l = lines();
  CHECK(l.size() == 6, "six replies: %zu", l.size());
  if (l.size() == 6) {
    CHECK(l[0] == "err not_erased", "onto a record: %s", l[0].c_str());
    for (int i = 1; i <= 4; i++) CHECK(l[i] == "err argument", "%d: %s", i, l[i].c_str());
  }
  CHECK(!restarted, "nothing written: no restart at the end");
}

/* An offset that wraps the save area's bound back under it, and the library's end, which kc::seek() answers for
   "none", taken as a game's address. Both refused before anything is read. */
KC_TEST(usblink_refuses_wrapping_offsets_and_the_library_end) {
  linkBoot();
  kc::hostGames = 0;
  std::vector<uint8_t> before(host::flash, host::flash + FLASH_PAGES * SAVE_PAGE_SIZE);
  send(500, "WRITE FFFFFFC0 " + std::string(128, '0') + "\n");  // 0xFFFFFFC0 + 64 = 0 (mod 2^32)
  send(600, "WRITE FFFFFFFC 00000000\n");
  send(700, "LIB REMOVE 70000\n");
  send(800, "LIB REMOVE 70000 KEEP\n");
  send(900, "LIB REMOVE FFFFF000\n");
  send(1000, "BYE\n");
  bool restarted = false;
  try {
    mainUntil(1500);
  } catch (host::Restart&) {
    restarted = true;
  }
  usblink::hostReset();
  std::vector<std::string> l = lines();
  CHECK(l.size() == 6, "six replies: %zu", l.size());
  if (l.size() == 6)
    for (int i = 0; i <= 4; i++) CHECK(l[i] == "err argument", "%d: %s", i, l[i].c_str());
  CHECK(!memcmp(host::flash, before.data(), before.size()), "the save area as it was");
  CHECK(!restarted, "nothing written: no restart at the end");
  CHECK(!kc::remove(KC_LIB_END, false) && !kc::remove(KC_LIB_END, true), "kc::remove() refuses the end itself");
  const uint32_t w = 0;
  CHECK(!hw::flashWrite(0xFFFFFFC0u, &w, 1) && !hw::flashWrite(FLASH_PAGES * SAVE_PAGE_SIZE, &w, 1),
        "hw::flashWrite() refuses a wrapping offset and the end");
}

KC_TEST(usblink_erase_then_leave_restarts) {
  linkBoot();
  send(500, "ERASE\n");
  send(1000, "BYE\n");
  bool restarted = false;
  try {
    mainUntil(2000);
  } catch (host::Restart&) {
    restarted = true;
  }
  usblink::hostReset();
  CHECK(restarted, "the saves were erased: the session's end starts the board again");
  bool blank = true;
  for (uint32_t i = 0; i < FLASH_PAGES * SAVE_PAGE_SIZE; i += 4) {
    uint32_t w;
    memcpy(&w, host::flash + i, 4);
    blank = blank && w == HW_FLASH_ERASED;
  }
  CHECK(blank, "all erased");
  CHECK(host::worstFeedGapMs < 500, "the watchdog fed: %u ms", host::worstFeedGapMs);
}

#if KC_API
/* LIB (usblink.h): the library listed, a game file written where it is free, refused where a game's
   space is or outside the library, and taken out; INFO says api=. On the host the games the
   listing finds are kc::hostLib's (host pointers, each said to lie at an address). */
static uint16_t libScore;
static void libNothing() {}
static KcGame libGame(const char* name) {
  KcGame g = {};
  g.magic = KC_GAME_MAGIC;
  g.api = KC_API_VERSION;
  g.format = 1;
  g.name = name;
  g.score = &libScore;
  g.setup = libNothing;
  g.loop = libNothing;
  return g;
}

KC_TEST(usblink_lib_takes_game_files) {
  linkBoot();
  kc::hostGames = 0;
  uint8_t g[300];
  for (int i = 0; i < 300; i++) g[i] = (uint8_t)(i * 13 + 1);
  send(500, "INFO\n");
  send(600, "LIB\n");
  send(700, "LIB ERASE 50000 12C\n");                                     // 300 bytes: two pages
  send(900, "LIB WRITE 50100 " + hex(g + 256, 44) + "\n");
  send(1000, "LIB WRITE 50040 " + hex(g + 64, 64) + "\n");
  send(1100, "LIB WRITE 50080 " + hex(g + 128, 64) + "\n");
  send(1200, "LIB WRITE 500C0 " + hex(g + 192, 64) + "\n");
  send(1300, "LIB WRITE 50000 " + hex(g, 64) + "\n");                    // the magic's 64 bytes last
  send(1400, "LIB ERASE 50000 0\n");                                      // refused: nothing to erase
  send(1500, "LIB ERASE 1FF00 100\n");                                    // below the library
  send(1600, "LIB ERASE 50080 100\n");                                    // not on a page
  send(1700, "LIB WRITE 6FFFC 0000000000\n");                             // past its end
  send(1800, "LIB WRITE 50002 00000000\n");                               // unaligned
  send(1900, "LIB REMOVE 50000\n");                                       // no game file there
  send(2000, "LIB JUNK\n");
  send(2100, "BYE\n");
  bool restarted = false;
  try {
    mainUntil(2700);
  } catch (host::Restart&) {
    restarted = true;
  }
  usblink::hostReset();
  std::vector<std::string> l = lines();
  CHECK(l.size() == 16, "sixteen replies: %zu", l.size());
  if (l.size() == 16) {
    CHECK(starts(l[0], "ok fw=kcusb") && l[0].find(" api=1") != std::string::npos, "INFO's api: %s", l[0].c_str());
    CHECK(l[1] == "ok n=0 base=20000 end=70000 align=1000", "an empty library: %s", l[1].c_str());
    for (int i = 2; i <= 7; i++) CHECK(l[i] == "ok", "%d: %s", i, l[i].c_str());
    for (int i = 8; i <= 13; i++) CHECK(l[i] == "err argument", "%d: %s", i, l[i].c_str());
    CHECK(l[14] == "err command", "LIB JUNK: %s", l[14].c_str());
  }
  CHECK(!memcmp(hw::libData(0x50000), g, 300), "the library holds the file");
  uint32_t w;
  memcpy(&w, hw::libData(0x50000) + 512, 4);
  CHECK(w == HW_FLASH_ERASED, "and nothing past its pages was touched: %08x", w);
  CHECK(restarted, "the library was written: the session's end starts the board again (the menu reads it)");

  /* A game file at 0x60000, 0x1200 long: its space runs to 0x62000. */
  linkBoot();
  static const KcGame worm = libGame("WORM");
  kc::hostLib[0] = {0x60000, &worm, 0x1200};
  kc::hostGames = 1;
  const uint32_t mark[2] = {0x12345678, 0x9ABCDEF0};
  hw::libWrite(0x61100, mark, 2);
  send(500, "LIB\n");
  send(600, "LIB ERASE 61000 100\n");    // inside its space
  send(700, "LIB WRITE 61FFC 00000000\n");
  send(800, "LIB ERASE 5F000 2000\n");   // across its start
  send(900, "LIB ERASE 62000 100\n");    // just past it: free
  send(1000, "LIB WRITE 62000 00000000\n");
  send(1100, "LIB REMOVE 60000 KEEP\n");
  send(1200, "BYE\n");
  try {
    mainUntil(1800);
  } catch (host::Restart&) {
  }
  usblink::hostReset();
  l = lines();
  CHECK(l.size() == 9, "nine replies: %zu", l.size());
  if (l.size() == 9) {
    CHECK(l[0] == "l 60000 01200 0 0 WORM", "the game listed: %s", l[0].c_str());
    CHECK(l[1] == "ok n=1 base=20000 end=70000 align=1000", "%s", l[1].c_str());
    for (int i = 2; i <= 4; i++) CHECK(l[i] == "err used", "%d: %s", i, l[i].c_str());
    for (int i = 5; i <= 7; i++) CHECK(l[i] == "ok", "%d: %s", i, l[i].c_str());
  }
  memcpy(&w, hw::libData(0x61100), 4);
  CHECK(w == HW_FLASH_ERASED, "REMOVE erased its pages: %08x", w);
  kc::hostGames = 0;
}
#endif

KC_TEST(usblink_drive) {
  linkBoot();
  send(500, "DRIVE\n");
  bool drive = false;
  try {
    mainUntil(2000);
  } catch (host::Drive&) {
    drive = true;
  }
  usblink::hostReset();
  CHECK(drive, "DRIVE opens the drive");
  CHECK(usbOut == "ok\n", "after its ok: %s", usbOut.c_str());
  CHECK(usbOffs == 1, "off the bus first");
}

/* ------------------------------------------------------------------ *
 *  UPDATE: the firmware over the link (updater/updater.h)            *
 * ------------------------------------------------------------------ */

/* The session's replies, and the updater's entry if it was reached. */
static bool updateRun(const std::vector<std::pair<uint32_t, std::string>>& cmds, host::Update* got = nullptr,
                      bool ready = true) {
  linkBoot();
  host::updaterOk = ready;
  for (auto& c : cmds) send(c.first, c.second);
  bool entered = false;
  try {
    mainUntil(3000);
  } catch (host::Update& u) {
    entered = true;
    if (got) *got = u;
  }
  usblink::hostReset();
  return entered;
}

KC_TEST(usblink_update_hands_the_port_to_the_updater) {
  host::Update u{};
  bool entered = updateRun({{500, "INFO\n"}, {600, fam("UPDATE 37000 AFB336B4 FAM\n")}}, &u);
  std::vector<std::string> l = lines();
  CHECK(entered, "the updater entered");
  CHECK(u.length == 0x37000 && u.sum == 0xAFB336B4u && u.family == KC_FAMILY, "with %X %X %X", u.length,
        u.sum, u.family);
  CHECK(l.size() == 2 && l[1] == "ok", "its ok first: %s", usbOut.c_str());
  CHECK(host::usbHeld, "the OUT endpoint held before the ok: the image waits in the computer");
  CHECK(usbOffs == 0, "the port stays on the bus (the computer keeps it open)");
}

KC_TEST(usblink_update_line_ended_cr_lf) {
  bool entered = updateRun({{500, fam("update 37000 afb336b4 FAM\r\n")}});
  CHECK(!entered && usbOut == "err command\n", "commands are upper case: %s", usbOut.c_str());
  entered = updateRun({{500, fam("UPDATE 37000 afb336b4 FAM\r\n")}});
  CHECK(entered && usbOut == "ok\n", "CR LF, hex either case: %s", usbOut.c_str());
}

KC_TEST(usblink_update_refused_before_anything) {
  const char* bad[][2] = {
      {"UPDATE 37000 AFB336B4 OTHER\n", "err family"},  // another board's image
      {"UPDATE 37001 AFB336B4 FAM\n", "err argument"},  // not whole pages
      {"UPDATE 100 AFB336B4 FAM\n", "err argument"},    // no header page
      {"UPDATE 6C100 AFB336B4 FAM\n", "err argument"},  // past the games' area
      {"UPDATE 37000 AFB336B4\n", "err argument"},
      {"UPDATE 37000 AFB336B4 FAM 1\n", "err argument"},
      {"UPDATE 37000 AFB336B4 FAM\nXY", "err argument"},  // the image before the ok
  };
  for (auto& b : bad) {
    bool entered = updateRun({{500, fam(b[0])}, {1500, "BYE\n"}});
    std::vector<std::string> l = lines();
    CHECK(!entered, "%s: not entered", b[0]);
    CHECK(l.size() == 2 && l[0] == b[1] && l[1] == "ok", "%s: %s", b[0], usbOut.c_str());
  }
  bool entered = updateRun({{500, fam("UPDATE 37000 AFB336B4 FAM\n")}, {1500, "BYE\n"}}, nullptr, false);
  CHECK(!entered && usbOut == "err updater\nok\n", "the updater not whole: %s", usbOut.c_str());
  CHECK(!host::usbHeld, "and the port left as it was");
}

KC_TEST(usblink_update_busy_in_a_game) {
  linkBoot();
  keys({{400, 460, BTN_A}, {2500, 4200, (uint8_t)(BTN_B | BTN_A)}});  // play the first card, then leave it
  send(1500, fam("UPDATE 37000 AFB336B4 FAM\n"));
  bool entered = false;
  try {
    mainUntil(5000);
  } catch (host::Update&) {
    entered = true;
  }
  usblink::hostReset();
  CHECK(!entered && usbOut == "err busy\n", "a round is never ended from the computer: %s", usbOut.c_str());
}

KC_TEST(usblink_unknown_commands) {
  linkBoot();
  send(500, "INFO\n");
  send(600, "INFOX\n");
  send(700, "info\n");
  send(800, "INFO 1\n");
  send(900, "BYE\n");
  mainUntil(1500);
  std::vector<std::string> l = lines();
  CHECK(l.size() == 5, "five replies: %zu", l.size());
  if (l.size() == 5) {
    for (int i = 1; i <= 3; i++) CHECK(l[i] == "err command", "%d: %s", i, l[i].c_str());
  }
  CHECK(sessions == 1, "they don't end the session: %d", sessions);
}

KC_TEST(usblink_a_reply_of_whole_packets_ends_with_a_zero_length_one) {
  linkBoot();
  save::storeItem(ITEM_BADGE, "ABCDEFGHIJKLMNOPQRSTUVWXYZ1234", 30);  // "ok " + 60 hex + LF = 64 bytes
  send(500, "ITEM 8\n");
  send(1000, "BYE\n");
  mainUntil(1500);
  CHECK(usbPackets.size() == 3 && usbPackets[0] == 64 && usbPackets[1] == 0 && usbPackets[2] == 3,
        "64, then 0 (the Mac hands data on only when a transfer ends), then BYE's 3: %zu packets", usbPackets.size());
}
