/*
 * The firmware update over the USB link (firmware/updater/, 2026-11-25) on the simulated chip
 * and board: the stock firmware's UPDATE, the updater copied into RAM and run from there, polled USB on the
 * same port (the computer keeps it open), the image written through the bootloader's drive writer, the reset
 * into the new games; and what a cut, a wrong file or a silent page leave behind.
 *
 * The other image is the build without the radio (make RADIO=0 in firmware/: build/noradio/kcusb.uf2), a
 * different image for the same board; the test goes there and back.
 *
 * Needs make and make RADIO=0 in firmware/; skips without them.
 */
import test from 'node:test';
import assert from 'node:assert/strict';
import { existsSync, readFileSync } from 'fs';
import { dirname, join } from 'path';
import { fileURLToPath } from 'url';
import { Simulator } from '../src/sim.mjs';
import { BOARD, FW_BUILD } from '../tools/fw.mjs';

const here = dirname(fileURLToPath(import.meta.url));
const FW = FW_BUILD;
const STOCK = join(FW, 'kcusb.elf'), STOCK_UF2 = join(FW, 'kcusb.uf2'), OTHER_UF2 = join(FW, 'noradio', 'kcusb.uf2');
const have = [STOCK, STOCK_UF2, OTHER_UF2].every(existsSync);
const opts = have ? {} : { skip: 'no build (make and make RADIO=0 in firmware/)' };

/* What a page sends: a .uf2's payloads from 0x4000 in order, and the header's length, sum and family. */
function imageOf(path, whole = false) {
  const d = readFileSync(path);
  const pages = new Map();
  for (let o = 0; o + 512 <= d.length; o += 512) if (whole || d.readUInt32LE(o + 12) < 0x20000) pages.set(d.readUInt32LE(o + 12), d.subarray(o + 32, o + 32 + 256));  // the system only: the stock game files (library, from 0x20000) are not part of an UPDATE
  const top = Math.max(...pages.keys()) + 256;
  const bytes = new Uint8Array(top - 0x4000);
  for (const [a, p] of pages) bytes.set(p, a - 0x4000);
  const h = Buffer.from(bytes.buffer, 0x100, 32);
  /* length: what UPDATE announces (the stream's); the header's own length covers the system only */
  return { bytes, family: h.readUInt32LE(4), length: whole ? bytes.length : h.readUInt32LE(12), sum: h.readUInt32LE(16) };
}
const STOCK_IMG = have ? imageOf(STOCK_UF2) : null, OTHER_IMG = have ? imageOf(OTHER_UF2) : null;
const STOCK_WHOLE = have ? imageOf(STOCK_UF2, true) : null, OTHER_WHOLE = have ? imageOf(OTHER_UF2, true) : null;
const hex = (v) => v.toString(16).toUpperCase();

function plugged() {
  const sim = new Simulator(BOARD);
  sim.load(readFileSync(STOCK), 'kcusb.elf');
  sim.board.setUsb(true);
  sim.chip.usbHost.connect();
  sim.chip.usbHost.open();
  sim.run(1500);
  return sim;
}

function ask(sim, line, ms = 2000) {
  const h = sim.chip.usbHost;
  h.take();
  h.write(line + '\n');
  let got = '';
  for (let t = 0; t < ms; t += 5) {
    sim.run(5);
    got += h.take();
    if (/^(ok|err)[^\n]*\n/m.test(got)) return got;
  }
  return got;
}

/* UPDATE, its ok, then `send` bytes of the image (all of it by default); the answer line (or '' when the port
   went with none), how long the stream took, and the pictures seen on the way. */
function update(sim, img, { send = img.bytes.length, announce = img, during } = {}) {
  const h = sim.chip.usbHost;
  const ok = ask(sim, `UPDATE ${hex(announce.length)} ${hex(announce.sum)} ${hex(announce.family)}`);
  assert.equal(ok, 'ok\n', 'UPDATE accepted');
  const t0 = sim.nowMs;
  h.write(img.bytes.subarray(0, send));
  let got = '';
  for (let t = 0; t < 20000; t += 10) {
    sim.run(10);
    during?.(sim, sim.nowMs - t0);
    got += h.take();
    if (got.includes('\n') || h.state !== 'configured') break;
  }
  return { answer: got, ms: sim.nowMs - t0 };
}

