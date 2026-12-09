/*
 * msc.cpp — USB mass storage, Bulk-Only Transport and SCSI (see msc.h).
 * In the bootloader it runs from RAM with the rest of the drive (DRIVE, ram.h).
 */
#include "msc.h"

#include "ram.h"

#include <string.h>

namespace msc {

namespace {

constexpr uint32_t CBW_SIG = 0x43425355u;  // "USBC"
constexpr uint32_t CSW_SIG = 0x53425355u;  // "USBS"
constexpr uint32_t SECTOR = 512;

enum Phase : uint8_t { IDLE, DATA_IN, DATA_OUT, STATUS };

const Disk* disk;
Phase phase;
uint32_t tag;
uint32_t hostLen;    // what the computer's CBW says the data phase is
uint32_t remaining;  // of it, still to go
uint32_t pos;        // of it, done
uint32_t have;       // bytes of real data this command has (or takes); the rest is padding
bool sectors;        // the data is the disk's (READ, WRITE)
uint32_t lba;        // the next sector of it
uint8_t status;      // the CSW's: 0 passed, 1 failed, 2 phase error
uint8_t senseKey, senseAsc;
uint32_t count;
uint8_t buf[SECTOR];  // a sector on its way, or a short reply

DRIVE inline uint32_t le32(const uint8_t* p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}
DRIVE inline uint32_t be32(const uint8_t* p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}
DRIVE inline void putLe32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)v, p[1] = (uint8_t)(v >> 8), p[2] = (uint8_t)(v >> 16), p[3] = (uint8_t)(v >> 24);
}
DRIVE inline void putBe32(uint8_t* p, uint32_t v) {
  p[0] = (uint8_t)(v >> 24), p[1] = (uint8_t)(v >> 16), p[2] = (uint8_t)(v >> 8), p[3] = (uint8_t)v;
}

DRIVE void fail(uint8_t key, uint8_t asc) {
  status = 1;
  senseKey = key;
  senseAsc = asc;
  have = 0;
  sectors = false;
}

/* A short reply: n bytes, put in buf by the caller. */
DRIVE void reply(uint32_t n) { have = n; }

const uint8_t INQUIRY[36] = {
    0x00, 0x80, 0x02, 0x02, 31, 0, 0, 0,             // a direct-access device, removable, SPC-2
    'K',  'C',  ' ',  ' ',  ' ', ' ', ' ', ' ',      // vendor (8)
    'K',  'C',  '-',  'U',  'S', 'B', ' ', 'U', 'F', '2', ' ', ' ', ' ', ' ', ' ', ' ',  // product (16)
    '1',  '.',  '0',  ' ',                           // product version (4)
};

/* Carry out the command block. Sets have/sectors/lba/status; dirIn is the
   direction the computer's CBW gives the data. */
DRIVE void command(const uint8_t* cb, bool dirIn) {
  status = 0;
  have = 0;
  sectors = false;
  bool wantsIn = true;  // the direction the command's data goes
  switch (cb[0]) {
    case 0x00:  // TEST UNIT READY
    case 0x1E:  // PREVENT ALLOW MEDIUM REMOVAL
    case 0x1B:  // START STOP UNIT (an eject included: the computer stops using it)
    case 0x2F:  // VERIFY (10)
    case 0x35:  // SYNCHRONIZE CACHE (10)
      break;
    case 0x03:  // REQUEST SENSE: fixed format, then the sense is cleared
      memset(buf, 0, 18);
      buf[0] = 0x70;
      buf[2] = senseKey;
      buf[7] = 10;
      buf[12] = senseAsc;
      senseKey = senseAsc = 0;
      reply(18);
      break;
    case 0x12:  // INQUIRY (the vital product pages aren't kept)
      if (cb[1] & 1) {
        fail(0x05, 0x24);  // ILLEGAL REQUEST, invalid field in CDB
        break;
      }
      memcpy(buf, INQUIRY, sizeof(INQUIRY));
      reply(sizeof(INQUIRY));
      break;
    case 0x1A:  // MODE SENSE (6): no pages, not write-protected
      memset(buf, 0, 4);
      buf[0] = 3;
      reply(4);
      break;
    case 0x5A:  // MODE SENSE (10)
      memset(buf, 0, 8);
      buf[1] = 6;
      reply(8);
      break;
    case 0x25:  // READ CAPACITY (10): the last sector, and the sector size
      putBe32(buf, disk->blocks - 1);
      putBe32(buf + 4, SECTOR);
      reply(8);
      break;
    case 0x23:  // READ FORMAT CAPACITIES: one descriptor, formatted media
      memset(buf, 0, 12);
      buf[3] = 8;
      putBe32(buf + 4, disk->blocks);
      buf[8] = 0x02;
      buf[10] = SECTOR >> 8;
      reply(12);
      break;
    case 0x28:    // READ (10)
    case 0x2A: {  // WRITE (10)
      const uint32_t first = be32(cb + 2), n = ((uint32_t)cb[7] << 8) | cb[8];
      wantsIn = cb[0] == 0x28;
      if (first > disk->blocks || n > disk->blocks - first) {
        fail(0x05, 0x21);  // ILLEGAL REQUEST, LBA out of range
        break;
      }
      sectors = true;
      lba = first;
      have = n * SECTOR;
      break;
    }
    default:
      fail(0x05, 0x20);  // ILLEGAL REQUEST, invalid command operation code
      break;
  }
  if (have && dirIn != wantsIn) {  // the computer and the command disagree on the direction
    status = 2;
    have = 0;
    sectors = false;
  }
}

