/*
 * loader.mjs: firmware images for the simulator.
 *
 * Accepts what the toolchain and the flashers use: raw .bin (flashed at 0),
 * Intel .hex and .elf. An ELF is loaded by its program headers' physical
 * addresses (LMA), as a flasher would, and its symbols are kept so tests
 * can find variables such as display::fb. Since 2026-11-24 the stock build's
 * .bin and .elf are the whole flash from 0: our bootloader, then the games
 * from 0x4000 (firmware/src/kcboot.h).
 *
 * And the KC-USB drive's .uf2 (firmware/tools/kc_image.py uf2): the games
 * alone, for one board's UF2 family. It goes in as the drive would put it:
 * behind a bootloader the caller hands over (the page's own firmware's first
 * 16 KB), every block in the games' area, the header's sum checked and the
 * commit word written.
 */

export function parseElf(bytes) {
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  if (dv.getUint32(0, false) !== 0x7f454c46) throw new Error('not an ELF file');
  if (bytes[4] !== 1 || bytes[5] !== 1) throw new Error('not a 32-bit little-endian ELF');
  if (dv.getUint16(18, true) !== 243) throw new Error('not a RISC-V ELF');
  const phoff = dv.getUint32(28, true), phentsize = dv.getUint16(42, true), phnum = dv.getUint16(44, true);
  const shoff = dv.getUint32(32, true), shentsize = dv.getUint16(46, true), shnum = dv.getUint16(48, true);
  const segments = [];
  for (let i = 0; i < phnum; i++) {
    const o = phoff + i * phentsize;
    if (dv.getUint32(o, true) !== 1) continue; // PT_LOAD
    const offset = dv.getUint32(o + 4, true), vaddr = dv.getUint32(o + 8, true), paddr = dv.getUint32(o + 12, true);
    const filesz = dv.getUint32(o + 16, true), memsz = dv.getUint32(o + 20, true);
    segments.push({ vaddr, paddr, memsz, data: bytes.subarray(offset, offset + filesz) });
  }
  const symbols = new Map();
  for (let i = 0; i < shnum; i++) {
    const o = shoff + i * shentsize;
    if (dv.getUint32(o + 4, true) !== 2) continue; // SHT_SYMTAB
    const off = dv.getUint32(o + 16, true), size = dv.getUint32(o + 20, true), link = dv.getUint32(o + 24, true);
    const lo = shoff + link * shentsize, stroff = dv.getUint32(lo + 16, true);
    for (let s = off; s < off + size; s += 16) {
      const nameOff = dv.getUint32(s, true);
      if (!nameOff) continue;
      let end = stroff + nameOff;
      while (bytes[end]) end++;
      const name = new TextDecoder().decode(bytes.subarray(stroff + nameOff, end));
      symbols.set(name, { addr: dv.getUint32(s + 4, true), size: dv.getUint32(s + 8, true) });
    }
  }
  return { segments, symbols, entry: dv.getUint32(24, true) };
}

export function parseHex(text) {
  const chunks = [];
  let ext = 0;
  for (const raw of text.split(/\r?\n/)) {
    const line = raw.trim();
    if (!line) continue;
    if (line[0] !== ':') throw new Error('not an Intel HEX file');
    const b = [];
    for (let i = 1; i < line.length; i += 2) b.push(parseInt(line.substr(i, 2), 16));
    const len = b[0], addr = (b[1] << 8) | b[2], type = b[3];
    if (type === 0) chunks.push({ addr: ext + addr, data: Uint8Array.from(b.slice(4, 4 + len)) });
    else if (type === 2) ext = ((b[4] << 8) | b[5]) << 4;
    else if (type === 4) ext = ((b[4] << 8) | b[5]) << 16;
    else if (type === 1) break;
  }
  return chunks;
}

/* ---- the KC-USB drive's .uf2 (kcboot.h's layout) ---- */

