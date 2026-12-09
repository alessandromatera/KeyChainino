/*
 * kc-game.mjs — game files on the KC API (firmware/src/kcabi.h; studio/api/kc.h), as the page and the
 * simulator read them: a .kcg is the game's flash as linked at KC_LINK_BASE, then its fix-ups (the
 * offsets of the words that hold an address inside it). Moving it to another 4 KB boundary of the
 * library is adding the distance to each of those words (firmware/tools/kc_game.py does the same).
 * No page code: Node and the browser alike.
 */
export const KC_LIB_BASE = 0x20000;
export const KC_LIB_END = 0x70000;
export const KC_LIB_ALIGN = 0x1000;
export const KC_LINK_BASE = 0x60000;
export const KC_GAME_MAX = 0x20000;
export const KC_GAME_MAGIC = 0x4147434b; // "KCGA"
export const KC_FIXUP_MAGIC = 0x5846434b; // "KCFX": 16-bit offsets
export const KC_FIXUP_MAGIC32 = 0x5946434b; // "KCFY": 32-bit offsets, for a file over 64 KB; an offset's bit 0 set: the word is moved the other way (a call into the fixed RAM)
export const KC_KINDS = ['GAME', 'TOOL', 'GAME_FOR_TWO'];
const HEADER_BYTES = 76;

export class GameError extends Error {}

const u8 = (b) => (b instanceof Uint8Array ? b : new Uint8Array(b));
const view = (b) => new DataView(b.buffer, b.byteOffset, b.byteLength);

/* The header's fields a reader needs, or null when there is no game header. */
export function gameHeader(bytes) {
  const b = u8(bytes);
  if (b.length < HEADER_BYTES) return null;
  const dv = view(b);
  if (dv.getUint32(0, true) !== KC_GAME_MAGIC) return null;
  return { api: dv.getUint16(4, true), kind: b[6], format: b[7], base: dv.getUint32(8, true), end: dv.getUint32(12, true), nameAt: dv.getUint32(16, true) };
}

/* A game file's bytes as it lies at its header's base: { name, kind ('GAME' | 'TOOL' | 'GAME_FOR_TWO'),
   base, bytes (its header's end - base, padded to 4), fixups (offsets, or null for a file made before
   them: it can lie only at base) }, or null when there is no game header. Throws GameError for a header
   the board would refuse, or fix-ups that don't fit. */
export function readGame(bytes) {
  const b = u8(bytes);
  const h = gameHeader(b);
  if (!h) return null;
  const n = h.end - h.base;
  if (!(n > 0 && n <= KC_GAME_MAX && n <= b.length)) throw new GameError(`a game header for 0x${h.base.toString(16)}..0x${h.end.toString(16)}, which the file doesn't hold`);
  let name = '';
  for (let p = h.nameAt - h.base; p >= 0 && p < n && b[p] && name.length < 17; p++) name += String.fromCharCode(b[p]);
  if (!/^[A-Z0-9 ]{1,16}$/.test(name)) throw new GameError('a game whose name the board would refuse');
  const game = new Uint8Array(n + (-n & 3)).fill(0xff);
  game.set(b.subarray(0, n));
  let fixups = null;
  const rest = b.subarray(n);
  const magic = rest.length >= 8 ? view(rest).getUint32(0, true) : 0;
  if (magic === KC_FIXUP_MAGIC || magic === KC_FIXUP_MAGIC32) {
    const wide = magic === KC_FIXUP_MAGIC32, width = wide ? 4 : 2;
    const count = view(rest).getUint32(4, true);
    if (rest.length < 8 + width * count) throw new GameError('its fix-ups are cut short');
    fixups = [];
    for (let i = 0; i < count; i++) {
      const o = wide ? view(rest).getUint32(8 + 4 * i, true) : view(rest).getUint16(8 + 2 * i, true);
      if ((o & ~1) + 4 > n || (i && o <= fixups[i - 1])) throw new GameError('its fix-ups point outside it');
      fixups.push(o);
    }
  }
  return { name, kind: KC_KINDS[h.kind] ?? '?', api: h.api, base: h.base, bytes: game, fixups };
}

/* game (readGame()'s) moved to address at: a copy of its bytes. */
export function placeGame(game, at) {
  const d = at - game.base;
  if (d % KC_LIB_ALIGN) throw new GameError(`0x${at.toString(16)} is not on a 4 KB boundary`);
  if (d && !game.fixups) throw new GameError(`${game.name} was built without fix-ups: it can lie only at 0x${game.base.toString(16)}`);
  const out = new Uint8Array(game.bytes);
  const dv = view(out);
  for (const f of game.fixups ?? []) {  // bit 0: moved the other way (a call from the game into the fixed RAM)
    const o = f & ~1;
    dv.setUint32(o, (dv.getUint32(o, true) + (f & 1 ? -d : d)) >>> 0, true);
  }
  return out;
}

/* Where a game of length bytes goes in a library holding games [{ at, length }]: the first free 4 KB
   boundary with room (a game's space runs to the next boundary after its end), or -1. */
export function freePlace(games, length, base = KC_LIB_BASE, end = KC_LIB_END, align = KC_LIB_ALIGN) {
  const spaces = games.map((g) => [g.at, g.at + Math.ceil(g.length / align) * align]).sort((a, b) => a[0] - b[0]);
  let at = base;
  for (const [s, e] of spaces) {
    if (at + length <= s) return at;
    at = Math.max(at, e);
  }
  return at + length <= end ? at : -1;
}

/* The game's id, as the board keeps its record and save (its name's FNV-1a). */
export function gameId(name) {
  let h = 2166136261;
  for (const c of name) h = Math.imul(h ^ c.charCodeAt(0), 16777619) >>> 0;
  return h;
}
