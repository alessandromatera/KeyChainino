/*
 * ghostfat.cpp — the disk the computer sees (see ghostfat.h). In the
 * bootloader it runs from RAM with the rest of the drive (DRIVE, ram.h).
 */
#include "ghostfat.h"

#include <string.h>

#include "board_id.h"
#include "ram.h"

namespace ghostfat {

namespace {

constexpr uint32_t RESERVED = 1;  // the boot sector
constexpr uint32_t FATS = 2;
constexpr uint32_t FAT_SECTORS = (BLOCKS * 2 + SECTOR - 1) / SECTOR;  // 32: two bytes a cluster
constexpr uint32_t ROOT_ENTRIES = 64;
constexpr uint32_t ROOT_SECTORS = ROOT_ENTRIES * 32 / SECTOR;  // 4
constexpr uint32_t START_FAT0 = RESERVED;
constexpr uint32_t START_ROOT = START_FAT0 + FATS * FAT_SECTORS;  // 65
constexpr uint32_t START_DATA = START_ROOT + ROOT_SECTORS;        // 69: cluster 2
static_assert(BLOCKS - START_DATA >= 4085 && BLOCKS - START_DATA < 65525, "a FAT16 cluster count");

/* INFO_UF2.TXT: the first line and the keys UF2 tools look for. */
const char INFO[] =
    "UF2 Bootloader 1.0\r\n"
    "Model: KeyChainino " KC_BOARD_NAME "\r\n"
    "Board-ID: " KC_BOARD_ID "\r\n"
    "Drop a " KC_BOARD_NAME " .uf2 file here; the board restarts into it.\r\n";

/* INDEX.HTM: opens the website. */
const char INDEX[] =
    "<!doctype html>\n<html><head><meta charset=\"utf-8\">"
    "<meta http-equiv=\"refresh\" content=\"0; url=https://keychainino.com/\">"
    "<title>KC-USB</title></head><body><a href=\"https://keychainino.com/\">keychainino.com</a></body></html>\n";

/* INFO_UF2.TXT's last line, STATUS_LEN characters then CR LF. */
char statusLine[STATUS_LEN + 2];

struct File {
  char name[11];  // 8.3, space padded
  const char* data;
  uint16_t size;
};
const File FILES[] = {
    {{'I', 'N', 'F', 'O', '_', 'U', 'F', '2', 'T', 'X', 'T'}, INFO, sizeof(INFO) - 1 + sizeof(statusLine)},
    {{'I', 'N', 'D', 'E', 'X', ' ', ' ', ' ', 'H', 'T', 'M'}, INDEX, sizeof(INDEX) - 1},
};
constexpr uint32_t N_FILES = sizeof(FILES) / sizeof(FILES[0]);
static_assert(sizeof(INFO) - 1 + sizeof(statusLine) <= SECTOR && sizeof(INDEX) - 1 <= SECTOR,
              "each file fits its one cluster");

const char LABEL[11] = {'K', 'C', '-', 'U', 'S', 'B', ' ', ' ', ' ', ' ', ' '};

DRIVE inline void put16(uint8_t* p, uint16_t v) {
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
}
DRIVE inline void put32(uint8_t* p, uint32_t v) {
  put16(p, (uint16_t)v);
  put16(p + 2, (uint16_t)(v >> 16));
}

/* 2026-11-24 12:00, FAT's packed date and time. */
constexpr uint16_t FAT_DATE = ((2026 - 1980) << 9) | (11 << 5) | 24;
constexpr uint16_t FAT_TIME = 12 << 11;

DRIVE void bootSector(uint8_t* b) {
  b[0] = 0xEB, b[1] = 0x3C, b[2] = 0x90;
  memcpy(b + 3, "UF2 UF2 ", 8);
  put16(b + 11, SECTOR);
  b[13] = 1;  // sectors a cluster
  put16(b + 14, RESERVED);
  b[16] = FATS;
  put16(b + 17, ROOT_ENTRIES);
  put16(b + 19, BLOCKS);  // total, under 65536
  b[21] = 0xF8;           // a fixed disk
  put16(b + 22, FAT_SECTORS);
  put16(b + 24, 1);  // sectors a track
  put16(b + 26, 1);  // heads
  b[36] = 0x80;      // drive number
  b[38] = 0x29;      // the extended fields follow
  put32(b + 39, 0x4B435542u);  // volume serial
  memcpy(b + 43, LABEL, 11);
  memcpy(b + 54, "FAT16   ", 8);
  b[510] = 0x55, b[511] = 0xAA;
}

DRIVE void dirEntry(uint8_t* e, const char* name, uint8_t attr, uint16_t cluster, uint32_t size) {
  memcpy(e, name, 11);
  e[11] = attr;
  put16(e + 14, FAT_TIME);  // created
  put16(e + 16, FAT_DATE);
  put16(e + 18, FAT_DATE);  // accessed
  put16(e + 22, FAT_TIME);  // written
  put16(e + 24, FAT_DATE);
  put16(e + 26, cluster);
  put32(e + 28, size);
}

}  // namespace

DRIVE void read(uint32_t lba, uint8_t* buf) {
  ramZero(buf, SECTOR);
  if (lba == 0) {
    bootSector(buf);
  } else if (lba < START_ROOT) {
    /* Each FAT's first sector: the two reserved entries, then each file's
       one cluster marked as the end of its chain. The rest is free. */
    if ((lba - START_FAT0) % FAT_SECTORS == 0) {
      put16(buf, 0xFFF8);
      put16(buf + 2, 0xFFFF);
      for (uint32_t i = 0; i < N_FILES; i++) put16(buf + 4 + 2 * i, 0xFFFF);
    }
  } else if (lba < START_DATA) {
    if (lba == START_ROOT) {
      dirEntry(buf, LABEL, 0x08, 0, 0);  // the volume label
      for (uint32_t i = 0; i < N_FILES; i++)
        dirEntry(buf + 32 * (i + 1), FILES[i].name, 0x01, (uint16_t)(2 + i), FILES[i].size);  // read-only
    }
  } else if (lba < BLOCKS) {
    const uint32_t c = lba - START_DATA;  // cluster c + 2
    if (c == 0) {
      if (!statusLine[0]) status("Last file: none yet.");
      ramCopy(buf, INFO, sizeof(INFO) - 1);
      ramCopy(buf + sizeof(INFO) - 1, statusLine, sizeof(statusLine));
    } else if (c < N_FILES) {
      ramCopy(buf, FILES[c].data, FILES[c].size);
    }
  }
}

DRIVE void status(const char* line) {
  uint32_t i = 0;
  for (; i < STATUS_LEN && line[i]; i++) statusLine[i] = line[i];
  for (; i < STATUS_LEN; i++) statusLine[i] = ' ';
  statusLine[STATUS_LEN] = '\r';
  statusLine[STATUS_LEN + 1] = '\n';
}

}  // namespace ghostfat
