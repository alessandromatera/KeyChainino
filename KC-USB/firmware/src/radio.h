/*
 * radio.h — the KC's radio, as games and the engine see it: send one of
 * our packets, listen, take what was heard, this board's id. The link
 * protocol for two-player games (link.h) is built on it.
 *
 * Every packet on air is a legal BLE advertising PDU, ADV_NONCONN_IND
 * (non-connectable, not scannable), so a phone scanner such as nRF Connect
 * sees ours on the advertising channels:
 *
 *   header (2) | AdvA (6): the board's address | AD structures:
 *     [name (optional, the radio test's beacon)]
 *     len, 0xFF, COMPANY_ID (2, little end first), 'K', 'C', PROTOCOL, type, body (up to BODY_MAX)
 *
 * A packet is "ours" when the manufacturer data carries COMPANY_ID, the
 * magic "KC" and PROTOCOL; anything else is counted and dropped.
 *
 * The board's address is a BLE random static address worked out from the
 * chip's factory address (WCH's unique ID), so it is the same at every
 * start and differs between boards; its low 4 bytes are the board's id.
 *
 * Builds: the framing below (buildPdu, parsePdu, ids, access addresses,
 * channels) is plain code, compiled everywhere. "The board's radio" exists
 * only in builds with KC_RADIO (the stock build, RADIO=1 by default; the
 * radio test builds; the host tests), on src/radio_phy.h; make RADIO=0
 * builds a firmware with no radio.
 *
 * Off by default: begin() powers it up, end() off. Call end() before the
 * board sleeps, and begin() again after a wake.
 */
#ifndef KC_RADIO_H
#define KC_RADIO_H

#include <stdint.h>

#include "radio_phy.h"

