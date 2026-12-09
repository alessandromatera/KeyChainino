/*
 * kcapi.test.mjs — the KC API on the simulated chip: the system built with it (firmware: make
 * the stock image, build/kcusb.elf) and game files in its library (studio/api: make
 * all-examples, build/gcc/). make test-kcapi builds both and runs this, then every example
 * (tools/kc_examples.mjs) with both compilers.
 *
 * What the host tests (firmware test/test_kcapi.cpp) can't show: a game file linked on its own,
 * moved by its fix-ups and running from the library, the menu finding it (or refusing a damaged
 * one), its melody as heard, its record and its save in the DataFlash, kept by its id across a power
 * cycle and a move, and games installed and removed over the USB link.
 */
import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'fs';
import { dirname, join } from 'path';
import { fileURLToPath } from 'url';
import { Human, KC_LIB_BASE, libraryEnd } from '../tools/human/human.mjs';
import { readGame, placeGame } from '../../web/src/kc-game.mjs';
import { Simulator } from '../src/sim.mjs';
import { BOARD, ELF_PATH } from '../tools/human/human.mjs';

const here = dirname(fileURLToPath(import.meta.url));
const ELF = ELF_PATH;  // the board's build (tools/fw.mjs)
const GAMES = join(here, '..', '..', 'studio', 'api', 'build', 'gcc');
const kcg = (name) => readFileSync(join(GAMES, `${name}.kcg`));
const EXPECTED = [/^reset: /, /^ROM jump/, /^power-on with the download pin/];

function clean(h) {
  const bad = h.sim.log.filter(([, m]) => !EXPECTED.some((re) => re.test(m)));
  assert.deepEqual(bad.map(([t, m]) => `${(t / 1e6).toFixed(1)} ms: ${m}`), []);
}

/* A board with this DataFlash (the saves) and this game file first in its library (then more), woken,
   in the menu. */
function board(game, dataFlash = null, more = []) {
  const h = new Human({ elf: ELF, slot: game, library: more });
  if (dataFlash) h.sim.setDataFlash(dataFlash);
  return h.boot();
}

/* The game's id (firmware/src/kcapi.cpp, kc::id()): its name's FNV-1a. */
function idOf(name) {
  let x = 2166136261;
  for (const c of Buffer.from(name)) x = Math.imul(x ^ c, 16777619) >>> 0;
  return x;
}
/* The newest record the DataFlash holds for this id (a library log: id, record, ...): the last copy. */
function keptRecord(h, name) {
  const df = h.sim.dataFlash(), id = idOf(name);
  let rec = null;
  for (let i = 0; i + 6 <= df.length; i++)
    if (((df[i] | (df[i + 1] << 8) | (df[i + 2] << 16) | (df[i + 3] << 24)) >>> 0) === id)
      rec = df[i + 4] | (df[i + 5] << 8);
  return rec;
}

test('a game file is one more card before TOOLS; a damaged one is not', () => {
  const blank = new Human({ elf: ELF }).boot();
  const nStock = blank.u8('_ZN4menuL5nMainE');
  clean(blank);
  const h = board(kcg('1.Catch'));
  assert.equal(h.u8('_ZN4menuL5nMainE'), nStock + 1, 'CATCH: one more card');
  assert.equal(h.cards.main.at(-1), 'SLOT');
  const tool = board(kcg('1.RememberAChoice'));
  assert.equal(tool.u8('_ZN4menuL5nMainE'), nStock, 'a TOOL goes in TOOLS, not the carousel');
  /* the same file saying it lies somewhere else (its base word changed): refused, not shown */
  const bad = Buffer.from(placeGame(readGame(kcg('1.Catch')), libraryEnd(blank.chip)));
  bad.writeUInt32LE(libraryEnd(blank.chip) + 0x1000, 8);
  assert.equal(board(bad).u8('_ZN4menuL5nMainE'), nStock, 'a header that doesn\'t fit is no card');
  /* half written (its first 64 bytes last: an erased header) */
  const half = Buffer.from(kcg('1.Catch'));
  half.fill(0xff, 0, 256);
  assert.equal(board(half).u8('_ZN4menuL5nMainE'), nStock, 'an erased header is no card');
  clean(h);
});

