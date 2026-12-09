/*
 * human.mjs — a player at the board: what a person sees, hears and can do.
 *
 * Runs the firmware (../../../firmware/build/kcusb.elf) on the simulated chip
 * and board. A player here gets only what a person at the board gets:
 *
 *   - the eyes: the matrix in its four lights (0 dark, 1 BR_LOW, 2 BR_MID,
 *     3 BR_HIGH and BR_BRIGHT, 4 BR_MAX: GAMES.md "four lights"), never the
 *     levels, so two things the firmware draws at one light look the same;
 *   - late: `seen()` is the picture as it was a reaction time ago (about
 *     220 ms, with some spread), which is what a hand acts on;
 *   - the ears: the piezo decoded into tones (Hz, start, length);
 *   - the hands: buttons held and let go, never quicker than a finger.
 *
 * For the report only (never for a player's decisions): the game's frame()
 * calls and what each returned (on, lose, win), engine::score, and RAM by
 * symbol.
 *
 * Deterministic: Math.random (the SRAM's power-up noise, the ADC's) is a
 * seeded generator, so a script or a bot replays to the same frames.
 */
import { readFileSync } from 'fs';
import * as KCG from '../../../web/src/kc-game.mjs';
import { Simulator } from '../../src/sim.mjs';
import { readCards, toCard } from '../cards.mjs';
import { BOARD as SIM_BOARD, fw } from '../fw.mjs';

/* the board and the firmware's build (../fw.mjs) */
export const BOARD = SIM_BOARD;
export const ELF_PATH = fw('kcusb.elf');

/* Level (board.h) -> the light a person sees: LEVEL_UNITS 0, 4, 4, 4, 16, 80, 80, 512. */
export const LIGHT = [0, 1, 1, 1, 2, 3, 3, 4];
export const CH = ['.', '-', '+', 'o', '@'];  // dark, low, mid, high, max
export const BUTTONS = ['up', 'down', 'left', 'right', 'b', 'a'];

function seeded(seed) {
  let s = seed >>> 0 || 1;
  return () => { s ^= s << 13; s >>>= 0; s ^= s >>> 17; s ^= s << 5; s >>>= 0; return s / 4294967296; };
}

const sym = (chip, n) => {
  for (const [k, s] of chip.symbols) if (k === n || k.startsWith(n + '.')) return s;
  return null;
};

/* Game files into the library (firmware/src/kcabi.h): one after another from KC_LIB_BASE, each moved
   there by its fix-ups (web/src/kc-game.mjs; a file made before them where it was linked). Each one's
   kind, name, address and the kcapi.cpp GameDef that runs it; null for one that isn't a game file (its
   bytes go in all the same, at the next place: the tests of a damaged file). */
export const KC_LIB_BASE = KCG.KC_LIB_BASE;
/* The first free place after the stock game files (they lie from KC_LIB_BASE since 2026-11-25): where an owner's
   game goes on a stock board, after them, as the page installs it. */
export function libraryEnd(chip) {
  let at = KC_LIB_BASE;
  for (let a = KC_LIB_BASE; a < KCG.KC_LIB_END; a += KCG.KC_LIB_ALIGN) {
    const h = KCG.gameHeader(chip.flash.subarray(a, a + 80));
    if (h && h.base === a && h.end > a) { at = Math.ceil(h.end / KCG.KC_LIB_ALIGN) * KCG.KC_LIB_ALIGN; a = at - KCG.KC_LIB_ALIGN; }
  }
  return at;
}
export function libraryGames(chip, files) {
  if (!chip.symbols.has('kc_api_table')) throw new Error('a game file needs an image built with the KC API (make KC_API=1)');
  let at = libraryEnd(chip);
  return files.map((f) => {
    const bytes = typeof f === 'string' ? readFileSync(f) : f;
    let g = null;
    try { g = KCG.readGame(bytes); } catch { g = null; }
    if (!g || g.api === undefined) {
      chip.flash.set(bytes, at);
      at += Math.ceil(bytes.length / KCG.KC_LIB_ALIGN) * KCG.KC_LIB_ALIGN;
      return null;
    }
    const where = g.fixups ? at : g.base;
    const placed = KCG.placeGame(g, where);
    chip.flash.set(placed, where);
    at = where + Math.ceil(placed.length / KCG.KC_LIB_ALIGN) * KCG.KC_LIB_ALIGN;
    const kind = KCG.KC_KINDS.indexOf(g.kind);
    return { kind, name: g.name, at: where, tool: kind === 1, def: kind === 1 ? 'DEF_TOOL' : kind === 2 ? 'DEF_TWO' : 'DEF_GAME' };
  });
}
export function slotGame(chip, bytes) { return libraryGames(chip, [bytes])[0]; }