namespace radio {

/* The company ID in the manufacturer data. 0xFFFF is the Bluetooth SIG's
   value "for internal use and testing": fine for a test, but not to ship.
   A company ID needs Bluetooth SIG
   membership; until then 0xFFFF and the magic keep us apart from others. */
constexpr uint16_t COMPANY_ID = 0xFFFF;
constexpr uint8_t MAGIC_0 = 'K';
constexpr uint8_t MAGIC_1 = 'C';
constexpr uint8_t PROTOCOL = 1;  // raise it when the packets change: older KCs then ignore newer ones

constexpr uint32_t ADV_AA = 0x8E89BED6;  // the advertising channels' access address
constexpr uint8_t CH_ADV_FIRST = 37;     // the advertising channels are 37, 38, 39

constexpr uint8_t PHY_1M = RPHY_1M;
constexpr uint8_t PHY_2M = RPHY_2M;

/* Packet types (the byte after PROTOCOL). */
constexpr uint8_t T_BEACON = 1;  // the radio test's "here I am"
constexpr uint8_t T_HELLO = 2;   // link: discovery and pairing (link.cpp)
constexpr uint8_t T_DATA = 3;    // link: a session's frames (link.cpp)
/* 4 and 5: taken (another firmware's, on an access address of its own). */

constexpr uint8_t HEAD = 4;  // 'K', 'C', PROTOCOL, type
constexpr uint8_t MFR_MAX = 31 - 4;          // manufacturer data after len, 0xFF and the company ID: 27
constexpr uint8_t BODY_MAX = MFR_MAX - HEAD;  // a type's own bytes: 23
constexpr uint8_t LOCAL_NAME_MAX = 8;              // an optional name in the packet takes from BODY_MAX

/* ---------------------------------------------------------------- *
 *  Framing (plain code, every build)                                 *
 * ---------------------------------------------------------------- */

/* One of our packets as heard. */
struct Packet {
  uint32_t from;     // the sender's id (the low 4 bytes of its address)
  uint8_t type;      // T_*
  uint8_t len;       // bytes in body
  uint8_t body[BODY_MAX];
  int8_t rssi;       // dBm
  uint8_t channel;   // 0..39
  uint32_t atUs;     // nowUs() when its last bit arrived
};

/* Build an ADV_NONCONN_IND from addr (6 bytes, ours), type and body; with
   a name (up to LOCAL_NAME_MAX characters) a Complete Local Name goes first, so
   a phone lists it by name. Returns its length (at most RPHY_PDU_MAX), or
   0 if it doesn't fit. */
uint8_t buildPdu(uint8_t* pdu, const uint8_t* addr, uint8_t type, const uint8_t* body, uint8_t len,
                 const char* name = nullptr);

/* What parsePdu() made of a frame. */
constexpr uint8_t P_OURS = 1;        // ours: p is filled in (not rssi, channel, atUs)
constexpr uint8_t P_FOREIGN = 0;     // not an advertisement of ours (other devices, phones)
constexpr uint8_t P_OTHER_PROTOCOL = 2;  // a KC packet with another PROTOCOL
uint8_t parsePdu(const uint8_t* pdu, uint8_t len, Packet& p);

/* The board's id and address from the chip's factory address. The id is
   never 0 (0 means "nobody" in the link's packets). */
uint32_t idFromMac(const uint8_t* mac);
void addressFromMac(const uint8_t* mac, uint8_t* addr);  // random static: top two bits 11
bool macLooksReal(const uint8_t* mac);  // not all 0x00 or all 0xFF

/* For a session between two boards: an access address that follows the
   BLE rules for one (validAccessAddress), the same whichever board asks;
   a 16-bit tag for the pair; and the 2-digit code both screens show while
   pairing (0..99). */
uint32_t sessionAccessAddress(uint32_t a, uint32_t b);
bool validAccessAddress(uint32_t aa);
uint16_t pairTag(uint32_t a, uint32_t b);
uint8_t pairCode(uint32_t a, uint32_t b);

/* Time on air of a PDU of len bytes (header and payload), with preamble,
   access address and CRC. */
uint16_t airUs(uint8_t len, uint8_t phy);

/* A TX power in dBm to the radio's TX power code (WCH's LL_TX_POWER_* values,
   R32_BB_TX_CTRL bits 30:25): the strongest at or
   below it, from -25 to +4 dBm (the board's cell can't feed more: 17 mA at
   +4.5 dBm, datasheet 20-4). */
uint8_t txPowerCode(int8_t dBm);

/* ---------------------------------------------------------------- *
 *  The board's radio (KC_RADIO builds)                               *
 * ---------------------------------------------------------------- */

/* Power up and calibrate (up to ~12 ms on the chip), at dBm (0 by
   default: 7.5 mA while sending, 7.1 mA while listening, datasheet 20-4,
   on top of the core). Reads the chip's address the first time. */
bool begin(int8_t dBm = 0);
void end();  // everything off: costs nothing until begin() again
bool isOn();

uint32_t myId();
const uint8_t* myAddress();  // 6 bytes, as on air (lowest byte first)
const uint8_t* chipMac();    // the factory address it comes from (6 bytes)
uint32_t nowUs();            // the radio's clock (radio_phy.h)

/* Send one of our packets on channel 0..39 (also ends a listen). Returns
   once the radio has started, about 0.1 ms; sent() tells the end. With
   listenAfter it listens on the same channel as soon as the packet is out
   (the turnaround is done in the radio's interrupt, in a few us). */
bool send(uint8_t type, const uint8_t* body, uint8_t len, uint8_t channel, uint32_t aa = ADV_AA,
          uint8_t phy = PHY_1M, bool listenAfter = false, const char* name = nullptr);
/* The same for a PDU built by the caller (buildPdu). */
void sendPdu(const uint8_t* pdu, uint8_t len, uint8_t channel, uint32_t aa = ADV_AA, uint8_t phy = PHY_1M,
             bool listenAfter = false);

/* Listen on a channel until stop(), send() or listen() again. */
void listen(uint8_t channel, uint32_t aa = ADV_AA, uint8_t phy = PHY_1M);
void stop();

/* The radio's work its interrupt leaves to the main loop (listening again
   after a frame, turning round after a send): call it every pass. link::
   service() does. */
void service();

/* Hand over only our packets (the others dropped in the interrupt, so a
   busy room doesn't fill the ring). begin() turns it off; link:: turns it
   on. */
void filterOurs(bool on);

/* How long a send takes to start on air, measured (rphy_txStartUs). */
uint16_t txStartUs();

/* RPHY_OFF, RPHY_IDLE, RPHY_TX, RPHY_RX */
uint8_t state();

/* Once after each packet sent; atUs: when it ended. */
bool sent(uint32_t* atUs = nullptr);

/* The next packet of ours heard, oldest first; others are counted
   (counts()) and dropped. */
bool receive(Packet& p);

/* The next frame heard, whatever it is (the radio test's sniffer). */
struct Heard {
  uint8_t pdu[RPHY_PDU_MAX];
  uint8_t len;
  int8_t rssi;
  uint8_t channel;
  uint32_t atUs;
};
bool receiveAny(Heard& h);

struct Counts {
  uint32_t ours, foreign, otherProtocol;
};
const Counts& counts();
const rphy_stats& phyStats();
void clearCounts();

}  // namespace radio

#endif
