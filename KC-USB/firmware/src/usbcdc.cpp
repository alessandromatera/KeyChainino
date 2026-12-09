/*
 * usbcdc.cpp — the USB serial port (usbcdc.h), a class on our USB core
 * (usbdev.h): the CDC descriptors and requests, endpoints 1-3 and the calls the
 * firmware makes. Endpoint 0, the bus and the standard requests are the core's.
 *
 * The updater (updater/, KC_UPDATER) runs this same code from RAM with
 * interrupts off: poll() does what the interrupt does, adopt() takes over the
 * port the games left configured (the bus isn't reset, so the computer keeps
 * it open), and the OUT endpoint's buffer sits where the updater's start-up
 * doesn't zero it (updater/updater.h).
 */
#include "usbcdc.h"

#if KC_USB && !defined(KC_HOST)

#include <string.h>

#include "chip.h"
#include "usbdev.h"

namespace usbcdc {

/* The buffer the USB block writes the computer's packets into; a reply() goes from it too. The updater's:
   section .noinit (updater.ld), outside the bytes the games copy and the start-up zeroes. The games point
   the USB block at it before the copy (updater.h), so a packet that lands meanwhile is kept. */
#if KC_UPDATER
__attribute__((aligned(4), section(".noinit.usbcdc"))) uint8_t ep2[64];
#else
__attribute__((aligned(4))) uint8_t ep2[64];
#endif

namespace {

volatile uint8_t rxLen, rxAt;  // the packet held in ep2, and how far it has been read
volatile bool txBusy;
volatile bool holdRx;  // a reply from ep2 is on its way: the OUT endpoint waits for it (reply())
volatile bool dtrOn;
volatile uint8_t states;

/* The serial number's string descriptor: the chip's UID in hex, 16 characters, made when the port starts (a
   constant copied a packet at a time keeps the interrupt short: made a byte at a time from flash in it, each
   8-byte packet took ~230 us, the matrix's scan held off meanwhile). */
uint8_t uidString[2 + 2 * 16];

void makeUidString() {
  const volatile uint8_t* id = (const volatile uint8_t*)0x7F018;  // the chip's UID (hw::uid())
  uidString[0] = sizeof(uidString);
  uidString[1] = 3;
  for (uint32_t c = 0; c < 16; c++) {
    uidString[2 + 2 * c] = (uint8_t)"0123456789abcdef"[(id[c >> 1] >> (c & 1 ? 0 : 4)) & 15];
    uidString[3 + 2 * c] = 0;
  }
}

/* GET_LINE_CODING: 115200 8N1 (a serial port over USB has no rate; nothing depends on it). */
const uint8_t LINE_CODING[7] = {0x00, 0xC2, 0x01, 0x00, 0, 0, 8};

USBDEV_FAST void resetBulk() {
  R8_UEP1_CTRL = UEP_T_RES_NAK;  // DATA0, nothing to send, ever
  R8_UEP2_CTRL = UEP_R_RES_ACK;  // DATA0, ready
  R8_UEP3_CTRL = UEP_T_RES_NAK;  // DATA0, nothing to send yet
  rxLen = rxAt = 0;
  txBusy = holdRx = false;
}

USBDEV_FAST void releaseRx() {  // reply()'s text has gone from ep2 (or never will): it may take the next packet
  holdRx = false;
  R8_UEP2_CTRL = (R8_UEP2_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_ACK;
}

USBDEV_FAST void ep1In() { R8_UEP1_CTRL = (uint8_t)(((R8_UEP1_CTRL ^ RB_UEP_T_TOG) & ~MASK_UEP_T_RES) | UEP_T_RES_NAK); }

/* A packet from the computer: kept in ep2, and the endpoint answers NAK until
   it has been read (read()). */
USBDEV_FAST void ep2Out(uint8_t status) {
  if (!(status & RB_UIS_TOG_OK)) return;  // a repeat of the last packet (its ACK was lost)
  R8_UEP2_CTRL ^= RB_UEP_R_TOG;
  uint8_t n = R8_USB_RX_LEN;
  if (!n) return;
  rxAt = 0;
  rxLen = n;
  R8_UEP2_CTRL = (R8_UEP2_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_NAK;
}

USBDEV_FAST void ep3In() {
  R8_UEP3_CTRL = (uint8_t)(((R8_UEP3_CTRL ^ RB_UEP_T_TOG) & ~MASK_UEP_T_RES) | UEP_T_RES_NAK);
  txBusy = false;
  if (holdRx) releaseRx();
}

}  // namespace

}  // namespace usbcdc

/* ---- what the core asks of the class (usbdev.h) ---- */

namespace usbdev {
namespace cls {

const uint8_t DEVICE[18] = USBDEV_DEVICE(0x02, PID_SERIAL);  // communications (CDC)

const uint8_t CONFIG[67] = {
    9, 2, 67, 0, 2, 1, 0, 0x80, 50,      // two interfaces, bus powered, 100 mA
    9, 4, 0, 0, 1, 0x02, 0x02, 0x00, 0,  // interface 0: communications, ACM, no protocol; one endpoint
    5, 0x24, 0x00, 0x10, 0x01,           // CDC header, CDC 1.10
    5, 0x24, 0x01, 0x00, 0x01,           // call management: none, data interface 1
    4, 0x24, 0x02, 0x02,                 // ACM: line coding and control line state
    5, 0x24, 0x06, 0x00, 0x01,           // union: control 0, data 1
    7, 5, 0x81, 0x03, 64, 0, 1,          // endpoint 1 IN, interrupt, 64, every 1 ms (the notifications: never sent)
    9, 4, 1, 0, 2, 0x0A, 0x00, 0x00, 0,  // interface 1: data, two endpoints
    7, 5, 0x02, 0x02, 64, 0, 0,          // endpoint 2 OUT, bulk, 64
    7, 5, 0x83, 0x02, 64, 0, 0,          // endpoint 3 IN, bulk, 64
};
const uint8_t CONFIG_LEN = sizeof(CONFIG);
const uint8_t EP_IN = (1 << 1) | (1 << 3), EP_OUT = 1 << 2;

constexpr String PRODUCT_S("KC-USB");
const uint8_t* const PRODUCT = PRODUCT_S.bytes;
const uint8_t* const SERIAL = usbcdc::uidString;  // the UID, as tools/wch_flash.py prints it (made by begin())

void endpoints() {
  R8_UEP4_1_MOD = RB_UEP1_TX_EN;
  R8_UEP2_3_MOD = RB_UEP2_RX_EN | RB_UEP3_TX_EN;
  R16_UEP1_DMA = (uint16_t)(uintptr_t)ep0;  // never armed: never read
  R16_UEP2_DMA = (uint16_t)(uintptr_t)usbcdc::ep2;
  R16_UEP3_DMA = (uint16_t)(uintptr_t)ep0;  // send() points it at each reply
  R8_UEP1_T_LEN = 0;
  R8_UEP3_T_LEN = 0;
  usbcdc::states = 0;
}

USBDEV_FAST void reset(bool bus) {
  usbcdc::resetBulk();
  if (bus) usbcdc::dtrOn = false;
}

USBDEV_FAST void cleared(uint8_t ep) {
  if (ep == 0x02) {
    usbcdc::rxLen = usbcdc::rxAt = 0;
  } else if (ep == 0x83) {
    usbcdc::txBusy = false;
    if (usbcdc::holdRx) usbcdc::releaseRx();  // a reply() cut off: ep2 takes packets again
  }
}

USBDEV_FAST bool request(const Request& r, const uint8_t*& reply, uint16_t& len) {
  const bool in = r.type & 0x80;
  switch (r.request) {
    case 0x20:  // SET_LINE_CODING: its 7 bytes taken and dropped
      return !in;
    case 0x21:  // GET_LINE_CODING
      reply = usbcdc::LINE_CODING, len = sizeof(usbcdc::LINE_CODING);
      return in;
    case 0x22:  // SET_CONTROL_LINE_STATE: bit 0 DTR, bit 1 RTS
      if (in || r.length) return false;
      usbcdc::dtrOn = r.value & 1;
      usbcdc::states = (uint8_t)(usbcdc::states + 1);
      return true;
    case 0x23:  // SEND_BREAK
      return !in && !r.length;
    default:
      return false;
  }
}

USBDEV_FAST void transfer(uint8_t status) {
  switch (status & (MASK_UIS_TOKEN | MASK_UIS_ENDP)) {
    case UIS_TOKEN_IN | 1: usbcdc::ep1In(); break;
    case UIS_TOKEN_OUT | 2: usbcdc::ep2Out(status); break;
    case UIS_TOKEN_IN | 3: usbcdc::ep3In(); break;
    default: break;
  }
}

}  // namespace cls
}  // namespace usbdev

#if !KC_UPDATER
/* The USB interrupt: the core's work. Flash code, short: the matrix's scan waits for it. */
KC_ISR USBDEV_FAST void USB_IRQHandler(void) { usbdev::service(); }
#endif

/* ---- what the firmware calls ---- */

namespace usbcdc {

#if KC_UPDATER
void poll() { usbdev::service(); }

void adopt() {
  makeUidString();  // the updater's own (its start-up zeroed it): a GET_DESCRIPTOR may still come
  usbdev::adopt();
  R16_UEP2_DMA = (uint16_t)(uintptr_t)ep2;  // as the games left it (updater.h); again, to be sure
  dtrOn = true;  // the port was open
  states = 0;
  rxLen = rxAt = 0;
  txBusy = false;
  releaseRx();  // held by holdOut(): the page's bytes may come
}
#else
void begin() {
  makeUidString();
  usbdev::begin();
  NVIC_EnableIRQ(USB_IRQn);
}
#endif

void end() {
  NVIC_DisableIRQ(USB_IRQn);
  usbdev::end();
  rxLen = rxAt = 0;
  txBusy = holdRx = false;
  dtrOn = false;
}

bool configured() { return usbdev::configured(); }

uint8_t available() { return (uint8_t)(rxLen - rxAt); }

/* Read out: the next packet may come. */
inline void rxDone() {
  NVIC_DisableIRQ(USB_IRQn);
  rxLen = rxAt = 0;
  R8_UEP2_CTRL = (R8_UEP2_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_ACK;
  NVIC_EnableIRQ(USB_IRQn);
}

uint8_t take(uint8_t* dst, uint8_t max) {
  const uint8_t at = rxAt, len = rxLen;  // read once: the interrupt changes them only while nothing is held
  uint8_t n = (uint8_t)(len - at);
  if (n > max) n = max;
  const uint8_t* src = ep2 + at;
  if (!(((uintptr_t)dst | at | n) & 3)) {  // a word at a time (whole packets into an aligned buffer: the updater's)
    for (uint8_t i = 0; i < n; i += 4) *(uint32_t*)(dst + i) = *(const uint32_t*)(src + i);
  } else {
    for (uint8_t i = 0; i < n; i++) dst[i] = src[i];
  }
  rxAt = (uint8_t)(at + n);
  if (n && rxAt >= len) rxDone();
  return n;
}

void holdOut() {
  NVIC_DisableIRQ(USB_IRQn);
  R8_UEP2_CTRL = (R8_UEP2_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_NAK;
  NVIC_EnableIRQ(USB_IRQn);
}

int read() {
  if (rxAt >= rxLen) return -1;
  uint8_t c = ep2[rxAt];
  rxAt = (uint8_t)(rxAt + 1);
  if (rxAt >= rxLen) rxDone();
  return c;
}

bool canSend() { return usbdev::configured() && !txBusy; }

/* Endpoint 3 armed with n bytes from p. The interrupt held off by the caller. */
inline void arm(const uint8_t* p, uint8_t n) {
  R16_UEP3_DMA = (uint16_t)(uintptr_t)p;
  R8_UEP3_T_LEN = n;
  txBusy = true;  // before it is armed: the completion clears it (a lesson of the test builds' old port, 2026-11-12)
  R8_UEP3_CTRL = (R8_UEP3_CTRL & ~MASK_UEP_T_RES) | UEP_T_RES_ACK;
}

bool reply(const char* text, uint8_t n) {
  if (n > sizeof(ep2)) return false;
  NVIC_DisableIRQ(USB_IRQn);
  bool ok = canSend() && rxAt >= rxLen;  // nothing unread in ep2
  if (ok) {
    R8_UEP2_CTRL = (R8_UEP2_CTRL & ~MASK_UEP_R_RES) | UEP_R_RES_NAK;  // ep2 holds the reply now
    holdRx = true;
    memcpy(ep2, text, n);
    arm(ep2, n);
  }
  NVIC_EnableIRQ(USB_IRQn);
  return ok;
}

bool send(const uint8_t* p, uint8_t n) {
  if (n > 64) return false;
  NVIC_DisableIRQ(USB_IRQn);
  bool ok = canSend();
  if (ok) arm(p, n);
  NVIC_EnableIRQ(USB_IRQn);
  return ok;
}

void drop() {
  NVIC_DisableIRQ(USB_IRQn);
  R8_UEP3_CTRL = (R8_UEP3_CTRL & ~MASK_UEP_T_RES) | UEP_T_RES_NAK;
  txBusy = false;
  if (holdRx) releaseRx();
  NVIC_EnableIRQ(USB_IRQn);
}

bool dtr() { return dtrOn; }
uint8_t lineStates() { return states; }

}  // namespace usbcdc

#endif