/* A CBW: the command, then its data phase or straight to the CSW. */
DRIVE void begin(const uint8_t* cbw) {
  tag = le32(cbw + 4);
  hostLen = le32(cbw + 8);
  const bool dirIn = (cbw[12] & 0x80) != 0;
  command(cbw + 15, dirIn);
  count++;
  if (have > hostLen) {  // the computer expects less than the command has: phase error, its length wins
    status = 2;
    have = hostLen;
  }
  remaining = hostLen;
  pos = 0;
  phase = hostLen == 0 ? STATUS : dirIn ? DATA_IN : DATA_OUT;
}

DRIVE bool isCbw(const uint8_t* data, uint32_t len) { return len == 31 && le32(data) == CBW_SIG; }

}  // namespace

DRIVE void begin(const Disk* d) {
  disk = d;
  count = 0;
  senseKey = senseAsc = 0;
  reset();
}

DRIVE void reset() { phase = IDLE; }

/* The data phases copy a run at a time: up to the end of the packet, of
   the sector, and of what the command takes (byte by byte from RAM, a
   64-byte packet took about 120 us; simulator, 2026-11-24). */
DRIVE void out(const uint8_t* data, uint32_t len) {
  if (phase == DATA_OUT) {
    const uint32_t take = len < remaining ? len : remaining;
    for (uint32_t i = 0; i < take;) {
      if (pos >= have) {  // beyond what the command takes: dropped
        pos += take - i;
        break;
      }
      const uint32_t off = pos % SECTOR;
      uint32_t k = SECTOR - off;
      if (k > take - i) k = take - i;
      if (k > have - pos) k = have - pos;
      ramCopy(buf + off, data + i, k);
      i += k, pos += k;
      if (sectors && pos % SECTOR == 0) disk->write(lba++, buf);
    }
    remaining -= take;
    if (remaining == 0) phase = STATUS;
    return;
  }
  /* A CBW when one is due; or one that comes instead of the reply's end
     (the computer gave up on the last command without a reset). */
  if (isCbw(data, len)) begin(data);
}

DRIVE int in(uint8_t* p) {
  if (phase == DATA_IN) {
    const uint32_t n = remaining < 64 ? remaining : 64;
    for (uint32_t i = 0; i < n;) {
      if (pos >= have) {  // padding
        ramZero(p + i, n - i);
        pos += n - i;
        break;
      }
      const uint32_t off = pos % SECTOR;
      if (sectors && off == 0) disk->read(lba++, buf);
      uint32_t k = SECTOR - off;
      if (k > n - i) k = n - i;
      if (k > have - pos) k = have - pos;
      ramCopy(p + i, buf + off, k);
      i += k, pos += k;
    }
    remaining -= n;
    if (remaining == 0) phase = STATUS;
    return (int)n;
  }
  if (phase == STATUS) {
    putLe32(p, CSW_SIG);
    putLe32(p + 4, tag);
    putLe32(p + 8, hostLen - have);  // the residue: what wasn't real data
    p[12] = status;
    phase = IDLE;
    return 13;
  }
  return -1;
}

DRIVE uint32_t commands() { return count; }

}  // namespace msc
