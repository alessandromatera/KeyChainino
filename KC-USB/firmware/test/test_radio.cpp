/*
 * test_radio.cpp — radio.h: our packets as BLE advertising PDUs, the
 * filter, the board's id and address, session access addresses, and the
 * board's radio over the simulated air (air.h).
 */
#include "air.h"
#include "radio.h"
#include "tests.h"

namespace {

const uint8_t ADDR[6] = {0x11, 0x22, 0x33, 0x44, 0x55, 0xC6};
const uint8_t BOARD_MAC[6] = {0x43, 0xD2, 0x54, 0x5E, 0x3D, 0x0C};  // a board's UID 43d2545e3d0cd43c, less its sum

uint32_t xs = 7;
uint32_t rnd32() {
  xs ^= xs << 13;
  xs ^= xs >> 17;
  xs ^= xs << 5;
  return xs;
}

}  // namespace

KC_TEST(radio_pdu_round_trip) {
  uint8_t body[radio::BODY_MAX];
  for (uint8_t i = 0; i < sizeof(body); i++) body[i] = (uint8_t)(i * 7 + 1);
  uint8_t pdu[RPHY_PDU_MAX];
  uint8_t n = radio::buildPdu(pdu, ADDR, radio::T_DATA, body, radio::BODY_MAX);
  CHECK(n == RPHY_PDU_MAX, "a full packet is %u bytes, not the legacy maximum 39", n);
  CHECK(pdu[0] == 0x42, "ADV_NONCONN_IND with a random address: header 0x42, got %02x", pdu[0]);
  CHECK(pdu[1] == n - 2, "length byte %u for %u bytes", pdu[1], n);
  CHECK(!memcmp(pdu + 2, ADDR, 6), "AdvA first, as given");
  CHECK(pdu[8] == 30 && pdu[9] == 0xFF && pdu[10] == 0xFF && pdu[11] == 0xFF, "manufacturer data, company 0xFFFF");
  CHECK(pdu[12] == 'K' && pdu[13] == 'C' && pdu[14] == radio::PROTOCOL && pdu[15] == radio::T_DATA, "KC head");
  radio::Packet p;
  CHECK(radio::parsePdu(pdu, n, p) == radio::P_OURS, "parsed as ours");
  CHECK(p.type == radio::T_DATA && p.len == radio::BODY_MAX && !memcmp(p.body, body, p.len), "body back");
  CHECK(p.from == 0x44332211u, "the sender's id is AdvA's low 4 bytes: %08x", (unsigned)p.from);

  uint8_t m = radio::buildPdu(pdu, ADDR, radio::T_BEACON, body, 4, "KC-1A2B");
  CHECK(m == 2 + 6 + 9 + 4 + 4 + 4, "with a name: %u bytes", m);
  CHECK(pdu[8] == 8 && pdu[9] == 0x09 && !memcmp(pdu + 10, "KC-1A2B", 7), "Complete Local Name first");
  CHECK(radio::parsePdu(pdu, m, p) == radio::P_OURS && p.type == radio::T_BEACON && p.len == 4, "still ours after a name");
  CHECK(radio::buildPdu(pdu, ADDR, radio::T_DATA, body, radio::BODY_MAX + 1) == 0, "too long: refused");
  CHECK(radio::buildPdu(pdu, ADDR, radio::T_DATA, body, radio::BODY_MAX, "KC") == 0, "name + full body: refused");
  CHECK(radio::buildPdu(pdu, ADDR, radio::T_DATA, body, radio::BODY_MAX - 4, "KC") != 0, "a short name fits a shorter body");
}

