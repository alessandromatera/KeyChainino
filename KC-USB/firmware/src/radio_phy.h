/*
 * radio_phy.h — the raw radio under radio.cpp: send one packet, listen,
 * hand over what was heard. One implementation per platform:
 *
 *   src/radio_phy.cpp  the CH592's radio, our driver (the builds with the
 *                      radio: RADIO=1, the games' default, and the radio
 *                      test builds)
 *   test/air.cpp       a simulated air between several boards (make test)
 *
 * The simulator's model of the radio itself (two boards on one air, every
 * register access logged) is simulator/tools/radio_air.mjs.
 *
 * Packets are BLE link-layer PDUs as they go on air, without preamble,
 * access address or CRC: byte 0 the header (PDU type, TxAdd), byte 1 the
 * payload length, then the payload. The radio adds and checks the rest.
 * Only frames with a good CRC are handed over.
 *
 * C linkage (extern "C"), so C code could call it too.
 */
#ifndef KC_RADIO_PHY_H
#define KC_RADIO_PHY_H

#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define RPHY_PDU_MAX 39  // header 2 + AdvA 6 + 31 bytes of data: a legacy advertising PDU
#define RPHY_RING 3      // the ring's slots: up to 2 frames heard and not yet taken (1 waits, 2 now and then
                         // in a crowd: radio_phy.cpp "The ring"; was 5 until Q18 step 7d, 544 B of RAM)

/* rphy_state() */
#define RPHY_OFF 0   // powered down (rphy_on() not called, or rphy_off())
#define RPHY_IDLE 1  // on, neither sending nor listening
#define RPHY_TX 2    // sending one packet
#define RPHY_RX 3    // listening, until rphy_stop() or another rphy_tx()/rphy_rx()

/* rphy_tx() / rphy_rx() phy argument */
#define RPHY_1M 1
#define RPHY_2M 2

typedef struct {
  uint8_t pdu[RPHY_PDU_MAX];  // header, length, payload
  uint8_t len;                // bytes in pdu: 2 + the payload length
  int8_t rssi;                // dBm, as the radio reports it
  uint8_t channel;            // BLE channel index 0..39 it was heard on
  uint32_t ageUs;             // how long ago it ended (its last bit), when taken
} rphy_frame;

typedef struct {
  uint32_t frames;    // heard with a good CRC and handed over
  uint32_t crcBad;    // heard with a bad CRC (dropped)
  uint32_t overflow;  // dropped: the ring was full
  uint32_t tooLong;   // dropped: longer than a legacy advertising PDU
  uint32_t filtered;  // dropped: not a KC packet, with the filter on (rphy_setFilter)
  uint32_t sent;      // packets sent to the end
  uint16_t isrMaxUs;  // the longest the radio's interrupt took, in us (its body, all of it)
  uint16_t txCallMaxUs;  // the longest rphy_tx() took: until the radio sends (the set-up, the PLL wait)
  uint16_t rxCallMaxUs;  // the longest a listen took to start (rphy_rx(), or again in rphy_service())
} rphy_stats;

/* Power the radio up and calibrate it at this TX power (radio.cpp's
   txPowerCode(); up to ~12 ms of calibration, interrupts stay on).
   1 = on. Call again after every deep sleep: the radio's registers don't
   keep their set-up through one. */
int rphy_on(uint8_t txPower);

/* Stop whatever runs, its interrupt off, its clock off: costs nothing
   until rphy_on() again. Safe when already off. */
void rphy_off(void);

uint8_t rphy_state(void);

/* Send one packet (len bytes of pdu, copied) on BLE channel 0..39, with
   that access address and phy. Returns once the radio has started (after
   the PLL's settle, ~0.4 ms: rphy_txStartUs()); the radio then sends by itself
   and rphy_txDone() reports the end. listenAfter: from the interrupt at
   the end, listen on the same channel, address and phy (as rphy_rx()).
   Ends a listen in progress. */
void rphy_tx(const uint8_t* pdu, uint8_t len, uint8_t channel, uint32_t aa, uint8_t phy, int listenAfter);

/* Listen on a channel until rphy_stop() or rphy_tx(): after each frame
   rphy_service() starts listening again. */
void rphy_rx(uint8_t channel, uint32_t aa, uint8_t phy);

/* The radio's work its interrupt leaves to the main loop, which the
   interrupt wakes (WFI): listening again after a frame, turning round to
   listen after a send (listenAfter), switching off after a send. Call it
   often; it costs nothing when there's nothing to do. Kept out of the
   interrupt because each access to the radio's registers takes about 2 us
   on the chip (measured 2026-11-12), so a restart there cost
   the scan more than its 25 us margin. */
void rphy_service(void);

/* Hand over only KC packets (ADV_NONCONN_IND whose first AD is our
   manufacturer data: company ID, then 'K' 'C'), dropping the rest in the
   interrupt (counted: filtered), so a busy room's adverts don't fill the
   ring. companyId 0: everything (the radio test's beacon and sniffer). */
void rphy_setFilter(uint16_t companyId);

/* Measured on the chip: how long rphy_tx() takes until the radio sends
   (an average), and one read of the radio's LL and RF registers (at
   rphy_on()), in ns. */
uint16_t rphy_txStartUs(void);
void rphy_regNs(uint16_t* llNs, uint16_t* rfNs);

/* How long the last rphy_on() took (the start-up and calibration), in us:
   most of a short radio wake's time. 0 = not started. */
uint16_t rphy_onUs(void);

/* Stop sending or listening; the radio stays on (IDLE). */
void rphy_stop(void);

/* 1 once after each packet sent, with how long ago it ended. */
int rphy_txDone(uint32_t* ageUs);

/* The oldest frame heard and not yet taken; 0 = none. */
int rphy_take(rphy_frame* f);

/* The chip's factory address: the 6 bytes WCH keeps in its information
   flash (0x7F018), the first 6 of the 8-byte unique ID the bootloader
   shows (the last 2 are their checksum). */
void rphy_mac(uint8_t out[6]);

/* The radio's clock, in us: free-running, wraps after 71 minutes; only
   differences mean anything. Stops while the chip sleeps (the radio is
   off then anyway). */
uint32_t rphy_nowUs(void);

const rphy_stats* rphy_getStats(void);
void rphy_clearStats(void);

#ifdef __cplusplus
}
#endif

#endif