test('CATCH from the library: its intro melody as written, a round, the record kept by its id', () => {
  const h = board(kcg('1.Catch')).open('SLOT');
  h.run(2500);
  /* INTRO_TUNE("T360 G6 C7 E G:2 E:2 G:4"): 167 ms a beat, the notes as written */
  const notes = h.tones.filter(([t]) => t > h.startAt).slice(0, 6).map(([, hz, ms]) => [hz, Math.round(ms / 10) * 10]);
  const want = [[1568, 150], [2093, 150], [2637, 150], [3136, 320], [2637, 320], [3136, 650]];
  assert.equal(notes.length, 6, `the intro's notes: ${JSON.stringify(notes)}`);
  for (let i = 0; i < 6; i++) {
    assert.ok(Math.abs(notes[i][0] - want[i][0]) <= 3, `note ${i}: ${notes[i][0]} Hz, want ${want[i][0]}`);
    assert.ok(Math.abs(notes[i][1] - want[i][1]) <= 20, `note ${i}: ${notes[i][1]} ms, want ~${want[i][1]}`);
  }
  /* A player: the basket (FULL along row 11) under the lowest fruit (BRIGHT) for 20 s, then hands off
     until the three misses end the round. */
  const steer = (v) => {
    const row = v[11].map((l, x) => (l === 4 ? x : -1)).filter((x) => x >= 0);
    if (!row.length) return [];
    let fx = -1, fy = -1;
    for (let y = 0; y < 11; y++) for (let x = 0; x < 12; x++) if (v[y][x] === 3 && y > fy) { fx = x; fy = y; }
    if (fx < 0) return [];
    const mid = row[0] + 1;
    return fx < mid ? ['left'] : fx > mid ? ['right'] : [];
  };
  h.play(steer, { ms: 20000 });
  while (!h.result && h.t < 90000) h.run(50);
  assert.equal(h.result, 'lose', 'three missed: lost');
  assert.ok(h.lastScore > 0, `caught some: ${h.lastScore}`);
  h.run(14000);
  assert.equal(keptRecord(h, 'CATCH'), h.lastScore, 'the record in the DataFlash, under CATCH\'s id');
  clean(h);
});

test('FILL keeps its record across a power cycle; the same file renamed is another game', () => {
  /* Round 1: A at every bar's three quarters scores; the record is kept */
  const h = board(kcg('7.Record')).open('SLOT');
  h.run(1200);
  while (!h.result && h.t < 60000) {
    const pic = h.lights();
    const bar = pic[9].filter((v) => v > 0).length;
    if (bar >= 9) h.tap('a', 60, 200);
    else h.run(20);
  }
  assert.equal(h.result, 'win', 'five turns: won');
  h.run(15000);
  const best = keptRecord(h, 'FILL');
  assert.ok(best > 0 && best === h.lastScore, `the record ${best}, the score ${h.lastScore}`);
  /* Power cycle (a new chip, the same DataFlash): FILL's setup() scrolls BEST first */
  const again = board(kcg('7.Record'), h.sim.dataFlash()).open('SLOT');
  again.run(1500);
  assert.equal(again.frameCalls, 0, 'BEST and the record scroll (in setup()) before the first loop');
  /* the same game file under another name (FILM): its id differs, so no record of its own */
  const renamed = Buffer.from(kcg('7.Record'));
  const at = renamed.indexOf(Buffer.from('FILL\0'));
  assert.ok(at > 0);
  renamed.write('FILM', at);
  const other = board(renamed, h.sim.dataFlash()).open('SLOT');
  other.run(1500);
  assert.ok(other.frameCalls > 40, `FILM starts at once, no BEST: ${other.frameCalls} loops`);
  assert.equal(other.lights()[7].filter((v) => v > 0).length, 5, 'five turns to go');
  clean(other);
});

