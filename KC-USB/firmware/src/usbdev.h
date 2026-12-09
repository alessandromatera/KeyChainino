/*
 * usbdev.h — our USB device core (2026-11-27): the CH592's USB
 * block (datasheet 17.2) as a full-speed device, and all of it that is the same
 * whatever the device is: the pins and the controller, bus resets, endpoint 0's
 * control transfers (the descriptors, the address, the configuration, endpoint
 * halts, a data stage either way), the string descriptors made a byte at a time.
 *
 * One class sits on it in each program, as a file of its own that defines the
 * names in usbdev::cls below (a second class in the same program is a link error):
 *   - the serial port, src/usbcdc.cpp (CDC ACM): the games' link to the page,
 *     the updater, the factory test, the radio test, the two-player test, the tree;
 *   - the drive, boot/usbmsc.cpp (mass storage, Bulk-Only Transport): the
 *     bootloader.
 * The class answers its own requests, owns endpoints 1-3 and decides whether
 * service() runs from the USB interrupt (the serial port in the games) or from a
 * loop (the drive, the updater).
 *
 * Endpoint 0's packets are 8 bytes for every class: the smallest buffer (the games'
 * RAM keeps 3 KB the stack never reaches), and what FTDI's FT232R and WCH's CH340
 * use on every desktop. With RB_UC_INT_BUSY the chip answers NAK to the computer
 * until each finished transfer has been dealt with, so a slow class (a flash erase
 * in the drive) simply holds the computer back, and nothing is ever lost.
 *
 * Identity: vendor 0x4B43 ("KC"), product 0x0001 the drive, 0x0002 the serial port (every
 * build with one: the board's link, the test builds; they differ by serial number).
 * Maker "KeyChainino", the product and serial number the class's, release the
 * firmware's version (1.0 = 0x0100).
 *
 * The interrupt is kept short (the matrix's scan and the radio's deadlines wait
 * for it): the descriptors are constants copied a packet at a time, and the
 * work a transfer takes runs from RAM where the program has the room
 * (USBDEV_FAST): ~10 us a packet there, ~100 us from flash. The games keep it in
 * flash (their RAM is the stack's); the bootloader's drive and the updater run
 * from RAM anyway. simulator/tools/usb_irq.mjs measures it while a computer
 * enumerates the port.
 */
#ifndef KC_USBDEV_H
#define KC_USBDEV_H

#include <stdint.h>

#include "version.h"

/* Where the core's code goes. The interrupt's path (USBDEV_FAST): in RAM with KC_USB_RAM (the Makefile: the
   test builds and the tree), else where the rest of the program's code is. In the bootloader all of the core
   (USBDEV_FAST and USBDEV_CODE, the rest) goes with the drive's code into the RAM the drive copies it to
   (section .drive, tools/boot_ld.py; boot/ram.h's DRIVE): by attribute, as the bootloader is built with LTO. */
#if KC_USB_RAM
#define USBDEV_FAST __attribute__((section(".highcode"), noinline))
#define USBDEV_CODE
#elif defined(KC_BOOTLOADER) && KC_BOOTLOADER
#define USBDEV_FAST __attribute__((section(".drive")))
#define USBDEV_CODE USBDEV_FAST
#else
#define USBDEV_FAST
#define USBDEV_CODE
#endif

namespace usbdev {

constexpr uint8_t EP0_SIZE = 8;
constexpr uint16_t VID = 0x4B43, PID_DRIVE = 0x0001, PID_SERIAL = 0x0002;  // ours: KC-USB's own ids
constexpr uint16_t RELEASE = (KC_VERSION_MAJOR << 8) | KC_VERSION_MINOR;

/* A class's device descriptor: USB 2.0 (full speed), its class, endpoint 0's size, the ids, the release, the
   three strings, one configuration. */
#define USBDEV_DEVICE(deviceClass, pid)                                                                     \
  {                                                                                                         \
    18, 1, 0x00, 0x02, (deviceClass), 0, 0, usbdev::EP0_SIZE, (uint8_t)usbdev::VID,                          \
        (uint8_t)(usbdev::VID >> 8), (uint8_t)(pid), (uint8_t)((pid) >> 8), (uint8_t)usbdev::RELEASE,        \
        (uint8_t)(usbdev::RELEASE >> 8), 1, 2, 3, 1                                                          \
  }

/* A string descriptor made from ASCII when the program is compiled: its length, its type, the text in
   UTF-16LE. Sent as it is: a packet is a copy, nothing to work out in the interrupt (worked out a byte at a
   time from flash, until 2026-11-27, the strings' packets made enumeration's interrupts 130-270 us long). */
template <unsigned N>
struct String {
  uint8_t bytes[2 * N];
  constexpr String(const char (&s)[N]) : bytes{} {
    bytes[0] = (uint8_t)(2 * N);
    bytes[1] = 3;
    for (unsigned i = 0; i + 1 < N; i++) bytes[2 + 2 * i] = (uint8_t)s[i];
  }
};

/* Endpoint 0's buffer: its packet and 2 bytes more, the CRC the USB block writes after a received packet
   (datasheet 17.2.2). The updater's sits where its start-up doesn't zero it (updater.h). */
extern uint8_t ep0[EP0_SIZE + 4];

#if KC_UPDATER
/* The updater (updater/): the device the games left configured, taken over as it is (no bus reset: the
   computer keeps its port open). */
void adopt();
#else
void begin();  // the PLL, the pins, the controller, the class's endpoints; on the bus
#endif
void end();         // off the bus (the computer sees it unplugged), D-/D+ pulled down as hw::init() leaves them
void service();     // what the bus did: called by the class, from its interrupt or a loop
bool configured();  // a computer has configured the device since begin() or its last bus reset

/* A control request's SETUP. */
struct Request {
  uint8_t type, request;
  uint16_t value, index, length;
};

/* What the class gives the core: defined in the class's file. */
namespace cls {
extern const uint8_t DEVICE[18];  // the device descriptor (USBDEV_DEVICE)
extern const uint8_t CONFIG[];    // the configuration descriptor, with its interfaces and endpoints
extern const uint8_t CONFIG_LEN;
extern const uint8_t* const PRODUCT;  // string descriptors (String, or made in RAM): the product's name
extern const uint8_t* const SERIAL;   // and the serial number
extern const uint8_t EP_IN;   // bit n: endpoint n has an IN side (n = 1..3)
extern const uint8_t EP_OUT;  // and an OUT side

void endpoints();          // begin(): the endpoints' modes and buffers, their lengths 0
void reset(bool bus);      // a bus reset (bus) or SET_CONFIGURATION: endpoints 1-3 at DATA0, nothing in flight
void cleared(uint8_t ep);  // CLEAR_FEATURE(ENDPOINT_HALT) on ep: the core set it to DATA0, NAK (IN) or ACK (OUT)
/* A class request to an interface: false stalls it; an IN request sets reply and len (at most what was asked
   is sent), an OUT request with data takes it (read and dropped). */
bool request(const Request& r, const uint8_t*& reply, uint16_t& len);
void transfer(uint8_t status);  // a transfer done on endpoint 1, 2 or 3: R8_USB_INT_ST
}  // namespace cls

}  // namespace usbdev

#endif
