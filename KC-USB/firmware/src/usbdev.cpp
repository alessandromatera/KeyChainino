/*
 * usbdev.cpp — our USB device core (usbdev.h). Every program with USB builds it
 * (KC_USB): the games, the test builds and the tree with the serial port
 * (src/usbcdc.cpp), the updater with the same port polled, the bootloader with
 * the drive (boot/usbmsc.cpp; there it runs from RAM, in .drive: USBDEV_FAST and
 * USBDEV_CODE, usbdev.h).
 *
 * The register sequence is the one the bootloader's drive and the games' serial
 * port have used on the boards since 2026-11-24 and 2026-11-25, and WCH's
 * own CH59x device examples, from datasheet 17.2: RB_UC_INT_BUSY (NAK until each
 * transfer is dealt with), the DMA buffers, each endpoint's handshake and toggle
 * in R8_UEPn_CTRL. What it does as the USB 2.0 specification asks (chapter 9):
 * SET_ADDRESS taken after its status stage; a reply never longer than asked, a
 * zero-length packet after one that ends on a full packet; CLEAR_FEATURE
 * (ENDPOINT_HALT) on the endpoint the request names, its toggle back to DATA0;
 * whatever it doesn't know stalled.
 */
#include "usbdev.h"

#if KC_USB && !defined(KC_HOST)

#include <string.h>