KC_TEST(radio_filter_keeps_only_ours) {
  uint8_t body[4] = {1, 2, 3, 4};
  uint8_t pdu[RPHY_PDU_MAX];
  uint8_t n = radio::buildPdu(pdu, ADDR, radio::T_HELLO, body, 4);
  radio::Packet p;
  uint8_t x[RPHY_PDU_MAX];

  memcpy(x, pdu, n);
  x[10] = 0x4C;  // Apple's company ID
  x[11] = 0x00;
  CHECK(radio::parsePdu(x, n, p) == radio::P_FOREIGN, "another company ID");
  memcpy(x, pdu, n);
  x[13] = 'X';
  CHECK(radio::parsePdu(x, n, p) == radio::P_FOREIGN, "no KC magic");
  memcpy(x, pdu, n);
  x[14] = radio::PROTOCOL + 1;
  CHECK(radio::parsePdu(x, n, p) == radio::P_OTHER_PROTOCOL, "a newer KC protocol is told apart");
  memcpy(x, pdu, n);
  x[0] = 0x40;  // ADV_IND
  CHECK(radio::parsePdu(x, n, p) == radio::P_FOREIGN, "connectable advertising isn't ours");
  CHECK(radio::parsePdu(pdu, (uint8_t)(n - 1), p) == radio::P_FOREIGN, "length byte disagrees: dropped");
  memcpy(x, pdu, n);
  x[8] = 40;  // an AD structure running past the end
  CHECK(radio::parsePdu(x, n, p) == radio::P_FOREIGN, "malformed AD: dropped");

  /* A phone-like advertisement: flags, then Apple manufacturer data. */
  const uint8_t phone[] = {0x40, 17, 1, 2, 3, 4, 5, 0x46, 2, 0x01, 0x1A, 7, 0xFF, 0x4C, 0x00, 0x10, 2, 0x0B, 0x00};
  CHECK(radio::parsePdu(phone, sizeof(phone), p) == radio::P_FOREIGN, "a phone's advert");
  /* Ours after a flags structure (a phone app could add one). */
  uint8_t y[RPHY_PDU_MAX];
  y[0] = 0x42;
  memcpy(y + 2, ADDR, 6);
  y[8] = 2;
  y[9] = 0x01;
  y[10] = 0x06;
  memcpy(y + 11, pdu + 8, n - 8);
  y[1] = (uint8_t)(n - 2 + 3);
  CHECK(radio::parsePdu(y, (uint8_t)(n + 3), p) == radio::P_OURS && p.type == radio::T_HELLO, "found after other AD");
}

KC_TEST(radio_ids_from_the_chip) {
  uint32_t id = radio::idFromMac(BOARD_MAC);
  CHECK(id != 0 && id == radio::idFromMac(BOARD_MAC), "a board's id is stable and not 0: %08x", (unsigned)id);
  uint8_t a[6];
  radio::addressFromMac(BOARD_MAC, a);
  CHECK((a[5] & 0xC0) == 0xC0, "a static random address: top bits 11 (%02x)", a[5]);
  CHECK(((uint32_t)a[0] | a[1] << 8 | a[2] << 16 | (uint32_t)a[3] << 24) == id, "the id is the address's low 4 bytes");
  CHECK(radio::macLooksReal(BOARD_MAC), "a board's address is real");
  const uint8_t blank[6] = {0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF}, zero[6] = {};
  CHECK(!radio::macLooksReal(blank) && !radio::macLooksReal(zero), "erased or zero: not real");
  /* WCH gives addresses in sequence: neighbours must not land close. */
  static uint32_t ids[2000];
  uint8_t m[6];
  memcpy(m, BOARD_MAC, 6);
  for (int i = 0; i < 2000; i++) {
    m[0] = (uint8_t)i;
    m[1] = (uint8_t)(i >> 8);
    ids[i] = radio::idFromMac(m);
  }
  int same = 0;
  for (int i = 0; i < 2000; i++)
    for (int j = i + 1; j < 2000; j++)
      if (ids[i] == ids[j]) same++;
  CHECK(same == 0, "2000 boards in sequence: %d ids repeat", same);
}