test('LAMP saves its light in leave() and finds it after a power cycle', () => {
  const h = board(kcg('1.RememberAChoice')).open('SLOT');
  h.run(1200);
  const level = () => h.levels()[5 * 12 + 5];
  assert.equal(level(), 4, 'MEDIUM at first (BR_MID)');
  h.tap('up', 90, 200);
  h.tap('up', 90, 200);
  assert.equal(level(), 7, 'Up twice: FULL');
  h.holdFor(['b', 'a'], 1500);  // leave(): save(light)
  h.run(800);
  const again = board(kcg('1.RememberAChoice'), h.sim.dataFlash()).open('SLOT');
  again.run(1200);
  assert.equal(again.levels()[5 * 12 + 5], 7, 'FULL again after the power cycle');
  clean(again);
});

test('two game files: each its own card and record, kept by its id wherever it lies', () => {
  /* CATCH after the stock game files, FILL moved 4 KB further: FILL won, its record kept under its id, none for CATCH */
  const h = board(kcg('1.Catch'), null, [kcg('7.Record')]);
  const lib0 = libraryEnd(new Human({ elf: ELF }).chip);
  assert.deepEqual(h.library.map((g) => [g.name, g.at]), [['CATCH', lib0], ['FILL', lib0 + 0x1000]]);
  assert.deepEqual(h.cards.main.slice(-2), ['SLOT', 'SLOT2'], 'both cards, in the flash\'s order');
  h.open('SLOT2');
  h.run(1200);
  while (!h.result && h.t < 60000) {
    const bar = h.lights()[9].filter((v) => v > 0).length;
    if (bar >= 9) h.tap('a', 60, 200);
    else h.run(20);
  }
  assert.equal(h.result, 'win', 'FILL from its second place: won');
  h.run(15000);
  assert.ok(keptRecord(h, 'FILL') > 0 && keptRecord(h, 'FILL') === h.lastScore, `FILL's record ${keptRecord(h, 'FILL')}`);
  assert.equal(keptRecord(h, 'CATCH'), null, 'none for CATCH');
  /* the stack through a round and its record kept: 3 KB it never reaches, as the stock image (firmware.test.mjs) */
  const st = h.sim.stack();
  assert.ok(st.room > 3072, `RAM the stack never reached: ${st.room} B (${st.used} B used)`);
  console.log(`  stack: ${st.used} B used of ${st.size}, ${st.room} B never reached`);
  /* a power cycle with FILL alone, now in the first place after the stock games: its record found (BEST scrolls in setup()) */
  const again = board(kcg('7.Record'), h.sim.dataFlash()).open('SLOT');
  again.run(1500);
  assert.equal(again.frameCalls, 0, 'BEST and the record scroll before the first loop');
  clean(again);
});

test('the gear cannot take a library game out: no GAMES item, nothing held removes one', () => {
  /* CATCH at the library's start, FILL after it. From the menu: Left to the gear, A, Right x3 (SLEEP, SCORES, VERSION). */
  const h = board(kcg('1.Catch'), null, [kcg('7.Record')]);
  const cards = h.u8('_ZN4menuL5nMainE');
  const lib0 = h.library[0].at;
  const before = Buffer.from(h.sim.chip.flash.subarray(lib0, lib0 + 0x2000));
  h.tap('left', 90, 500);
  h.tap('a', 90, 500);
  for (let i = 0; i < 3; i++) h.tap('right', 90, 400);
  h.run(1000);
  h.tap('up', 90, 500);
  h.holdFor('a', 3000);
  h.run(3000);
  assert.equal(h.u8('_ZN4menuL5nMainE'), cards, 'no card fewer');
  assert.ok(Buffer.compare(before, Buffer.from(h.sim.chip.flash.subarray(lib0, lib0 + 0x2000))) === 0, 'the flash is as it was');
});

