/*
 * board_id.h — which board a build is for, as the board tells it: the UF2
 * family in every image's header (kcboot.h), the drive's INFO_UF2.TXT and
 * serial number, the link's INFO (family=). Kept apart from board.h so the
 * bootloader's drive and the host tools can read it with no chip headers.
 */
#ifndef KC_BOARD_ID_H
#define KC_BOARD_ID_H

/* The UF2 family ID (a random number): an image for another board is
   refused. */
#define KCUF2_FAMILY_KCUSB 0xEA6C72DBu

#define KC_FAMILY KCUF2_FAMILY_KCUSB
#define KC_BOARD_NAME "KC-USB"
#define KC_BOARD_ID "KC-USB"
/* The drive's serial number (Bulk-Only Transport asks for 12 or more hex
   digits): the same on every board, the computer may remember the drive,
   nothing else depends on it. */
#define KC_DRIVE_SERIAL "4B4355534231"

#endif
