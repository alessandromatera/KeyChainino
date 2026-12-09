/*
 * ghostfat.h — the disk the computer sees: a FAT16 volume "KC-USB" of
 * ghostfat::BLOCKS sectors (about 4 MB) that exists only as answers. It
 * holds two read-only files, INFO_UF2.TXT (what this is, for UF2 tools,
 * and what became of the last file) and INDEX.HTM (a link to the website),
 * and looks empty otherwise, so a
 * game's .uf2 (about 0.4 MB, 0.9 MB at the most) always fits. Writes never
 * come here: they go to uf2::write(), which keeps only UF2 blocks; the disk
 * reads the same whatever was written to it.
 *
 * The layout is uf2-samdx1's (Microsoft's UF2 bootloader for the SAMD21,
 * MIT), which Windows, macOS and Linux have mounted for years: one sector a
 * cluster, two FATs, 64 root entries, 8000 sectors, so the cluster count
 * (7931) makes it FAT16 for every system.
 */
#ifndef KC_BOOT_GHOSTFAT_H
#define KC_BOOT_GHOSTFAT_H

#include <stdint.h>

namespace ghostfat {

constexpr uint32_t BLOCKS = 8000;
constexpr uint32_t SECTOR = 512;

/* The sector at lba, 512 bytes, into buf. lba past the end reads zeros. */
void read(uint32_t lba, uint8_t* buf);

/* INFO_UF2.TXT's last line: what became of the last file (the drive sets
   it). Always STATUS_LEN characters in the file, cut or padded with spaces,
   then CR LF, so the file's size never changes. A computer reads the file
   again once the drive is mounted again. */
constexpr uint32_t STATUS_LEN = 200;
void status(const char* line);

}  // namespace ghostfat

#endif