export const KC_APP = 0x4000;
const KC_LIB_BASE = 0x20000;
const KC_APP_END = 0x70000, KC_HEADER = 0x100, KC_MAGIC = 0x3150414b, PAGE = 256;
export const KC_FAMILY = { 0xea6c72db: 'KC-USB' };  // UF2 family -> board (firmware/src/board_id.h)
const UF2_MAGIC0 = 0x0a324655, UF2_MAGIC1 = 0x9e5d5157, UF2_MAGIC_END = 0x0ab16f30, UF2_FLAG_FAMILY = 0x2000;

export function isUf2(bytes) {
  if (bytes.length < 512 || bytes.length % 512) return false;
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  return dv.getUint32(0, true) === UF2_MAGIC0 && dv.getUint32(4, true) === UF2_MAGIC1;
}

/* Does this image carry our bootloader in front of the games? (A stock build from 2026-11-24 on.) */
export function hasBootloader(image) {
  if (!image || image.length < KC_APP + KC_HEADER + 32) return false;
  const dv = new DataView(image.buffer, image.byteOffset, image.byteLength);
  return dv.getUint32(0, true) !== 0xffffffff && dv.getUint32(KC_APP + KC_HEADER, true) === KC_MAGIC;
}

/* The family the bootloader in front of the games takes: its drive's INFO_UF2.TXT says "Board-ID: KC-USB", from the
   same board_id.h as the family it checks (firmware/boot/ghostfat.cpp, boot/main.cpp).
 */
const BOARD_IDS = { 'KC-USB': 0xea6c72db };
export function bootloaderFamily(image) {
  const text = new TextDecoder('latin1').decode(image.subarray(0, KC_APP));
  const m = /Board-ID: ([\w-]+)\r\n/.exec(text);
  return (m && BOARD_IDS[m[1]]) ?? 0xea6c72db;
}

/* kcImageSum(): sum of word * (2i + 1) from the length in words; the sum and commit words and the
   last word (the end word) count as 0. */
function kcSum(dv, words) {
  let s = words >>> 0;
  for (let i = 0; i < words; i++) {
    if (i === KC_HEADER / 4 + 4 || i === KC_HEADER / 4 + 5 || i === words - 1) continue;
    s = (s + Math.imul(dv.getUint32(4 * i, true), 2 * i + 1)) >>> 0;
  }
  return s;
}

/* The .uf2's games as the drive leaves them, from 0x4000: -> { games, family }.
   Throws with what the drive would say for a file it refuses. */