export class Human {
  /* slot: a game file (.kcg, studio/api/Makefile) put in the library of a KC_API=1 image (elf:
     firmware/build/kcapi/kcusb.elf), first; its card is 'SLOT'. library: more game files after it (or
     instead), their cards 'SLOT2', 'SLOT3'... (with no slot, the first is 'SLOT'). */
  /* openPauseMs: open() waits up to this long, at random, before its A (a person takes a moment): the engine seeds a
     round from micros() at its start, so with A always at the same moment every run played one of a few games
     (MUNCHER's bot: 14 of 30 runs the same game, 2026-11-28, Q18 step 7b). play.mjs's --bot runs use 1000; 0 (scripts,
     tests) keeps open()'s timing as it was. */
  constructor({ elf = ELF_PATH, seed = 1, reactMs = 220, spreadMs = 60, usb = false, slot = null, library = [], openPauseMs = 0 } = {}) {
    this.openPauseMs = openPauseMs;
    this.rand = seeded(seed * 2654435761);
    Math.random = seeded(seed + 7);  // the SRAM's and ADC's noise: replays alike
    this.sim = new Simulator(BOARD, {});
    this.sim.load(readFileSync(elf), 'kcusb.elf');
    this.chip = this.sim.chip;
    const files = [...(slot ? [slot] : []), ...library];
    this.library = files.length ? libraryGames(this.chip, files) : [];
    this.slot = this.library[0] ?? null;
    this.cards = readCards(this.chip.symbols, this.library);
    this.reactMs = reactMs;
    this.spreadMs = spreadMs;
    this.frames = [];        // [t ms, lights string of 144 (index y*12+x)] each time the picture changes
    this.tones = [];         // [t ms, hz, ms]
    this.events = [];        // [t ms, text]
    this.held = new Set();
    this.downAt = {};
    this.audioAt = 0;
    this.toneNow = null;
    this.frameCalls = 0;
    this.result = null;      // 'lose' | 'win' once frame() returns it
    this.lastScore = 0;
    this.usb = usb;
    if (usb) this.sim.board.setUsb(true);
    this.hookFlush();
  }

  /* The picture shown is the framebuffer as display::flush() takes it: read at any other moment it
     may be half drawn (a game clears it, then draws), which no one ever sees. */
  hookFlush() {
    const flush = this.chip.symbols.get('_ZN7display5flushEv').addr;
    const fbSym = this.chip.symbols.get('_ZN7display2fbE').addr - 0x20000000;
    this.shown = new Uint8Array(144);
    const cpu = this.chip.cpu, fetch16 = this.chip.fetch16.bind(this.chip), ram = this.chip.ram;
    this.chip.fetch16 = (adr) => {
      if (adr === flush && adr === cpu.pc) this.shown.set(ram.subarray(fbSym, fbSym + 144));
      return fetch16(adr);
    };
  }

  get t() { return this.sim.nowMs; }

  /* ---------------------------------------------------------------- the eyes */
  levels() { return this.shown; }  // fb[x * 12 + y], as last flushed to the LEDs
  /* Lights now, as rows: v[y][x] in 0..4. */
  lights() {
    const fb = this.levels(), v = [];
    for (let y = 0; y < 12; y++) { const r = []; for (let x = 0; x < 12; x++) r.push(LIGHT[fb[x * 12 + y] & 7]); v.push(r); }
    return v;
  }
  /* What the hand acts on: the picture a reaction time ago. */
  seen(late = this.reactMs) {
    const t = this.t - late;
    let i = this.frames.length - 1;
    while (i > 0 && this.frames[i][0] > t) i--;
    const s = i >= 0 ? this.frames[i][1] : '0'.repeat(144);
    this.seenAt = i >= 0 ? this.frames[i][0] : 0;  // when that picture came on (a person times motion well)
    const v = [];
    for (let y = 0; y < 12; y++) { const r = []; for (let x = 0; x < 12; x++) r.push(+s[y * 12 + x]); v.push(r); }
    return v;
  }
  /* A reaction time with a person's spread. */
  reaction() { return this.reactMs + (this.rand() + this.rand() - 1) * this.spreadMs; }

  /* ---------------------------------------------------------------- the hands */
  press(b) { if (!this.held.has(b)) { this.held.add(b); this.downAt[b] = this.t; this.sim.press(b, true); } }
  release(b) { if (this.held.has(b)) { this.held.delete(b); this.sim.press(b, false); } }
  /* Hold exactly this set (a finger stays down at least 60 ms). */
  hold(set) {
    const want = new Set(set);
    for (const b of [...this.held]) if (!want.has(b) && this.t - this.downAt[b] >= 60) this.release(b);
    for (const b of want) this.press(b);
  }
  releaseAll() { for (const b of [...this.held]) this.release(b); }
  async holdFor(bs, ms) { for (const b of [].concat(bs)) this.press(b); this.run(ms); for (const b of [].concat(bs)) this.release(b); }
  tap(bs, ms = 90, after = 0) { for (const b of [].concat(bs)) this.press(b); this.run(ms); for (const b of [].concat(bs)) this.release(b); if (after) this.run(after); }

