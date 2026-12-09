/*
 * usbmsc.cpp — the bootloader's drive on our USB core (usbmsc.h, src/usbdev.h):
 * its descriptors, its two class requests, and the bulk endpoints between the
 * computer and msc.cpp. Runs from RAM with the rest of the drive (.drive,
 * tools/boot_ld.py; DRIVE, ram.h).
 */
#include "usbmsc.h"

#include "board.h"
#include "chip.h"
#include "msc.h"
#include "ram.h"
#include "usbdev.h"

namespace usbmsc {

namespace {

__attribute__((aligned(4))) uint8_t ep1[64];
__attribute__((aligned(4))) uint8_t ep2[64];
bool inArmed;

DRIVE void ep1In() {
  R8_UEP1_CTRL = (uint8_t)(((R8_UEP1_CTRL ^ RB_UEP_T_TOG) & ~MASK_UEP_T_RES) | UEP_T_RES_NAK);
  inArmed = false;
}

DRIVE void ep2Out(uint8_t status) {
  if (!(status & RB_UIS_TOG_OK)) return;  // a repeat of the last packet (its ACK was lost)
  R8_UEP2_CTRL ^= RB_UEP_R_TOG;
  msc::out(ep2, R8_USB_RX_LEN);
}

/* Endpoint 1 free and not halted: the next packet the drive has, if any. */
DRIVE void armIn() {
  if (inArmed || !usbdev::configured() || (R8_UEP1_CTRL & MASK_UEP_T_RES) == UEP_T_RES_STALL) return;
  int n = msc::in(ep1);
  if (n < 0) return;
  R8_UEP1_T_LEN = (uint8_t)n;
  R8_UEP1_CTRL = (R8_UEP1_CTRL & ~MASK_UEP_T_RES) | UEP_T_RES_ACK;
  inArmed = true;
}

}  // namespace

}  // namespace usbmsc

/* ---- what the core asks of the class (usbdev.h) ---- */

namespace usbdev {
namespace cls {

const uint8_t DEVICE[18] = USBDEV_DEVICE(0x00, PID_DRIVE);  // the class is the interface's

const uint8_t CONFIG[32] = {
    9, 2, 32, 0, 1, 1, 0, 0x80, 50,      // one interface, bus powered, 100 mA
    9, 4, 0, 0, 2, 0x08, 0x06, 0x50, 0,  // mass storage, SCSI, Bulk-Only Transport
    7, 5, 0x81, 0x02, 64, 0, 0,          // endpoint 1 IN, bulk, 64
    7, 5, 0x02, 0x02, 64, 0, 0,          // endpoint 2 OUT, bulk, 64
};
const uint8_t CONFIG_LEN = sizeof(CONFIG);
const uint8_t EP_IN = 1 << 1, EP_OUT = 1 << 2;

constexpr String PRODUCT_S("KC-USB drive");
constexpr String SERIAL_S(KC_DRIVE_SERIAL);  // board_id.h
const uint8_t* const PRODUCT = PRODUCT_S.bytes;
const uint8_t* const SERIAL = SERIAL_S.bytes;

DRIVE void endpoints() {
  R8_UEP4_1_MOD = RB_UEP1_TX_EN;
  R8_UEP2_3_MOD = RB_UEP2_RX_EN;
  R16_UEP1_DMA = (uint16_t)(uintptr_t)usbmsc::ep1;
  R16_UEP2_DMA = (uint16_t)(uintptr_t)usbmsc::ep2;
  R8_UEP1_T_LEN = 0;
}

DRIVE void reset(bool bus) {
  R8_UEP1_CTRL = UEP_T_RES_NAK;  // DATA0, nothing to send
  R8_UEP2_CTRL = UEP_R_RES_ACK;  // DATA0, ready
  usbmsc::inArmed = false;
  msc::reset();
}

DRIVE void cleared(uint8_t ep) {
  if (ep == 0x81) usbmsc::inArmed = false;
}

DRIVE bool request(const Request& r, const uint8_t*& reply, uint16_t& len) {
  static const uint8_t LUN0 = 0;
  if (r.request == 0xFE && (r.type & 0x80)) {  // GET_MAX_LUN: one unit, number 0
    reply = &LUN0, len = 1;
    return true;
  }
  if (r.request == 0xFF && !(r.type & 0x80) && !r.length) {  // Bulk-Only Mass Storage Reset
    msc::reset();
    return true;
  }
  return false;
}

DRIVE void transfer(uint8_t status) {
  switch (status & (MASK_UIS_TOKEN | MASK_UIS_ENDP)) {
    case UIS_TOKEN_IN | 1: usbmsc::ep1In(); break;
    case UIS_TOKEN_OUT | 2: usbmsc::ep2Out(status); break;
    default: break;
  }
}

}  // namespace cls
}  // namespace usbdev

namespace usbmsc {

DRIVE void begin() { usbdev::begin(); }

DRIVE void poll() {
  usbdev::service();
  armIn();
}

DRIVE void end() { usbdev::end(); }

}  // namespace usbmsc