export function parseUf2(bytes, family = 0xea6c72db) {
  const dv = new DataView(bytes.buffer, bytes.byteOffset, bytes.byteLength);
  const blocks = new Map();
  for (let o = 0; o + 512 <= bytes.length; o += 512) {
    if (dv.getUint32(o, true) !== UF2_MAGIC0 || dv.getUint32(o + 4, true) !== UF2_MAGIC1 || dv.getUint32(o + 508, true) !== UF2_MAGIC_END) continue;
    const flags = dv.getUint32(o + 8, true), addr = dv.getUint32(o + 12, true), size = dv.getUint32(o + 16, true), fam = dv.getUint32(o + 28, true);
    if (!(flags & UF2_FLAG_FAMILY) || fam !== family) {
      const which = KC_FAMILY[fam];
      throw new Error(which ? `a file for the ${which}: this board is the ${KC_FAMILY[family]}, and the drive refuses it (a cross)`
        : 'not a KC-USB file (another UF2 family): the drive ignores it');
    }
    if (size !== PAGE || addr % PAGE || addr < KC_APP || addr >= KC_APP_END) {
      throw new Error(`a block for 0x${addr.toString(16)}, outside the games' area: the drive refuses the file (a cross)`);
    }
    blocks.set(addr, bytes.subarray(o + 32, o + 32 + PAGE));
  }
  if (!blocks.size) throw new Error('no UF2 blocks in the file');
  /* the system (from KC_APP, what the header's sum covers) and the game files of the library (from KC_LIB_BASE, since 2026-11-25) */
  const sysAddrs = [...blocks.keys()].filter((a) => a < KC_LIB_BASE);
  if (!sysAddrs.length) throw new Error('the games\' header is missing or the file is cut short: the drive would wait for the rest');
  const top = Math.max(...sysAddrs) + PAGE;
  const games = new Uint8Array(top - KC_APP).fill(0xff);
  for (const [addr, chunk] of blocks) if (addr < KC_LIB_BASE) games.set(chunk, addr - KC_APP);
  const libAddrs = [...blocks.keys()].filter((a) => a >= KC_LIB_BASE);
  const library = new Uint8Array(libAddrs.length ? Math.max(...libAddrs) + PAGE - KC_LIB_BASE : 0).fill(0xff);
  for (const a of libAddrs) library.set(blocks.get(a), a - KC_LIB_BASE);
  const g = new DataView(games.buffer);
  const length = games.length >= KC_HEADER + 32 ? g.getUint32(KC_HEADER + 12, true) : 0;
  if (games.length < KC_HEADER + 32 || g.getUint32(KC_HEADER, true) !== KC_MAGIC || length !== games.length) {
    throw new Error('the games\' header is missing or the file is cut short: the drive would wait for the rest');
  }
  for (let a = KC_APP; a < top; a += PAGE) if (!blocks.has(a)) throw new Error(`block 0x${a.toString(16)} is missing: the drive would wait for it`);
  const sum = kcSum(g, length / 4);
  if (g.getUint32(KC_HEADER + 16, true) !== sum || g.getUint32(length - 4, true) !== (~sum >>> 0)) {
    throw new Error('the sum does not match: the drive refuses the file (a cross)');
  }
  g.setUint32(KC_HEADER + 20, ~sum >>> 0, true);  // the commit, as the drive writes it last
  return { games, library, family };
}

/* -> { image: Uint8Array at flash address 0, symbols }.
   opts.bootloader: an image whose first 16 KB go in front of a .uf2's games. */
export function loadFirmware(bytes, name = '', opts = {}) {
  if (isUf2(bytes)) {
    if (!hasBootloader(opts.bootloader)) throw new Error('a .uf2 holds the games alone, and there is no bootloader to put in front of them');
    const { games, library } = parseUf2(bytes, bootloaderFamily(opts.bootloader));
    const image = new Uint8Array(library.length ? KC_LIB_BASE + library.length : KC_APP + games.length).fill(0xff);
    image.set(opts.bootloader.subarray(0, KC_APP));
    image.set(games, KC_APP);
    image.set(library, KC_LIB_BASE);
    return { image, symbols: new Map(), kind: 'uf2' };
  }
  const lower = name.toLowerCase();
  const isElf = bytes.length > 4 && bytes[0] === 0x7f && bytes[1] === 0x45 && bytes[2] === 0x4c && bytes[3] === 0x46;
  const isHex = !isElf && (lower.endsWith('.hex') || (bytes[0] === 0x3a /* ':' */ && !lower.endsWith('.bin')));
  if (isElf) {
    const elf = parseElf(bytes);
    let top = 0;
    for (const s of elf.segments) if (s.paddr < 0x80000) top = Math.max(top, s.paddr + s.data.length);
    const image = new Uint8Array(top).fill(0xff);
    for (const s of elf.segments) if (s.paddr < 0x80000) image.set(s.data, s.paddr);
    return { image, symbols: elf.symbols, kind: 'elf' };
  }
  if (isHex) {
    const chunks = parseHex(new TextDecoder().decode(bytes));
    let top = 0;
    for (const c of chunks) top = Math.max(top, c.addr + c.data.length);
    const image = new Uint8Array(top).fill(0xff);
    for (const c of chunks) image.set(c.data, c.addr);
    return { image, symbols: new Map(), kind: 'hex' };
  }
  return { image: bytes.slice(), symbols: new Map(), kind: 'bin' };
}