  /* ---------------------------------------------------------------- time */
  run(ms) {
    const end = this.t + ms;
    while (this.t < end - 1e-6) {
      this.sim.run(Math.min(10, end - this.t));
      this.observe();
    }
  }
  observe() {
    const fb = this.levels();
    let s = '';
    for (let y = 0; y < 12; y++) for (let x = 0; x < 12; x++) s += LIGHT[fb[x * 12 + y] & 7];
    const last = this.frames[this.frames.length - 1];
    if (!last || last[1] !== s) this.frames.push([this.t, s]);
    this.hearAudio();
    if (this.scoreSym) {
      const sc = this.score();
      if (sc !== this.lastScore) { this.events.push([this.t, `score ${this.lastScore} -> ${sc}`]); this.lastScore = sc; }
    }
  }

  /* ---------------------------------------------------------------- the ears */
  hearAudio() {
    const a = this.sim.board.audio;
    if (this.audioAt > a.length) this.audioAt = 0;
    // edges since last time; a tone = a run of edges at a steady period
    for (; this.audioAt + 1 < a.length; this.audioAt += 2) {
      const tn = a[this.audioAt] / 1e6, v = a[this.audioAt + 1];
      if (v === 0) continue;
      const tc = this.toneNow;
      if (tc && tn - tc.last < 4) {  // same tone if the next edge comes within 4 ms
        const p = tn - tc.last;
        if (tc.n > 2 && Math.abs(p - tc.period) > 0.25 * tc.period + 0.02) { this.endTone(); this.toneNow = { t0: tn, last: tn, n: 1, period: 0, sum: 0 }; continue; }
        tc.sum += p; tc.n++; tc.period = tc.sum / (tc.n - 1); tc.last = tn;
      } else {
        this.endTone();
        this.toneNow = { t0: tn, last: tn, n: 1, period: 0, sum: 0 };
      }
    }
    if (this.toneNow && this.t - this.toneNow.last > 4) this.endTone();
  }
  endTone() {
    const tc = this.toneNow;
    this.toneNow = null;
    if (!tc || tc.n < 6) return;
    const hz = 1000 / (2 * tc.period);  // a half period between edges of the push-pull drive
    const last = this.tones[this.tones.length - 1];
    if (last && Math.abs(last[1] - hz) < hz * 0.03 && tc.t0 - (last[0] + last[2]) < 3) { last[2] = tc.last - last[0]; return; }
    this.tones.push([tc.t0, Math.round(hz), tc.last - tc.t0]);
  }
  /* Tones heard between t0 and t1, as text. */
  heard(t0 = 0, t1 = Infinity) {
    return this.tones.filter(([t]) => t >= t0 && t < t1).map(([t, hz, ms]) => `${(t / 1000).toFixed(2)}s ${hz}Hz ${ms.toFixed(0)}ms`);
  }