#include "board.h"
#include "chip.h"
namespace usbdev {

#if KC_UPDATER
__attribute__((aligned(4), section(".noinit.usbdev"))) uint8_t ep0[EP0_SIZE + 4];
#else
__attribute__((aligned(4))) uint8_t ep0[EP0_SIZE + 4];
#endif

namespace {

constexpr uint32_t USB_PINS = PIN_BIT(PIN_USB_DM) | PIN_BIT(PIN_USB_DP);

constexpr String MAKER("KeyChainino");

uint8_t reqType;
const uint8_t* ctrlPtr;
uint16_t ctrlLeft;
bool ctrlZlp;          // the reply is shorter than asked and ended on a full packet: a zero-length one ends it
uint16_t ctrlOutLeft;  // a data stage from the computer still to come (taken, dropped)
uint8_t newAddr;
bool addrPending;
uint8_t config;

USBDEV_FAST void ep0Chunk() {
  const uint16_t n = ctrlLeft < EP0_SIZE ? ctrlLeft : EP0_SIZE;
  if (ctrlPtr != ep0) memcpy(ep0, ctrlPtr, n);  // a reply built in ep0 is one packet, already in place
  ctrlPtr += n;
  ctrlLeft = (uint16_t)(ctrlLeft - n);
  R8_UEP0_T_LEN = (uint8_t)n;
}

/* Endpoint n's R8_UEPn_CTRL: 0x40008022 + 4n (datasheet 17.2.2). */
USBDEV_CODE inline volatile uint8_t& epCtrl(uint8_t n) { return (&R8_UEP0_CTRL)[4 * n]; }

/* An endpoint address the class has (1..3, IN or OUT). */
USBDEV_FAST bool known(uint8_t ep) {
  const uint8_t n = ep & 0x7F;
  return n >= 1 && n <= 3 && ((((ep & 0x80) ? cls::EP_IN : cls::EP_OUT) >> n) & 1);
}

USBDEV_FAST bool halted(uint8_t ep) {
  if (!known(ep)) return false;
  const uint8_t c = epCtrl(ep & 0x7F);
  return (ep & 0x80) ? (c & MASK_UEP_T_RES) == UEP_T_RES_STALL : (c & MASK_UEP_R_RES) == UEP_R_RES_STALL;
}

/* Set or clear an endpoint's halt; false (a stall) for one we don't have. Cleared: DATA0, and the class drops
   what it had on it. */
USBDEV_FAST bool halt(uint8_t ep, bool on) {
  if (!known(ep)) return (ep & 0x7F) == 0 && !on;  // endpoint 0: nothing to clear
  volatile uint8_t& c = epCtrl(ep & 0x7F);
  if (on) {
    c = (ep & 0x80) ? (uint8_t)((c & ~MASK_UEP_T_RES) | UEP_T_RES_STALL)
                    : (uint8_t)((c & ~MASK_UEP_R_RES) | UEP_R_RES_STALL);
  } else {
    c = (ep & 0x80) ? UEP_T_RES_NAK : UEP_R_RES_ACK;
    cls::cleared(ep);
  }
  return true;
}

USBDEV_FAST void stall() {
  addrPending = false;
  ctrlOutLeft = 0;
  R8_UEP0_CTRL = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_STALL | UEP_T_RES_STALL;
}

USBDEV_FAST void setup() {
  Request r;
  r.type = reqType = ep0[0];
  r.request = ep0[1];
  r.value = (uint16_t)(ep0[2] | (ep0[3] << 8));
  r.index = (uint16_t)(ep0[4] | (ep0[5] << 8));
  r.length = (uint16_t)(ep0[6] | (ep0[7] << 8));
  const uint8_t recipient = r.type & 0x1F;
  const uint8_t* reply = nullptr;
  uint16_t len = 0;
  bool ok = true, takesData = false;
  addrPending = false;
  ctrlOutLeft = 0;

  if ((r.type & 0x60) == 0x00) {  // standard
    switch (r.request) {
      case 6: {  // GET_DESCRIPTOR
        const uint8_t type = r.value >> 8, i = r.value & 0xFF;
        if (type == 1) {
          reply = cls::DEVICE, len = sizeof(cls::DEVICE);
        } else if (type == 2) {
          reply = cls::CONFIG, len = cls::CONFIG_LEN;
        } else if (type == 3 && i == 0) {  // the languages: English (US)
          ep0[0] = 4, ep0[1] = 3, ep0[2] = 0x09, ep0[3] = 0x04;
          reply = ep0, len = 4;
        } else if (type == 3 && i < 4) {
          reply = i == 1 ? MAKER.bytes : i == 2 ? cls::PRODUCT : cls::SERIAL;
          len = reply[0];
        } else {
          ok = false;  // no qualifier, no BOS: a full-speed USB 2.0 device
        }
        break;
      }
      case 5:  // SET_ADDRESS: taken once its status stage is over
        newAddr = r.value & 0x7F;
        addrPending = true;
        break;
      case 9:  // SET_CONFIGURATION
        config = r.value & 0xFF;
        cls::reset(false);
        break;
      case 8:  // GET_CONFIGURATION
        ep0[0] = config;
        reply = ep0, len = 1;
        break;
      case 0:  // GET_STATUS: never self-powered, no remote wake; an endpoint's halt
        ep0[0] = recipient == 2 && halted(r.index & 0xFF);
        ep0[1] = 0;
        reply = ep0, len = 2;
        break;
      case 1:  // CLEAR_FEATURE
        if (recipient == 2 && r.value == 0) ok = halt(r.index & 0xFF, false);  // ENDPOINT_HALT
        else ok = recipient == 0;
        break;
      case 3:  // SET_FEATURE: an endpoint's halt only
        ok = recipient == 2 && r.value == 0 && (r.index & 0x7F) != 0 && halt(r.index & 0xFF, true);
        break;
      case 10:  // GET_INTERFACE
        ep0[0] = 0;
        reply = ep0, len = 1;
        break;
      case 11:  // SET_INTERFACE: there is only setting 0
        ok = r.value == 0;
        break;
      default:
        ok = false;
        break;
    }
  } else if ((r.type & 0x60) == 0x20 && recipient == 1) {  // the class's, to an interface
    ok = cls::request(r, reply, len);
    takesData = true;
  } else {
    ok = false;
  }

  if (!(r.type & 0x80) && r.length && !takesData) ok = false;  // no standard request takes data
  if (!ok) {
    stall();
    return;
  }
  if (!(r.type & 0x80) && r.length) {  // the data stage comes from the computer: take it (DATA1), then answer
    ctrlOutLeft = r.length;
    R8_UEP0_CTRL = RB_UEP_R_TOG | UEP_R_RES_ACK | UEP_T_RES_NAK;
    return;
  }
  if (r.type & 0x80) {  // a data stage: the reply, never longer than asked
    const uint16_t total = len < r.length ? len : r.length;
    ctrlPtr = reply;
    ctrlLeft = total;
    ctrlZlp = total < r.length && total % EP0_SIZE == 0 && total > 0;
    ep0Chunk();
  } else {  // straight to the status stage: a zero-length DATA1
    ctrlLeft = 0;
    ctrlZlp = false;
    R8_UEP0_T_LEN = 0;
  }
  R8_UEP0_CTRL = RB_UEP_R_TOG | RB_UEP_T_TOG | UEP_R_RES_ACK | UEP_T_RES_ACK;
}

USBDEV_FAST void ep0In() {
  if (addrPending) {  // SET_ADDRESS's status stage is over: the address counts from now
    R8_USB_DEV_AD = (R8_USB_DEV_AD & RB_UDA_GP_BIT) | newAddr;
    addrPending = false;
  }
  if ((reqType & 0x80) && (ctrlLeft || ctrlZlp)) {
    if (!ctrlLeft) ctrlZlp = false;
    ep0Chunk();
    R8_UEP0_CTRL ^= RB_UEP_T_TOG;
  } else {
    R8_UEP0_T_LEN = 0;
    R8_UEP0_CTRL = RB_UEP_R_TOG | UEP_R_RES_ACK | UEP_T_RES_NAK;
  }
}

USBDEV_FAST void ep0Out(uint8_t status) {
  if (ctrlOutLeft) {  // an OUT request's data
    if (!(status & RB_UIS_TOG_OK)) return;  // a repeat of the last packet
    const uint8_t n = R8_USB_RX_LEN;
    ctrlOutLeft = n >= ctrlOutLeft ? 0 : (uint16_t)(ctrlOutLeft - n);
    if (ctrlOutLeft) {
      R8_UEP0_CTRL ^= RB_UEP_R_TOG;  // more to come
      return;
    }
    R8_UEP0_T_LEN = 0;  // all in: the status stage, a zero-length DATA1 to the computer
    R8_UEP0_CTRL = RB_UEP_T_TOG | UEP_T_RES_ACK | UEP_R_RES_NAK;
    return;
  }
  R8_UEP0_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;  // an IN request's status stage: wait for the next SETUP
}

USBDEV_FAST void busReset() {
  R8_USB_DEV_AD = 0;
  R8_UEP0_CTRL = UEP_R_RES_ACK | UEP_T_RES_NAK;
  config = 0;
  addrPending = false;
  ctrlOutLeft = 0;
  cls::reset(true);
}

}  // namespace

USBDEV_FAST void service() {
  const uint8_t fg = R8_USB_INT_FG;
  if (fg & RB_UIF_TRANSFER) {
    const uint8_t st = R8_USB_INT_ST;
    bool cleared = false;
    if ((st & MASK_UIS_TOKEN) != UIS_TOKEN_SETUP) {
      switch (st & (MASK_UIS_TOKEN | MASK_UIS_ENDP)) {
        case UIS_TOKEN_IN | 0: ep0In(); break;
        case UIS_TOKEN_OUT | 0: ep0Out(st); break;
        default: cls::transfer(st); break;
      }
      R8_USB_INT_FG = RB_UIF_TRANSFER;
      cleared = true;
    }
    /* The SETUP only once no other token waits (the token field 11b, the datasheet's idle, WCH's
       UIS_TOKEN_SETUP; 17.2.1: the transaction before it is dealt with and its flag cleared first). The clear above lets the next transaction in: the status stage the
       computer was retrying can land then, and its SETUP right after. Taken now, the clear below would
       retire only that token and leave the SETUP's flag up, and the next turn would read endpoint 0's
       buffer, the reply by then, as the SETUP again: a stall (the simulator, 2026-11-28). So that token
       is the flag's next turn, and the SETUP the one after. */
    if ((R8_USB_INT_ST & (RB_UIS_SETUP_ACT | MASK_UIS_TOKEN)) == (RB_UIS_SETUP_ACT | UIS_TOKEN_SETUP)) {
      setup();
      R8_USB_INT_FG = RB_UIF_TRANSFER;
      cleared = true;
    }
    if (!cleared) R8_USB_INT_FG = RB_UIF_TRANSFER;  // a SETUP token without its 8 bytes: nothing to do
  } else if (fg & RB_UIF_BUS_RST) {
    busReset();
    R8_USB_INT_FG = RB_UIF_BUS_RST;
  } else if (fg) {
    R8_USB_INT_FG = fg;  // suspend and resume, and anything else: nothing to do
  }
}

#if KC_UPDATER
void adopt() {
  R16_UEP0_DMA = (uint16_t)(uintptr_t)ep0;  // as the games left it (updater.h); again, to be sure
  config = 1;  // the configuration's value (CONFIG): a session was running, so the computer had set it
  reqType = 0;
  ctrlLeft = ctrlOutLeft = 0;
  ctrlZlp = addrPending = false;
}
#else
USBDEV_CODE void begin() {
  SYS_SAFE_ACCESS(R8_HFCK_PWR_CTRL |= RB_CLK_PLL_PON;);  // on from reset (datasheet 6.2); USB's 48 MHz comes from it
  delayUs(500);
  R32_PB_PD_DRV &= ~USB_PINS;  // plain inputs: the USB block takes them
  R32_PB_PU &= ~USB_PINS;
  R32_PB_DIR &= ~USB_PINS;

  R16_PIN_ANALOG_IE |= RB_PIN_USB_IE | RB_UDP_PU_EN;
  R8_USB_CTRL = RB_UC_RESET_SIE | RB_UC_CLR_ALL;
  R8_USB_CTRL = 0;
  delayUs(10);
  R8_USB_INT_EN = RB_UIE_SUSPEND | RB_UIE_TRANSFER | RB_UIE_BUS_RST;  // the flags; the class enables the interrupt
  R8_USB_DEV_AD = 0;
  R8_USB_CTRL = RB_UC_INT_BUSY | RB_UC_DMA_EN | RB_UC_DEV_PU_EN;
  R8_USB_INT_FG = 0xFF;
  R16_UEP0_DMA = (uint16_t)(uintptr_t)ep0;
  R8_UEP0_T_LEN = 0;
  cls::endpoints();
  busReset();
  R8_UDEV_CTRL = RB_UD_PORT_EN;
}
#endif

USBDEV_CODE void end() {
  R16_PIN_ANALOG_IE &= ~(RB_PIN_USB_IE | RB_UDP_PU_EN);
  R8_USB_CTRL = RB_UC_RESET_SIE | RB_UC_CLR_ALL;
  R8_USB_CTRL = 0;
  R8_USB_INT_FG = 0xFF;
  config = 0;
  R32_PB_PU &= ~USB_PINS;
  R32_PB_DIR &= ~USB_PINS;
  R32_PB_PD_DRV |= USB_PINS;  // as hw::init(): a floating input draws current on the cell
}

USBDEV_CODE bool configured() { return config != 0; }

}  // namespace usbdev

#endif
