/*
 * usb_host.h — the host tests' USB serial port, faked: src/usbcdc.h (the stock
 * link's and the factory test's). What the computer sends, what the firmware
 * answers. The factory test's tests fill usbIn and read usbOut; the stock
 * link's (test_usblink.cpp) script the computer over virtual time.
 */
#ifndef KC_USB_HOST_H
#define KC_USB_HOST_H

#include <stdint.h>

#include <string>
#include <vector>

extern std::string usbIn, usbOut;  // sent by the computer (all of it arrived); answered by the board
extern size_t usbInAt;             // usbIn taken up to here
extern int usbInits, usbOffs;  // usbcdc::begin() and end() calls
extern uint32_t usbLastOffMs;  // when usbcdc::end() was last called
extern bool usbDeaf;  // the computer isn't reading: sends fail
extern bool usbHost;  // a computer has configured the port
extern int usbMaxPacket;  // the longest packet a test allows (the factory's: 63; a full 64 waits for the next)
extern std::vector<int> usbPackets;  // each packet's length, in order (0: a zero-length one)
extern uint32_t usbBusyTries;  // usbcdc::canSend() answers "busy" this many more times
extern int usbDrops;  // usbcdc::drop() calls (a reply given up)

/* The computer over virtual time: at `at` ms, these bytes arrive and/or DTR
   is set (-1: left as it is). The port must be started (usbcdc::begin()) for
   them to arrive; an event due while it is down is lost, as on the bus. */
struct UsbEvent {
  uint32_t at;
  std::string bytes;
  int dtr;
};
extern std::vector<UsbEvent> usbScript;

void usbHostReset();

#endif