test('games installed over the USB link (LIB, LIB ERASE, LIB WRITE), one taken out (LIB REMOVE)', () => {
  /* The system with the KC API and an empty library, plugged into a computer that opens the port. */
  const sim = new Simulator(BOARD);
  sim.load(readFileSync(ELF), 'kcusb.elf');
  sim.chip.eraseCode(KC_LIB_BASE, 0x70000);  // the stock game files taken out: an empty library
  sim.board.setUsb(true);
  sim.chip.usbHost.connect();
  sim.chip.usbHost.open();
  sim.run(1500);
  const h = sim.chip.usbHost;
  const ask = (line, ms = 3000) => {
    h.take();
    h.write(line + '\n');
    let got = '';
    for (let t = 0; t < ms; t += 5) {
      sim.run(5);
      got += h.take();
      if (/^(ok|err)[^\n]*\n/m.test(got)) return got;
    }
    return got;
  };
  const restart = () => {
    assert.equal(ask('RESTART'), 'ok\n');
    sim.run(1500);
    assert.equal(h.state, 'configured', 'the port is back');
    h.open();
    sim.run(100);
  };
  const hex = (n) => n.toString(16).toUpperCase();
  /* As tools/kc_link.py --game and the page do it: a free place, the fix-ups applied, erase, the bytes
     past the first 64, then the first 64 (the header's magic) */
  const install = (file, at) => {
    const g = placeGame(readGame(kcg(file)), at);
    const t0 = sim.nowMs;
    assert.equal(ask(`LIB ERASE ${hex(at)} ${hex(g.length)}`), 'ok\n');
    const offs = [];
    for (let o = 64; o < g.length; o += 64) offs.push(o);
    offs.push(0);
    for (const o of offs) {
      const chunk = g.subarray(o, Math.min(o + 64, g.length));
      assert.equal(ask(`LIB WRITE ${hex(at + o)} ${Buffer.from(chunk).toString('hex').toUpperCase()}`), 'ok\n', `LIB WRITE ${hex(at + o)}`);
    }
    console.log(`  ${file}: LIB ERASE and ${offs.length} LIB WRITEs, ${g.length} bytes at ${hex(at)}, in ${(sim.nowMs - t0).toFixed(0)} ms`);
    for (let i = 0; i < g.length; i++) assert.equal(sim.chip.flash[at + i], g[i], `the byte at ${hex(at + i)}`);
    return g;
  };
  assert.match(ask('INFO'), / api=1\n$/, 'INFO says the KC API');
  const B = KC_LIB_BASE, hx = (n) => hex(n).toLowerCase();
  assert.equal(ask('LIB'), `ok n=0 base=${hx(B)} end=70000 align=1000\n`, 'an empty library');
  assert.match(ask('GAMES'), /ok n=0\n$/, 'no game at all');
  const catchBytes = install('1.Catch', B);
  install('2.Dodge', B + 0x1000);
  assert.equal(ask(`LIB WRITE ${hx(B + 0x400)} 00000000`), 'err used\n', 'into CATCH\'s space: refused');
  restart();
  assert.equal(ask('LIB'), `l ${hex(B)} ${hex(catchBytes.length).padStart(5, '0')} 0 0 CATCH\nl ${hex(B + 0x1000)} ${ask('LIB').match(new RegExp(`l ${hex(B + 0x1000)} (\\w+)`))[1]} 0 0 DODGE\nok n=2 base=${hx(B)} end=70000 align=1000\n`);
  assert.match(ask('GAMES'), /^g 0 47 10 0 CATCH\ng 1 46 10 0 DODGE\nok n=2\n$/, 'both in the menu, in the flash\'s order');
  assert.equal(ask(`LIB REMOVE ${hx(B)}`), 'ok\n');
  assert.match(ask('LIB'), new RegExp(`^l ${hex(B + 0x1000)} \\w+ 0 0 DODGE\\nok n=1 `), 'CATCH gone');
  restart();
  assert.match(ask('GAMES'), /^g 0 47 10 0 DODGE\nok n=1\n$/, 'DODGE alone');
  const st = sim.stack();
  assert.ok(st.room > 3072, `RAM the stack never reached, through the link's commands: ${st.room} B`);
  /* the code area opened (for the library's writes only, as boot.test.mjs and update.test.mjs expect of theirs) */
  const bad = sim.log.filter(([, m]) => ![...EXPECTED, /^RB_ROM_CODE_WE set/].some((re) => re.test(m)));
  assert.deepEqual(bad.map(([t, m]) => `${(t / 1e6).toFixed(1)} ms: ${m}`), []);
});