/* The port again after the board's restart, opened, and INFO's image. */
function imageAfter(sim) {
  const h = sim.chip.usbHost;
  for (let t = 0; t < 1000 && h.state === 'configured'; t += 10) sim.run(10);  // the port goes first
  assert.notEqual(h.state, 'configured', 'the port went');
  for (let t = 0; t < 4000 && !(h.state === 'configured' && h.strings[2] === 'KC-USB'); t += 50) sim.run(50);
  if (h.strings[2] !== 'KC-USB') return h.strings[2] ?? h.state;
  h.open();
  sim.run(100);
  const m = /image=([0-9A-F]{8})/.exec(ask(sim, 'INFO'));
  return m ? parseInt(m[1], 16) : null;
}

/* The matrix: lit LEDs per row (each LED brighter than a twentieth of the brightest). */
function rowsLit(sim, ms = 40) {
  const g = sim.board.grid(sim.picture(ms));
  const max = Math.max(...g.flat());
  return g.map((row) => row.filter((v) => max > 0.05 && v > max / 20).length);
}

/* Only what a run may say: resets, the code area opened for writing, flash commands. */
function clean(sim) {
  const bad = sim.log.filter(([, m]) => !/^reset: |^RB_ROM_CODE_WE set/.test(m));
  assert.deepEqual(bad.map(([t, m]) => `${(t / 1e6).toFixed(1)} ms: ${m}`), []);
}

test('UPDATE: to another image and back, over the open port, each in a few seconds', opts, () => {
  const sim = plugged();
  assert.match(ask(sim, 'INFO'), /proto=3 /);
  assert.notEqual(OTHER_IMG.sum, STOCK_IMG.sum);
  const piles = [];
  const r = update(sim, OTHER_IMG, {
    during: (s, ms) => { if (piles.length < 3 && ms > 300 * (piles.length + 1)) piles.push(rowsLit(s, 12)); },
  });
  assert.equal(r.answer, 'ok\n', 'written, checked, committed');
  console.log(`  stock -> no-radio image: ${(OTHER_IMG.length / 1024).toFixed(0)} KB in ${(r.ms / 1000).toFixed(2)} s`);
  /* The drive's pile while it went: it grows from the bottom row up. */
  const lit = piles.map((p) => p.reduce((a, b) => a + b, 0));
  console.log(`  the pile at 0.3, 0.6, 0.9 s: ${lit.join(', ')} LEDs`);
  assert.ok(lit.length === 3 && lit[0] > 0 && lit[1] > lit[0] && lit[2] > lit[1], `growing: ${lit}`);
  assert.equal(piles[2][11], 12, 'the bottom row full first');
  const above = piles[0].slice(0, 7).reduce((a, b) => a + b, 0);
  assert.ok(above <= 3, `nothing in the top rows but the falling drop(s) seen in the 12 ms window: ${above}`);
  assert.equal(imageAfter(sim), OTHER_IMG.sum, 'the board runs the new image');
  /* And back, with the updater the new image carries. */
  const back = update(sim, STOCK_IMG);
  assert.equal(back.answer, 'ok\n');
  assert.equal(imageAfter(sim), STOCK_IMG.sum, 'the stock image again');
  assert.deepEqual(sim.chip.usbHost.errors, []);
  clean(sim);
});

/* The library as LIB lists it: the game names. */
function library(sim) {
  const h = sim.chip.usbHost;
  h.take();
  h.write('LIB\n');
  let got = '';
  for (let t = 0; t < 2000 && !/^ok n=[^\n]*\n/m.test(got); t += 5) {  // the whole line: its rest would come in front of the next answer
    sim.run(5);
    got += h.take();
  }
  return got.split('\n').filter((l) => l.startsWith('l ')).map((l) => l.split(' ').slice(5).join(' '));  // TENNIS FOR TWO whole
}
const twice = (names) => names.filter((n, i) => names.indexOf(n) !== i);

