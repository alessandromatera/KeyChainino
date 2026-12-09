/*
 * usbcdc.h — the USB serial port (2026-11-25; on our USB core since 2026-11-27,
 * src/usbdev.h): a full-speed CDC ACM device, the class Windows 10/11, macOS,
 * Linux and ChromeOS drive with their own serial driver, and a browser opens
 * with Web Serial. The games' link to the page (usblink.h) and the updater
 * (updater/, polled).
 *
 * The games' RAM keeps 3 KB the stack never reaches (the simulator's test), so
 * the port keeps about 100 bytes: endpoint 0's packets are 8 bytes (usbdev.h),
 * the replies go out straight from the caller's buffer (the link's, in the game
 * pool), and the received packet is held in its endpoint's buffer until it has
 * been read: meanwhile the chip answers the computer NAK, so nothing is ever
 * dropped and no ring is needed.
 *
 * The interrupt does the control requests (enumeration can't wait for a game's
 * frame: a computer gives 2 ms for SET_ADDRESS) and marks the data packets; it
 * runs from flash and is short, since nothing may preempt the matrix's scan. The
 * endpoints: 0 control; 1 IN, interrupt, the CDC notifications (never sent:
 * always NAK); 2 OUT, bulk, what the computer sends; 3 IN, bulk, what the board
 * answers. 64-byte packets but endpoint 0's, 8.
 *
 * Product "KC-USB", serial number the chip's UID in hex (each board its own
 * device: Windows names a device by it).
 * Interface protocol 0, not AT commands: ModemManager on Linux and ChromeOS
 * probes AT ports and holds them while it does.
 */
#ifndef KC_USBCDC_H
#define KC_USBCDC_H

#include <stdint.h>

namespace usbcdc {

#if KC_UPDATER
/* The updater (updater/): the port the games left configured and open, taken
   over as it is (no bus reset: the computer keeps it open), polled. */
void adopt();
void poll();  // what the interrupt does, called often
#else
void begin();       // on the bus: the pins, the controller, the interrupt
#endif
void end();         // off the bus (the computer sees it unplugged), D-/D+ pulled down as hw::init() leaves them
bool configured();  // a computer has configured the device since begin() or its last bus reset

/* What the computer sent: the bytes of the packet held, not yet read. A
   packet read to its end is acknowledged, and the next one can come. */
uint8_t available();
int read();  // the next byte, or -1
uint8_t take(uint8_t* dst, uint8_t max);  // up to max bytes at once: how many

/* The OUT endpoint answers NAK from now on: whatever the computer sends next
   waits in the computer (the link's UPDATE, before the updater takes the port
   and adopt() opens it again). Nothing may be unread. */
void holdOut();

/* What the board answers: one packet of n bytes (at most 64; 0 is a
   zero-length packet), sent straight from p, which must stay as it is until
   canSend() is true again. False when the endpoint is still busy with the
   last one or no computer has configured the device. */
bool canSend();
bool send(const uint8_t* p, uint8_t n);
/* A packet with no buffer of the caller's (the link's "err busy" in a round,
   when the game pool is the game's; the test builds' lines): copied into the
   OUT endpoint's buffer, which takes no packet from the computer until it has
   gone. False as send(), and while a packet received is still unread. */
bool reply(const char* text, uint8_t n);
void drop();  // the packet queued and not taken: never sent (its buffer is free again)

/* SET_CONTROL_LINE_STATE: DTR as the computer last set it (a browser opening
   the port raises it, the system drops it when the port is closed), and how
   many such requests came (wrapping), to see a change. */
bool dtr();
uint8_t lineStates();

}  // namespace usbcdc

#endif