KC_TEST(radio_access_addresses_follow_the_rules) {
  CHECK(!radio::validAccessAddress(radio::ADV_AA), "the advertising address itself");
  CHECK(!radio::validAccessAddress(radio::ADV_AA ^ 0x00010000u), "one bit away from it");
  CHECK(!radio::validAccessAddress(0x5A5A5A5Au), "four equal bytes");
  CHECK(!radio::validAccessAddress(0x0F80F0F1u), "seven zeros in a row");
  CHECK(!radio::validAccessAddress(0x55555555u), "too many transitions (and equal bytes)");
  CHECK(!radio::validAccessAddress(0x02A5C3E1u), "fewer than 2 transitions in the top six bits");
  CHECK(radio::validAccessAddress(0x50654C2Du), "an ordinary one passes");
  int bad = 0, asym = 0;
  for (int i = 0; i < 20000; i++) {
    uint32_t a = rnd32() | 1, b = rnd32() | 1;
    uint32_t aa = radio::sessionAccessAddress(a, b);
    if (!radio::validAccessAddress(aa)) bad++;
    if (aa != radio::sessionAccessAddress(b, a) || radio::pairTag(a, b) != radio::pairTag(b, a) ||
        radio::pairCode(a, b) != radio::pairCode(b, a) || radio::pairCode(a, b) > 99)
      asym++;
  }
  CHECK(bad == 0, "%d session addresses broke the rules", bad);
  CHECK(asym == 0, "%d pairs got a different address, tag or code depending on who asked", asym);
}

KC_TEST(radio_air_time_and_power) {
  CHECK(radio::airUs(39, radio::PHY_1M) == 376, "a full packet at 1M: 376 us, got %u", radio::airUs(39, radio::PHY_1M));
  CHECK(radio::airUs(39, radio::PHY_2M) == 192, "at 2M: 192 us, got %u", radio::airUs(39, radio::PHY_2M));
  CHECK(radio::txPowerCode(0) == 0x12, "0 dBm");
  CHECK(radio::txPowerCode(-5) == 0x0A, "-5 dBm");
  CHECK(radio::txPowerCode(-4) == 0x0A, "-4 rounds down to -5");
  CHECK(radio::txPowerCode(9) == 0x1F, "capped at +4 dBm");
  CHECK(radio::txPowerCode(-40) == 0x01, "the weakest is -25 dBm");
}

KC_TEST(radio_send_and_receive_over_the_air) {
  air::reset(3);
  air::Board* a = air::add(1);
  air::Board* b = air::add(2);
  air::setRssi(a, b, -52);
  air::use(a);
  CHECK(!radio::isOn(), "off until begin()");
  CHECK(radio::begin(), "a on");
  uint32_t ida = radio::myId();
  air::use(b);
  CHECK(radio::begin(), "b on");
  radio::listen(38);
  air::advanceTo(1000);
  air::use(a);
  uint8_t body[3] = {9, 8, 7};
  CHECK(radio::send(radio::T_BEACON, body, 3, 38), "sent");
  CHECK(radio::state() == RPHY_TX, "sending");
  air::advanceTo(2000);
  uint32_t at;
  CHECK(radio::sent(&at) && !radio::sent(), "the end reported once");
  CHECK(radio::state() == RPHY_IDLE, "idle after a plain send");
  air::use(b);
  radio::Packet p;
  CHECK(radio::receive(p), "heard");
  CHECK(p.from == ida && p.type == radio::T_BEACON && p.len == 3 && p.body[2] == 7, "intact, from a");
  CHECK(p.rssi >= -54 && p.rssi <= -50 && p.channel == 38, "rssi %d, channel %u", p.rssi, p.channel);
  CHECK(radio::state() == RPHY_RX, "still listening");
  radio::service();  // the main loop listens again after the frame
  /* Another channel, a foreign advert, the radio off. */
  air::use(a);
  radio::send(radio::T_BEACON, body, 3, 39);
  air::advanceTo(3000);
  air::use(b);
  CHECK(!radio::receive(p), "a packet on 39 isn't heard on 38");
  air::use(a);
  const uint8_t phone[] = {0x40, 9, 1, 2, 3, 4, 5, 0x46, 2, 0x01, 0x1A};
  radio::sendPdu(phone, sizeof(phone), 38);
  air::advanceTo(4000);
  air::use(b);
  uint32_t foreign = radio::counts().foreign;
  CHECK(!radio::receive(p) && radio::counts().foreign == foreign + 1, "a foreign packet is counted and dropped");
  radio::end();
  CHECK(!radio::isOn() && radio::state() == RPHY_OFF, "off");
  air::reset();
}
