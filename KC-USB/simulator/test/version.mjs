/*
 * version.mjs: the firmware's version for the tests, read from firmware/src/version.h, so a release changes one file.
 * VERSION '1.1'; VERSION_RE the same for a regular expression; VERSION_BCD as the USB device descriptor says it (0x0101).
 */
import { readFileSync } from 'fs';

const text = readFileSync(new URL('../../firmware/src/version.h', import.meta.url), 'utf8');
export const VERSION = text.match(/#define KC_VERSION "([^"]+)"/)[1];
export const VERSION_RE = VERSION.replace('.', '\\.');
const [major, minor] = VERSION.split('.').map(Number);
export const VERSION_BCD = major << 8 | minor;
