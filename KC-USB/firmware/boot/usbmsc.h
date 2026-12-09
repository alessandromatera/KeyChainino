/*
 * usbmsc.h — the bootloader's USB: the drive, a full-speed mass-storage device
 * (Bulk-Only Transport, SCSI: msc.h) as a class on our USB core (src/usbdev.h),
 * polled from the drive's loop (no interrupts). Endpoint 1 IN and endpoint 2
 * OUT, bulk, 64 bytes each. With RB_UC_INT_BUSY the chip answers NAK to the
 * computer until each finished transfer has been dealt with, so a sector that
 * takes a flash erase simply holds the computer back for those milliseconds.
 *
 * A bulk OUT packet whose toggle is wrong (a repeat after a lost ACK) is
 * dropped, so no 64 bytes are ever written twice.
 */
#ifndef KC_BOOT_USBMSC_H
#define KC_BOOT_USBMSC_H

namespace usbmsc {

void begin();  // the PLL, the pins, the device on the bus
void poll();   // deal with whatever the bus did; call often
void end();    // off the bus: the computer sees it unplugged

}  // namespace usbmsc

#endif