  /* ---------------------------------------------------------------- the board */
  boot() {
    this.sim.run(200);
    this.tap(['left', 'a'], 400);
    this.run(1700);
    return this;
  }
  /* Open a card from the menu as a person does (cards.mjs puts the cursor on it). */
  open(name) {
    toCard(this.sim, this.cards, name.toUpperCase());
    this.game = name.toUpperCase();
    this.hookFrame(this.game);
    this.scoreSym = [...this.chip.symbols.keys()].find((k) => k === '_ZN6engine5scoreE' || k.startsWith('_ZN6engine5scoreE.'));
    this.lastScore = 0;
    if (this.openPauseMs) this.run(this.openPauseMs * this.rand());
    this.tap('a', 90);
    this.startAt = this.t;
    this.events.push([this.t, `open ${this.game}`]);
    return this;
  }
  /* frame() counted and its result read at its return (for the report). */
  hookFrame(name) {
    const lib = name.startsWith('SLOT') ? this.library[name === 'SLOT' ? 0 : Number(name.slice(4)) - 1] : null;
    const defName = lib ? `_ZN2kcL${lib.def.length}${lib.def}E` : `GAME_${name}`;
    const def = [...this.chip.symbols].find(([k]) => k === defName || k.startsWith(`${defName}.`));
    if (!def) return;
    const f = this.chip.flash, a = def[1].addr;
    const fn = (f[a + 4] | (f[a + 5] << 8) | (f[a + 6] << 16) | (f[a + 7] << 24)) >>> 0;
    const cpu = this.chip.cpu, fetch16 = this.chip.fetch16.bind(this.chip);
    let ret = null;
    this.chip.fetch16 = (adr) => {
      if (adr === cpu.pc) {
        if (ret !== null && adr === ret) {
          ret = null;
          const r = cpu.x[10] & 0xff;
          if (r !== 0 && !this.result) { this.result = r === 1 ? 'lose' : r === 2 ? 'win' : `r${r}`; this.events.push([this.t, `frame() returned ${this.result}`]); this.resultAt = this.t; }
        } else if (adr === fn && ret === null) { ret = cpu.x[1] >>> 0; this.frameCalls++; }
      }
      return fetch16(adr);
    };
  }
  score() { const b = this.chip.peek(this.scoreSym, 2); return b[0] | (b[1] << 8); }
  peek(name, n = 1) {
    const s = sym(this.chip, name);
    if (!s) throw new Error(`no symbol ${name}`);
    const o = s.addr - 0x20000000;
    return this.chip.ram.slice(o, o + n);
  }
  u8(name, off = 0) { return this.peek(name, off + 1)[off]; }
  i8(name, off = 0) { const v = this.u8(name, off); return v > 127 ? v - 256 : v; }
  u16(name, off = 0) { const b = this.peek(name, off + 2); return b[off] | (b[off + 1] << 8); }
  i16(name, off = 0) { const v = this.u16(name, off); return v > 32767 ? v - 65536 : v; }
  /* The game pool (engine::pool) at a byte offset. */
  pool(off, n = 1) { return this.peek('_ZN6engine4poolE', off + n).slice(off); }

  /* ---------------------------------------------------------------- a bot plays */
  /* policy(seen, me) -> buttons to hold. Asked every `everyMs` give or take a quarter (at random:
     a hand isn't in step with the game's frames); it sees the picture a reaction time ago. Stops at
     the round's end, or after `ms`.
     The step was exactly 20 ms until 2026-11-28 (Q18 step 7b): in step with the engine's 20 ms
     frames, so every press reached the game at the same point of a frame, and 1.5 ms more input
     latency pushed each one past the same frame's start: BRICKS's bot lost a frame on every move
     (median 78 -> 27.5 in 40 rounds); at 17 or 23 ms both images played alike (74.5 / 78, 73 / 74). */
  play(policy, { ms = 60000, everyMs = 20, untilEnd = true } = {}) {
    const end = this.t + ms;
    let late = this.reaction(), nextLate = this.t + 400, seenT = -Infinity;
    while (this.t < end) {
      if (this.t >= nextLate) { late = this.reaction(); nextLate = this.t + 300 + this.rand() * 500; }
      /* the reaction time wanders, but what one sees never runs backwards */
      seenT = Math.max(seenT, this.t - late);
      late = this.t - seenT;
      this.lastLate = late;
      const want = policy(this.seen(late), this) || [];
      this.hold(want);
      this.run(everyMs * (0.75 + 0.5 * this.rand()));
      if (untilEnd && this.result) break;
    }
    this.releaseAll();
    return this.result;
  }
}

/* ---------------------------------------------------------------- pictures */
export function ascii(s) {  // a lights string (144, y*12+x) or rows
  if (typeof s !== 'string') s = s.map((r) => r.join('')).join('');
  const out = [];
  for (let y = 0; y < 12; y++) { let r = ''; for (let x = 0; x < 12; x++) r += CH[+s[y * 12 + x]]; out.push(r); }
  return out;
}
/* Pictures side by side, each with its time. */
export function strip(frames, perRow = 8) {
  const lines = [];
  for (let i = 0; i < frames.length; i += perRow) {
    const part = frames.slice(i, i + perRow);
    lines.push(part.map(([t]) => (t / 1000).toFixed(2).padEnd(12)).join(' '));
    const pics = part.map(([, s]) => ascii(s));
    for (let y = 0; y < 12; y++) lines.push(pics.map((p) => p[y]).join(' '));
    lines.push('');
  }
  return lines.join('\n');
}
/* The picture shown at each of the given times. */
export function at(h, times) {
  return times.map((t) => {
    let i = h.frames.length - 1;
    while (i > 0 && h.frames[i][0] > t) i--;
    return [t, h.frames[i][1]];
  });
}
/* Frames between t0 and t1, one every `stepMs` (the picture shown then). */
export function film(h, t0, t1, stepMs = 100) {
  const ts = [];
  for (let t = t0; t <= t1; t += stepMs) ts.push(t);
  return at(h, ts);
}

/* Where the light `l` is in rows v (a list of [x, y]). */
export function find(v, l) {
  const r = [];
  for (let y = 0; y < 12; y++) for (let x = 0; x < 12; x++) if (v[y][x] === l) r.push([x, y]);
  return r;
}
