/*
 * app_header.cpp — the games' image header (src/kcboot.h), in a build linked
 * behind the bootloader (make BOOT=1) only. The linker script puts section
 * .kc_header at 0x4100 (tools/boot_ld.py); length and sum are filled in after
 * the link (tools/kc_image.py header, objcopy --update-section), and the
 * commit word is left erased: the drive writes it once an upload checks out,
 * kc_image.py full into the image the ROM path flashes.
 */
#include "board.h"
#include "kcboot.h"
#include "version.h"

#if KC_BOOT && !defined(KC_HOST)
extern "C" __attribute__((used, retain, section(".kc_header"))) const KcAppHeader kc_app_header = {
    KCAPP_MAGIC,
    KC_FAMILY,  // board_id.h
    KCAPP_BASE,
    0xFFFFFFFFu,  // length: sealed after the link
    0xFFFFFFFFu,  // sum: sealed after the link
    0xFFFFFFFFu,  // commit: written by the drive (or kc_image.py full)
    (KC_VERSION_MAJOR << 8) | KC_VERSION_MINOR,
    0xFFFFFFFFu,
};
#endif