test('UPDATE of the whole image (proto 3): the system and the stock game files in one stream', opts, () => {
  assert.ok(STOCK_WHOLE.bytes.length > STOCK_IMG.bytes.length + 0x10000, `the whole image holds the game files: ${STOCK_WHOLE.bytes.length} against ${STOCK_IMG.bytes.length}`);
  const sim = plugged();
  const was = library(sim);
  assert.ok(was.length > 20, `the stock games are there: ${was.length}`);
  assert.deepEqual(twice(was), [], 'no name twice');
  /* Another build's whole image (no radio): its stock games are one fewer (no TENNIS FOR TWO), so its game files end
     earlier and the old copies of the last ones lie past its end (the stream writes nothing there: the library past
     the image is the owner's). The new system's scan erases them: one copy of each, records kept. */
  const r = update(sim, OTHER_WHOLE);
  assert.equal(r.answer, 'ok\n', 'written, checked, committed');
  console.log(`  stock -> no-radio, whole: ${(OTHER_WHOLE.bytes.length / 1024).toFixed(0)} KB in ${(r.ms / 1000).toFixed(2)} s`);
  assert.equal(imageAfter(sim), OTHER_IMG.sum, 'the board runs the new image');
  const fewer = library(sim);
  assert.deepEqual(twice(fewer), [], 'no copy left behind');
  assert.deepEqual(fewer, was.filter((n) => n !== 'TENNIS FOR TWO'), 'the no-radio image\'s games, in its order');
  /* And the stock whole image back: its game files are all there. */
  const back = update(sim, STOCK_WHOLE);
  assert.equal(back.answer, 'ok\n');
  console.log(`  no-radio -> stock, whole: ${(STOCK_WHOLE.bytes.length / 1024).toFixed(0)} KB in ${(back.ms / 1000).toFixed(2)} s`);
  assert.equal(imageAfter(sim), STOCK_IMG.sum);
  assert.deepEqual(library(sim), was, 'the stock games again, each once');
  assert.deepEqual(sim.chip.usbHost.errors, []);
  clean(sim);
});

test('the whole stream cut in the game files: no commit, the drive opens', opts, () => {
  const sim = plugged();
  const r = update(sim, OTHER_WHOLE, { send: OTHER_WHOLE.bytes.length - 0x10000 });
  assert.equal(r.answer, 'err timeout\n');
  assert.equal(imageAfter(sim), 'KC-USB drive');
});

test('UPDATE with a sum other than the image\'s: "err header", nothing written, the old games start', opts, () => {
  const sim = plugged();
  const r = update(sim, OTHER_IMG, { announce: { ...OTHER_IMG, sum: (OTHER_IMG.sum ^ 1) >>> 0 } });
  assert.equal(r.answer, 'err header\n');
  assert.equal(imageAfter(sim), STOCK_IMG.sum, 'the stock image still runs');
});

test('the page silent after the ok: "err timeout", nothing written, the old games start', opts, () => {
  const sim = plugged();
  const r = update(sim, OTHER_IMG, { send: 0 });
  assert.equal(r.answer, 'err timeout\n');
  assert.ok(r.ms > 4900 && r.ms < 6000, `after 5 s: ${r.ms.toFixed(0)} ms`);
  assert.equal(imageAfter(sim), STOCK_IMG.sum);
});

test('the page stops half way: "err timeout", no commit, so the bootloader opens the drive', opts, () => {
  const sim = plugged();
  const r = update(sim, OTHER_IMG, { send: OTHER_IMG.length >> 1 });
  assert.equal(r.answer, 'err timeout\n');
  assert.equal(imageAfter(sim), 'KC-USB drive', 'the drive, for the .uf2');
});

test('the port closed half way (the tab shut): the board leaves at once, the drive opens', opts, () => {
  const sim = plugged();
  const h = sim.chip.usbHost;
  let closed = false;
  const r = update(sim, OTHER_IMG, {
    during: (s, ms) => {
      if (!closed && ms > 500) {  // the update is the system alone, 63 KB: about 1.1 s
        closed = true;
        h.outQueue = [];  // the browser's writes go with the port
        h.close();
      }
    },
  });
  assert.equal(r.answer, '', 'nobody to answer');
  assert.ok(r.ms < 1500, `gone ${(r.ms - 500).toFixed(0)} ms after the close`);
  assert.equal(imageAfter(sim), 'KC-USB drive');
});

test('the cable out half way (the cell in): the bootloader finds no commit; plugged in again, the drive', opts, () => {
  const sim = plugged();
  let out = false;
  const r = update(sim, OTHER_IMG, {
    during: (s, ms) => {
      if (!out && ms > 500) {
        out = true;
        s.board.setUsb(false);
      }
    },
  });
  assert.equal(r.answer, '');
  sim.run(4000);  // the drive's arrow, then its sleep
  sim.board.setUsb(true);
  assert.equal(imageAfter(sim), 'KC-USB drive');
});
