/*
 * msc.h — USB mass storage, Bulk-Only Transport, with the SCSI commands
 * Windows, macOS and Linux send a USB stick. Portable: the USB driver below
 * (usbmsc.cpp on the chip, the host model in test/test_boot.cpp) hands it
 * each bulk OUT packet and asks it for each bulk IN packet.
 *
 * A command is a 31-byte CBW on OUT, then its data (IN or OUT), then a
 * 13-byte CSW on IN. This side never stalls an endpoint: when it has less
 * data than the computer asked for it pads with zeros and reports the
 * difference in the CSW (Bulk-Only Transport 1.0, 6.7.2, "pad"), and data
 * sent to a command it doesn't take is read and dropped. So the computer's
 * error recovery (endpoint halts) never has to run.
 */
#ifndef KC_BOOT_MSC_H
#define KC_BOOT_MSC_H

#include <stdint.h>

namespace msc {

struct Disk {
  uint32_t blocks;                                  // 512-byte sectors
  void (*read)(uint32_t lba, uint8_t* buf);         // fill 512 bytes
  void (*write)(uint32_t lba, const uint8_t* buf);  // a whole sector written
};

void begin(const Disk* d);

/* A bus reset or the class's Bulk-Only Mass Storage Reset: drop the
   command under way, wait for a CBW. */
void reset();

/* A bulk OUT packet (up to 64 bytes). */
void out(const uint8_t* data, uint32_t len);

/* The next bulk IN packet into buf (64 bytes of room): its length, 1..64,
   or -1 when nothing is due. */
int in(uint8_t* buf);

/* Commands seen (READ and WRITE of sectors count once each), for the tests
   and to tell a computer is using the disk. */
uint32_t commands();

}  // namespace msc

#endif