test('the connected picture stays on the matrix through a game\'s erase and its removal (a page at a time)', () => {
  /* tools/link_picture.mjs prints the numbers. Before 2026-11-25 a game's LIB ERASE and LIB REMOVE parked the
     scan for the whole erase (16 ms a 256-byte page: 4.3 s for LANTERN), and the picture was gone meanwhile. */
  const sim = new Simulator(BOARD);
  sim.load(readFileSync(ELF), 'kcusb.elf');
  sim.chip.eraseCode(KC_LIB_BASE, 0x70000);
  sim.board.setUsb(true);
  sim.chip.usbHost.connect();
  sim.chip.usbHost.open();
  sim.run(1500);
  const h = sim.chip.usbHost;
  let windows = [];
  const ask = (line) => {
    h.take();
    h.write(line + '\n');
    let got = '';
    for (let t = 0; t < 60000; t += 2) {
      windows.push(sim.picture(2).reduce((a, b) => a + b, 0));
      got += h.take();
      if (/^(ok|err)[^\n]*\n/m.test(got)) return got;
    }
    return got;
  };
  assert.match(ask('INFO'), /^ok /);
  sim.run(400);
  const rest = Array.from({ length: 20 }, () => sim.picture(2).reduce((a, b) => a + b, 0)).reduce((a, b) => a + b, 0) / 20;
  assert.ok(rest > 1, `the picture is lit at rest: ${rest} mA`);
  const g = placeGame(readGame(readFileSync(join(dirname(ELF_PATH), 'stockgames', 'LANTERN.kcg'))), KC_LIB_BASE);
  const lit = () => {
    const dark = windows.filter((w) => w < rest / 3).length;
    let run = 0, worst = 0;
    for (const w of windows) { run = w >= rest / 3 ? 0 : run + 2; worst = Math.max(worst, run); }
    const r = { share: 1 - dark / windows.length, worst, ms: windows.length * 2 };
    windows = [];
    return r;
  };
  assert.equal(ask(`LIB ERASE ${KC_LIB_BASE.toString(16)} ${g.length.toString(16)}`), 'ok\n');
  const erase = lit();
  const offs = [];
  for (let o = 64; o < g.length; o += 64) offs.push(o);
  offs.push(0);  // the header's magic last
  for (const o of offs) {
    const chunk = Buffer.from(g.subarray(o, Math.min(o + 64, g.length))).toString('hex').toUpperCase();
    assert.equal(ask(`LIB WRITE ${(KC_LIB_BASE + o).toString(16).toUpperCase()} ${chunk}`), 'ok\n');
  }
  const write = lit();
  windows = [];
  assert.equal(ask(`LIB REMOVE ${KC_LIB_BASE.toString(16)}`), 'ok\n');
  const remove = lit();
  assert.ok(write.share >= 0.8, `LIB WRITE: lit ${(100 * write.share).toFixed(0)} % of the time`);
  console.log(`  LIB ERASE ${(erase.ms / 1000).toFixed(1)} s, lit ${(100 * erase.share).toFixed(0)} %, longest dark ${erase.worst} ms; LIB REMOVE ${(remove.ms / 1000).toFixed(1)} s, lit ${(100 * remove.share).toFixed(0)} %, longest dark ${remove.worst} ms`);
  for (const [what, r] of [['LIB ERASE', erase], ['LIB REMOVE', remove]]) {
    assert.ok(r.worst <= 40, `${what}: the picture was gone for ${r.worst} ms at a stretch`);
    assert.ok(r.share >= 0.4, `${what}: the picture was lit in ${(100 * r.share).toFixed(0)} % of the time`);
  }
});
