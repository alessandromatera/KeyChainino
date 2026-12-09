/*
 * radio.cpp — our packets as BLE advertising PDUs, the board's id, and the
 * board's radio on radio_phy.h (radio.h has the format).
 *
 * The framing half is plain code and is in every build (unused, the
 * linker drops it). The board's radio is compiled only with KC_RADIO:
 * without it the stock firmware never refers to the phy, whose chip side
 * (radio_phy.cpp) it doesn't build.
 */
#include "radio.h"

#include <string.h>

#include "hw.h"
#include "sys.h"

namespace radio {

/* ---------------------------------------------------------------- *
 *  Framing                                                           *
 * ---------------------------------------------------------------- */

#define PDU_ADV_NONCONN_IND 0x02
#define PDU_TXADD_RANDOM 0x40
#define AD_COMPLETE_NAME 0x09
#define AD_MANUFACTURER 0xFF
#define ADVA_LEN 6
#define AD_MAX 31

uint8_t buildPdu(uint8_t* pdu, const uint8_t* addr, uint8_t type, const uint8_t* body, uint8_t len,
                 const char* name) {
  uint8_t nameLen = name ? (uint8_t)strlen(name) : 0;
  if (nameLen > LOCAL_NAME_MAX) nameLen = LOCAL_NAME_MAX;
  uint8_t ad = (uint8_t)((nameLen ? 2 + nameLen : 0) + 4 + HEAD + len);
  if (ad > AD_MAX) return 0;
  uint8_t n = 0;
  pdu[n++] = PDU_ADV_NONCONN_IND | PDU_TXADD_RANDOM;
  pdu[n++] = (uint8_t)(ADVA_LEN + ad);
  for (uint8_t i = 0; i < ADVA_LEN; i++) pdu[n++] = addr[i];
  if (nameLen) {
    pdu[n++] = (uint8_t)(1 + nameLen);
    pdu[n++] = AD_COMPLETE_NAME;
    for (uint8_t i = 0; i < nameLen; i++) pdu[n++] = (uint8_t)name[i];
  }
  pdu[n++] = (uint8_t)(3 + HEAD + len);  // type byte, company ID, our head, body
  pdu[n++] = AD_MANUFACTURER;
  pdu[n++] = (uint8_t)(COMPANY_ID & 0xFF);
  pdu[n++] = (uint8_t)(COMPANY_ID >> 8);
  pdu[n++] = MAGIC_0;
  pdu[n++] = MAGIC_1;
  pdu[n++] = PROTOCOL;
  pdu[n++] = type;
  for (uint8_t i = 0; i < len; i++) pdu[n++] = body[i];
  return n;
}

static uint32_t idOfAddress(const uint8_t* a) {
  return (uint32_t)a[0] | ((uint32_t)a[1] << 8) | ((uint32_t)a[2] << 16) | ((uint32_t)a[3] << 24);
}

uint8_t parsePdu(const uint8_t* pdu, uint8_t len, Packet& p) {
  if (len < 2 + ADVA_LEN || pdu[1] + 2 != len) return P_FOREIGN;
  if ((pdu[0] & 0x0F) != PDU_ADV_NONCONN_IND) return P_FOREIGN;
  uint8_t at = 2 + ADVA_LEN;
  while (at < len) {
    uint8_t l = pdu[at];
    if (l == 0) break;                  // the rest is padding
    if (at + 1 + l > len) return P_FOREIGN;  // malformed
    const uint8_t* d = pdu + at + 1;    // d[0] is the AD type
    if (d[0] == AD_MANUFACTURER && l >= 3 + HEAD && (d[1] | (d[2] << 8)) == COMPANY_ID && d[3] == MAGIC_0 &&
        d[4] == MAGIC_1) {
      if (d[5] != PROTOCOL) return P_OTHER_PROTOCOL;
      p.from = idOfAddress(pdu + 2);
      p.type = d[6];
      p.len = (uint8_t)(l - 3 - HEAD);
      if (p.len > BODY_MAX) return P_FOREIGN;
      memcpy(p.body, d + 7, p.len);
      return P_OURS;
    }
    at = (uint8_t)(at + 1 + l);
  }
  return P_FOREIGN;
}

/* MurmurHash3's finaliser: every input bit moves about half the output. */
static uint32_t mix(uint32_t h) {
  h ^= h >> 16;
  h *= 0x85EBCA6Bu;
  h ^= h >> 13;
  h *= 0xC2B2AE35u;
  h ^= h >> 16;
  return h;
}

bool macLooksReal(const uint8_t* mac) {
  bool zeros = true, ones = true;
  for (uint8_t i = 0; i < 6; i++) {
    if (mac[i] != 0x00) zeros = false;
    if (mac[i] != 0xFF) ones = false;
  }
  return !zeros && !ones;
}

uint32_t idFromMac(const uint8_t* mac) {
  uint32_t lo = idOfAddress(mac);
  uint32_t hi = (uint32_t)mac[4] | ((uint32_t)mac[5] << 8);
  uint32_t id = mix(lo ^ mix(hi + 0x4B43u));
  return id ? id : 1;
}

void addressFromMac(const uint8_t* mac, uint8_t* addr) {
  uint32_t id = idFromMac(mac);
  uint32_t h = mix(id ^ 0xA5A5A5A5u);
  for (uint8_t i = 0; i < 4; i++) addr[i] = (uint8_t)(id >> (8 * i));
  addr[4] = (uint8_t)h;
  addr[5] = (uint8_t)(((h >> 8) & 0x3F) | 0xC0);  // a static random address
  if (id == 0xFFFFFFFFu && addr[4] == 0xFF && addr[5] == 0xFF) addr[4] = 0xFE;  // not all ones
}

/* The BLE rules for an access address (Core spec, Vol 6 Part B, 2.1.2),
   those that apply to the 1M and 2M PHYs. */
bool validAccessAddress(uint32_t aa) {
  if (aa == ADV_AA) return false;
  uint32_t d = aa ^ ADV_AA;
  if (d && !(d & (d - 1))) return false;  // one bit away from the advertising address
  uint8_t b0 = (uint8_t)aa;
  if ((uint8_t)(aa >> 8) == b0 && (uint8_t)(aa >> 16) == b0 && (uint8_t)(aa >> 24) == b0) return false;
  uint8_t run = 1, transitions = 0, topTransitions = 0;
  for (int8_t bit = 30; bit >= 0; bit--) {
    bool same = ((aa >> bit) & 1) == ((aa >> (bit + 1)) & 1);
    if (same) {
      if (++run > 6) return false;
    } else {
      run = 1;
      transitions++;
      if (bit >= 26) topTransitions++;  // between bits 31..26
    }
  }
  return transitions <= 24 && topTransitions >= 2;
}

uint32_t sessionAccessAddress(uint32_t a, uint32_t b) {
  uint32_t lo = a < b ? a : b, hi = a < b ? b : a;
  uint32_t h = mix(lo * 0x9E3779B1u ^ mix(hi ^ 0x5EED1E55u));
  for (uint32_t i = 1; !validAccessAddress(h); i++) h = mix(h + 0x9E3779B9u * i);
  return h;
}

uint16_t pairTag(uint32_t a, uint32_t b) {
  uint32_t lo = a < b ? a : b, hi = a < b ? b : a;
  return (uint16_t)(mix(lo ^ mix(hi + 0x7A6u)) >> 8);
}

uint8_t pairCode(uint32_t a, uint32_t b) {
  uint32_t lo = a < b ? a : b, hi = a < b ? b : a;
  return (uint8_t)(mix(mix(lo + 0xC0DEu) ^ hi) % 100);
}

uint16_t airUs(uint8_t len, uint8_t phy) {
  if (phy == PHY_2M) return (uint16_t)((2 + 4 + len + 3) * 4);  // 2-byte preamble at 2 Mbit/s
  return (uint16_t)((1 + 4 + len + 3) * 8);
}

uint8_t txPowerCode(int8_t dBm) {
  /* WCH's LL_TX_POWER_* values (its BLE library's header), dBm and code */
  static const int8_t DBM[] = {-25, -20, -15, -10, -8, -5, -3, -1, 0, 1, 2, 3, 4};
  static const uint8_t CODE[] = {0x01, 0x02, 0x03, 0x05, 0x07, 0x0A, 0x0C, 0x10, 0x12, 0x15, 0x18, 0x1B, 0x1F};
  uint8_t c = CODE[0];
  for (uint8_t i = 0; i < sizeof(DBM); i++)
    if (DBM[i] <= dBm) c = CODE[i];
  return c;
}

/* ---------------------------------------------------------------- *
 *  The board's radio                                                 *
 * ---------------------------------------------------------------- */

#if KC_RADIO

static Counts cnt;
static uint8_t mac[6], addr[6];
static uint32_t id;
static bool fakeMac;  // the factory address read as blank: a made-up one for this run

/* Worked out at every call from the phy (in the host tests each board has
   its own); a blank factory address is replaced once per run. */
static void ident() {
  uint8_t m[6];
  rphy_mac(m);
  if (!macLooksReal(m)) {
    if (!fakeMac) {
      for (uint8_t i = 0; i < 6; i++) mac[i] = (uint8_t)random(256);
      fakeMac = true;
    }
    memcpy(m, mac, 6);
  }
  memcpy(mac, m, 6);
  id = idFromMac(mac);
  addressFromMac(mac, addr);
}

bool begin(int8_t dBm) {
  ident();
  hw::idleFine(true);  // the loop answers the radio's interrupts at once (hw.h)
  bool ok = rphy_on(txPowerCode(dBm)) != 0;
  rphy_setFilter(0);
  return ok;
}

void end() {
  rphy_off();
  hw::idleFine(false);
}
bool isOn() { return rphy_state() != RPHY_OFF; }

uint32_t myId() {
  ident();
  return id;
}

const uint8_t* myAddress() {
  ident();
  return addr;
}

const uint8_t* chipMac() {
  ident();
  return mac;
}

uint32_t nowUs() { return rphy_nowUs(); }

bool send(uint8_t type, const uint8_t* body, uint8_t len, uint8_t channel, uint32_t aa, uint8_t phy,
          bool listenAfter, const char* name) {
  uint8_t pdu[RPHY_PDU_MAX];
  uint8_t n = buildPdu(pdu, myAddress(), type, body, len, name);
  if (!n) return false;
  rphy_tx(pdu, n, channel, aa, phy, listenAfter);
  return true;
}

void sendPdu(const uint8_t* pdu, uint8_t len, uint8_t channel, uint32_t aa, uint8_t phy, bool listenAfter) {
  rphy_tx(pdu, len, channel, aa, phy, listenAfter);
}

void listen(uint8_t channel, uint32_t aa, uint8_t phy) { rphy_rx(channel, aa, phy); }
void stop() { rphy_stop(); }
void service() { rphy_service(); }
void filterOurs(bool on) { rphy_setFilter(on ? COMPANY_ID : 0); }
uint16_t txStartUs() { return rphy_txStartUs(); }
uint8_t state() { return rphy_state(); }

bool sent(uint32_t* atUs) {
  uint32_t age;
  if (!rphy_txDone(&age)) return false;
  if (atUs) *atUs = nowUs() - age;
  return true;
}

bool receive(Packet& p) {
  rphy_frame f;
  while (rphy_take(&f)) {
    uint8_t r = parsePdu(f.pdu, f.len, p);
    if (r == P_OURS) {
      cnt.ours++;
      p.rssi = f.rssi;
      p.channel = f.channel;
      p.atUs = nowUs() - f.ageUs;
      return true;
    }
    if (r == P_OTHER_PROTOCOL) cnt.otherProtocol++;
    else cnt.foreign++;
  }
  return false;
}

bool receiveAny(Heard& h) {
  rphy_frame f;
  if (!rphy_take(&f)) return false;
  memcpy(h.pdu, f.pdu, f.len);
  h.len = f.len;
  h.rssi = f.rssi;
  h.channel = f.channel;
  h.atUs = nowUs() - f.ageUs;
  return true;
}

const Counts& counts() { return cnt; }
const rphy_stats& phyStats() { return *rphy_getStats(); }

void clearCounts() {
  cnt = Counts();
  rphy_clearStats();
}

#endif  // KC_RADIO

}  // namespace radio
