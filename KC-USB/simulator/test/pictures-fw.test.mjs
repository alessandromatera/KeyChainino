/*
 * The Pictures firmware (firmware/pictures/, make PICTURES=1) on the simulated chip and
 * board, seen and heard as a person would (tools/human/human.mjs): the book on USB at once, the D-pad's four
 * slides and their wrap, A and B never changing the picture (A animates, B turns the sound off and on), every picture's tune, the link (INFO fw=pictures,
 * the Pictures items in (an empty one with `ITEM <id> -`) and the stock's refused, the book after BYE at the page's drawing), the cell (asleep at
 * the start, sleep after 30 s untouched with the place kept, Left + A back to it), the drop in a .uf2, and the
 * stock firmware's saves left as they were.
 *
 * Needs make PICTURES=1 in firmware/ (build/pictures/kcusb.elf); skips without it.
 */
import test from 'node:test';
import assert from 'node:assert/strict';
import { execFileSync } from 'child_process';
import { existsSync, mkdtempSync, readFileSync, rmSync, writeFileSync } from 'fs';
import { tmpdir } from 'os';
import { dirname, join } from 'path';
import { fileURLToPath } from 'url';
import { Human } from '../tools/human/human.mjs';
import { Simulator } from '../src/sim.mjs';
import { loadFirmware } from '../src/loader.mjs';
import { BOARD, fw } from '../tools/fw.mjs';
import { PICTURES } from '../../firmware/pictures/art/pictures.mjs';
import { TUNES, FX_TUNES, SOUND_ON_TUNE } from '../../firmware/pictures/art/tunes.mjs';
import { VERSION_RE } from './version.mjs';

const ELF = fw('pictures', 'kcusb.elf');
const FW_TOOLS = join(dirname(fileURLToPath(import.meta.url)), '..', '..', 'firmware', 'tools');
const skip = existsSync(ELF) ? false : 'make PICTURES=1 in firmware/ first';

const DROP = 0x20000;       // pictures.h PIC_DROP_ADDR
const ITEM_PAGE = (id) => 32 + 2 * id;  // save.cpp: the items' logs after 16 + 16 pages, two pages each

/* A picture's still as the lights string human.mjs keeps (y * 12 + x; 4 lit, 0 dark). */
const rowsLights = (rows) => rows.map((r) => [...r].map((c) => (c === '#' ? '4' : '0')).join('')).join('');
const still = (id) => rowsLights(PICTURES.find((p) => p.id === id).frames[0]);

/* A drawing (12 strings of # and .) packed as pictures.h's 18 bytes. */
function pack(rows) {
  const b = new Uint8Array(18);
  rows.forEach((r, y) => [...r].forEach((c, x) => { if (c === '#') { const i = y * 12 + x; b[i >> 3] |= 1 << (i & 7); } }));
  return b;
}
const hex = (b) => [...b].map((v) => v.toString(16).padStart(2, '0')).join('');
const grid = (fn) => Array.from({ length: 12 }, (_, y) => Array.from({ length: 12 }, (_, x) => (fn(x, y) ? '#' : '.')).join(''));
const DRAW_X = grid((x, y) => x === y || x === 11 - y);          // a cross
const DRAW_BOX = grid((x, y) => x === 2 || x === 9 || y === 2 || y === 9);  // a box

/* The default choice (art/pictures.mjs ON_DEVICE_AT_START), in the library's order. */
const BOOK = ['smile', 'heart', 'star', 'dog', 'car'];

/* Settings, ITEM 11 (pictures.h): format, selected, volume, 0, choice[32], dropId[4]. */
function settings({ selected = 0, volume = 1, choice = BOOK, dropId = 0 } = {}) {
  const uids = { smile: 0, heart: 1, star: 14, dog: 21, car: 48, cake: 64, bee: 31 };
  const b = new Uint8Array(40);
  b[0] = 1; b[1] = selected; b[2] = volume;
  for (const id of choice) b[4 + (uids[id] >> 3)] |= 1 << (uids[id] & 7);
  new DataView(b.buffer).setUint32(36, dropId, true);
  return b;
}

function board({ usb = true, computer = false, seed = 1, drop = null, saves = null } = {}) {
  const h = new Human({ elf: ELF, usb, seed });
  if (saves) {
    const df = h.sim.dataFlash();
    df.set(saves);
    h.sim.setDataFlash(df);
  }
  if (drop) h.chip.flash.set(drop, DROP);
  if (computer) {
    h.chip.usbHost.connect();
    h.chip.usbHost.open();
  }
  return h;
}

/* The picture shown now, and whether it stayed so for the last ms. */
const now = (h) => h.frames.at(-1)[1];
function settle(h, ms = 6000) {  // a show and its tune over: the still stays
  h.run(ms);
  return now(h);
}

function ask(h, line, ms = 3000) {
  const u = h.chip.usbHost;
  u.take();
  u.write(line + '\n');
  let got = '';
  for (let t = 0; t < ms; t += 5) {
    h.run(5);
    got += u.take();
    if (/^(ok|err)[^\n]*\n/m.test(got)) return got;
  }
  return got;
}

/* The first notes of a tune, as Hz (the notation of art/tunes.mjs). */
function hzOf(text, n) {
  const NAMES = { C: 0, D: 2, E: 4, F: 5, G: 7, A: 9, B: 11 };
  const out = [];
  for (const tok of text.split(/\s+/)) {
    const m = /^([A-G])([#b]?)(\d)/.exec(tok);
    if (!m) continue;
    const midi = 12 * (+m[3] + 1) + NAMES[m[1]] + (m[2] === '#' ? 1 : m[2] === 'b' ? -1 : 0);
    out.push(440 * 2 ** ((midi - 69) / 12));
    if (out.length === n) break;
  }
  return out;
}
/* human.mjs decodes a push-pull edge pair as a half period: at VOL_LOW one pin toggles, so it hears an octave down. */
function heardHz(h, t0, n) {
  return h.tones.filter(([t]) => t >= t0).slice(0, n).map(([, hz]) => hz * 2);
}
function sameTune(h, t0, text) {
  const want = hzOf(text, 3), got = heardHz(h, t0, 3);
  assert.equal(got.length, 3, `three notes heard after ${t0} ms`);
  got.forEach((hz, i) => assert.ok(Math.abs(hz - want[i]) < want[i] * 0.03, `note ${i + 1}: ${hz} Hz, the tune's ${want[i].toFixed(0)}`));
}

test('on USB: the book at once, the first picture risen, with its tune', { skip }, () => {
  const h = board();
  assert.equal(settle(h), still('smile'));
  sameTune(h, 0, TUNES.smile);
  assert.deepEqual(h.sim.log.filter(([, m]) => !/^reset: /.test(m)), [], 'no diagnostics');
});

test('Right / Down: the next picture, Left / Up: the one before, round the ends; each with its tune', { skip }, () => {
  const h = board();
  settle(h);
  const steps = [['right', 1], ['right', 2], ['down', 3], ['down', 4], ['right', 0], ['left', 4], ['up', 3], ['left', 2], ['up', 1], ['up', 0], ['left', 4]];
  for (const [b, want] of steps) {
    const t = h.t;
    h.tap(b, 90);
    assert.equal(settle(h, 5000), still(BOOK[want]), `${b}: ${BOOK[want]}`);
    sameTune(h, t, TUNES[BOOK[want]]);
  }
});

test('a slide comes from the side pressed: Right from the right, Down from below', { skip }, () => {
  const h = board();
  settle(h);
  const from = (b) => {
    const t = h.t;
    h.tap(b, 60);
    h.run(40);
    const mid = h.frames.filter(([ft]) => ft > t && ft < t + 80).map(([, s]) => s);
    settle(h, 5000);
    return mid;
  };
  const lit = (s, pred) => [...s].some((v, i) => v !== '0' && pred(i % 12, Math.floor(i / 12)));
  const r = from('right');
  assert.ok(r.length && lit(r[0], (x) => x >= 9), 'Right: the new picture enters at the right edge');
  const d = from('down');
  assert.ok(d.length && lit(d[0], (x, y) => y >= 9), 'Down: it enters at the bottom');
});

test('A makes the picture come alive and never changes it; any press cuts a show short', { skip }, () => {
  const h = board();
  settle(h);
  h.tap('right', 90);
  settle(h, 5000);  // the heart
  for (let i = 0; i < 3; i++) {
    const t = h.t, before = h.frames.length;
    h.tap('a', 90);
    h.run(600);
    assert.ok(h.frames.length > before, 'A: it moves');
    assert.equal(settle(h, 5000), still('heart'), 'A: still the heart');
    sameTune(h, t, TUNES.heart);
  }
  h.tap('a', 90);
  h.run(150);
  const t = h.t;
  h.tap('right', 90);  // in the middle of the heart's show
  h.run(300);
  assert.ok(h.frames.some(([ft, s]) => ft > t && ft < t + 300 && s === still('star')), 'the star at once');
});

/* B's speaker (show.cpp SPEAKER): with an X, the sound off; with waves, on */
const SPEAKER_OFF = rowsLights(['............', '....#.......', '...##.......', '..###.......', '#####.#...#.', '#####..#.#..',
  '#####...#...', '#####..#.#..', '..###.#...#.', '...##.......', '....#.......', '............']);
const SPEAKER_ON = rowsLights(['............', '....#.......', '...##...#...', '..###....#..', '#####.#...#.', '#####..#..#.',
  '#####..#..#.', '#####.#...#.', '..###....#..', '...##...#...', '....#.......', '............']);

test('B turns the sound off and back on, a speaker shows which, the picture stays; saved at once', { skip }, () => {
  const h = board({ computer: true });
  settle(h);  // the smile
  let t = h.t;
  h.tap('b', 90);
  h.run(200);
  assert.equal(now(h), SPEAKER_OFF, 'B: the speaker with an X');
  const again = board({ computer: true, saves: h.sim.dataFlash() });  // another board with this one's save area, 0.2 s after B
  again.run(1500);
  assert.equal(ask(again, 'ITEM 11').slice(0, 11), 'ok 01000000', 'written at once: the sound off');
  assert.equal(settle(h, 2000), still('smile'), 'then the smile again');
  assert.equal(h.tones.filter(([ft]) => ft > t).length, 0, 'turning it off is silent');
  t = h.t;
  h.tap('a', 90);
  h.run(600);
  assert.notEqual(now(h), still('smile'), 'A still makes it move');
  settle(h, 5000);
  assert.equal(h.tones.filter(([ft]) => ft > t).length, 0, 'with no sound');

  assert.equal(ask(h, 'ITEM 11').slice(0, 11), 'ok 01000000', 'the page finds the sound off');
  assert.equal(ask(h, 'BYE'), 'ok\n');
  settle(h);
  t = h.t;
  h.tap('b', 90);
  h.run(200);
  assert.equal(now(h), SPEAKER_ON, 'B again: the speaker with waves');
  assert.equal(settle(h, 2000), still('smile'));
  const chirp = hzOf(SOUND_ON_TUNE, 2), heard = heardHz(h, t, 3);
  assert.equal(heard.length, 2, 'the chirp\'s two notes, nothing after');
  heard.forEach((hz, i) => assert.ok(Math.abs(hz - chirp[i]) < chirp[i] * 0.03, `chirp note ${i + 1}: ${hz} Hz`));
  t = h.t;
  h.tap('a', 90);
  settle(h, 5000);
  sameTune(h, t, TUNES.smile);
  assert.equal(ask(h, 'ITEM 11').slice(0, 11), 'ok 01000100', 'low again, as it was');
  assert.equal(ask(h, 'BYE'), 'ok\n');
});

test('the link: INFO says fw=pictures, GAMES lists none, the stock\'s items are refused', { skip }, () => {
  const h = board({ computer: true });
  h.run(1500);
  assert.match(ask(h, 'INFO'), new RegExp(`^ok fw=pictures proto=3 ver=${VERSION_RE} family=[0-9A-F]{8} uid=[0-9a-f]{16} image=[0-9A-F]{8} boot=[0-9A-F]{8} saves=16384 items=16 item_max=116 pics=1 clock=0\\n$`));
  assert.equal(ask(h, 'GAMES'), 'ok n=0\n');
  assert.equal(ask(h, `ITEM 0 ${'00'.repeat(72)}`), 'err argument\n', 'DRAW\'s pictures are the stock firmware\'s');
  assert.equal(ask(h, `ITEM 8 ${hex(new TextEncoder().encode('HI'))}`), 'err argument\n', 'BADGE\'s text too');
  assert.equal(ask(h, `ITEM 12 ${'00'.repeat(17)}`), 'err argument\n', 'a drawing is 18 bytes');
  assert.equal(ask(h, `ITEM 13 ${'00'.repeat(18 * 6)}`), 'ok\n', 'six to an item');
  assert.match(ask(h, `ITEM 13 ${'00'.repeat(18 * 7)}`), /^err (argument|length)\n$/, 'not seven');
  const bad = settings(); bad[0] = 2;
  assert.equal(ask(h, `ITEM 11 ${hex(bad)}`), 'err argument\n', 'a settings format it doesn\'t know');
  const loud = settings(); loud[2] = 3;
  assert.equal(ask(h, `ITEM 11 ${hex(loud)}`), 'err argument\n', 'a volume past HIGH');
  assert.equal(ask(h, 'ITEM 12'), 'ok\n', 'no drawings yet');
  assert.equal(ask(h, 'BYE'), 'ok\n');
});

test('drawings sent over the link: after BYE the book shows the page\'s drawing, the newest first, then the built-ins', { skip }, () => {
  const h = board({ computer: true });
  h.run(1500);
  assert.equal(ask(h, `ITEM 12 ${hex(pack(DRAW_X))}${hex(pack(DRAW_BOX))}`), 'ok\n');
  assert.equal(ask(h, `ITEM 11 ${hex(settings({ selected: 0, choice: ['smile', 'cake'] }))}`), 'ok\n');
  assert.equal(ask(h, `ITEM 12`), `ok ${hex(pack(DRAW_X))}${hex(pack(DRAW_BOX))}`.toUpperCase().replace('OK', 'ok') + '\n');
  assert.equal(ask(h, 'BYE'), 'ok\n');
  assert.equal(settle(h), rowsLights(DRAW_X), 'the page\'s drawing');
  const want = [rowsLights(DRAW_BOX), still('smile'), still('cake'), rowsLights(DRAW_X)];
  for (const w of want) {
    h.tap('right', 90);
    assert.equal(settle(h, 5000), w);
  }
  /* A drawing's tricks go round: each with its own tune (art/tunes.mjs FX_TUNES, in pictures.mjs's FX order). */
  const order = ['hop', 'jelly', 'sparkle', 'wave', 'flip', 'beat', 'burst', 'spin'];
  h.tap('right', 90);
  settle(h, 3000);  // the box (the tricks go on from where the last drawing left them)
  const firsts = [];
  for (let i = 0; i < 8; i++) {
    const t = h.t;
    h.tap('a', 90);
    assert.equal(settle(h, 4000), rowsLights(DRAW_BOX), `trick ${i + 1}: the box again`);
    firsts.push(heardHz(h, t, 3));
  }
  const k = order.findIndex((fx) => hzOf(FX_TUNES[fx], 3).every((hz, j) => Math.abs(firsts[0][j] - hz) < hz * 0.03));
  assert.ok(k >= 0, 'the first press played a trick\'s tune');
  firsts.forEach((got, i) => {
    const fx = order[(k + i) % order.length];
    hzOf(FX_TUNES[fx], 3).forEach((hz, j) => assert.ok(Math.abs(got[j] - hz) < hz * 0.03, `press ${i + 1}: ${fx}'s tune`));
  });
});

test('ITEM <id> - empties a drawings item: the book has the drawings left', { skip }, () => {
  const h = board({ computer: true });
  h.run(1500);
  assert.equal(ask(h, `ITEM 12 ${hex(pack(DRAW_X))}`), 'ok\n');
  assert.equal(ask(h, `ITEM 13 ${hex(pack(DRAW_BOX))}`), 'ok\n');
  assert.equal(ask(h, 'ITEM 13 -'), 'ok\n');
  assert.equal(ask(h, 'ITEM 13'), 'ok\n', 'empty again');
  assert.equal(ask(h, 'ITEM 11 -'), 'err argument\n', 'the settings are never empty');
  assert.equal(ask(h, 'ITEM 12 - 00'), 'err argument\n', 'nothing after the -');
  assert.equal(ask(h, `ITEM 11 ${hex(settings({ choice: ['smile'] }))}`), 'ok\n');
  assert.equal(ask(h, 'BYE'), 'ok\n');
  assert.equal(settle(h), rowsLights(DRAW_X));
  h.tap('right', 90);
  assert.equal(settle(h, 5000), still('smile'), 'the box is gone: the cross, then the built-in');
  h.tap('right', 90);
  assert.equal(settle(h, 5000), rowsLights(DRAW_X), 'round to the cross');
});

test('on the cell: asleep until Left + A; 30 s untouched it sleeps, the place kept, and wakes to it', { skip }, () => {
  const h = board({ usb: false });
  h.run(1500);
  assert.equal(now(h), '0'.repeat(144), 'a cell going in: dark, asleep');
  h.tap(['left', 'a'], 400);
  assert.equal(settle(h, 5000), still('smile'));
  h.tap('right', 90);
  h.run(300);
  h.tap('right', 90);
  assert.equal(settle(h, 5000), still('star'));
  const quiet = h.t;
  h.run(31000);
  assert.equal(now(h), '0'.repeat(144), 'asleep after 30 s untouched');
  const tunes = h.tones.filter(([t]) => t > quiet + 20000);
  assert.ok(tunes.length >= 3, 'the sleep tune');
  const df = h.sim.dataFlash();
  const page = ITEM_PAGE(11) * 256;
  assert.ok(df.subarray(page, page + 512).some((v, i) => i % 128 === 8 && v === 1), 'ITEM 11 written');
  h.run(5000);
  assert.equal(now(h), '0'.repeat(144), 'still asleep');
  h.tap(['left', 'a'], 400);
  assert.equal(settle(h, 5000), still('star'), 'woken back to the star');
});

test('the place shown outlives a restart (the settings on the cell)', { skip }, () => {
  const h = board({ usb: false });
  h.run(500);
  h.tap(['left', 'a'], 400);
  settle(h, 4000);
  h.tap('left', 90);
  settle(h, 4000);  // the car
  h.run(31000);
  const df = h.sim.dataFlash();
  const h2 = board({ usb: true, saves: df });
  assert.equal(settle(h2), still('car'));
});

/* A drop, as tools/pictures_drop.py writes it. */
function drop({ id = 0x1234abcd, draws = [DRAW_BOX], volume = 2, choice = null } = {}) {
  const b = new Uint8Array(512);
  const v = new DataView(b.buffer);
  v.setUint32(0, 0x4450434B, true);
  b[4] = 1; b[5] = draws.length; b[6] = volume; b[7] = choice ? 1 : 0;
  v.setUint32(8, id, true);
  if (choice) b.set(settings({ choice }).subarray(4, 36), 12);
  draws.forEach((d, i) => b.set(pack(d), 44 + 18 * i));
  let s = 2166136261;
  for (let i = 0; i < 508; i++) s = Math.imul(s ^ b[i], 16777619) >>> 0;
  v.setUint32(508, s, true);
  return b;
}

test('a drop in the flash (the .uf2 for the drive) becomes the book once', { skip }, () => {
  const h = board({ drop: drop({ choice: ['bee'] }) });
  assert.equal(settle(h), rowsLights(DRAW_BOX), 'its drawing first');
  h.tap('right', 90);
  assert.equal(settle(h, 5000), still('bee'), 'then its choice');
  h.tap('right', 90);
  assert.equal(settle(h, 5000), rowsLights(DRAW_BOX), 'and nothing else');

  /* The page then sends another drawing over the link: a restart keeps it (the drop was taken). */
  h.chip.usbHost.connect();
  h.chip.usbHost.open();
  h.run(1000);
  assert.equal(ask(h, `ITEM 12 ${hex(pack(DRAW_X))}`), 'ok\n');
  ask(h, 'BYE');
  const h2 = board({ drop: drop({ choice: ['bee'] }), saves: h.sim.dataFlash() });
  assert.equal(settle(h2), rowsLights(DRAW_X), 'the link\'s drawing stands');
});

test('a spoilt drop is ignored', { skip }, () => {
  const d = drop();
  d[100] ^= 1;  // a bit off: the sum doesn't hold
  const h = board({ drop: d });
  assert.equal(settle(h), still('smile'));
});

/* A drop's bytes changed, its sum made right again: what a hand-made .uf2 could hold. */
function resum(b, change) {
  change(b, new DataView(b.buffer));
  let s = 2166136261;
  for (let i = 0; i < 508; i++) s = Math.imul(s ^ b[i], 16777619) >>> 0;
  new DataView(b.buffer).setUint32(508, s, true);
  return b;
}
const quiet = (h) => h.sim.log.filter(([, m]) => !/^reset: /.test(m));

test('hostile drops with a right sum are refused: 25 drawings, a volume past HIGH, another format, id 0 (K6)', { skip }, () => {
  for (const [what, change] of [
    ['25 drawings', (b) => { b[5] = 25; }],
    ['255 drawings', (b) => { b[5] = 255; }],
    ['volume 3', (b) => { b[6] = 3; }],
    ['format 2', (b) => { b[4] = 2; }],
    ['id 0', (b, v) => { v.setUint32(8, 0, true); }],
  ]) {
    const h = board({ drop: resum(drop(), change) });
    assert.equal(settle(h), still('smile'), `${what}: the fresh board's book`);
    assert.deepEqual(quiet(h), [], `${what}: no diagnostics`);
  }
  /* the most a drop holds: 24 drawings and every choice bit, uids past the library's too */
  const full = resum(drop({ draws: Array.from({ length: 24 }, (_, i) => grid((x, y) => y * 12 + x === i)) }), (b) => { b[7] = 1; b.fill(0xff, 12, 44); });
  const h = board({ drop: full });
  assert.equal(settle(h), rowsLights(grid((x, y) => y * 12 + x === 0)), 'the first of its 24 drawings');
  h.tap('left', 90);
  assert.equal(settle(h, 5000), still(PICTURES.at(-1).id), 'round the end: the last of the 68 built-ins');
  assert.deepEqual(quiet(h), [], 'no diagnostics');
});

test('odd settings over the link: a place past the end and every choice bit; items outside 11..15 refused (K6)', { skip }, () => {
  const h = board({ computer: true });
  h.run(1000);
  const odd = settings({ selected: 255, choice: [] });
  odd.fill(0xff, 4, 36);
  assert.equal(ask(h, `ITEM 11 ${hex(odd)}`), 'ok\n', 'the page may choose every built-in');
  for (const id of ['16', '63', '64', '255', '4294967295', '99999999999', '-1', '0x0B']) {
    assert.equal(ask(h, `ITEM ${id} ${hex(pack(DRAW_X))}`), 'err argument\n', `ITEM ${id}`);
  }
  assert.equal(ask(h, `ITEM 11 ${hex(odd)}00`), 'err argument\n', 'a byte too many');
  ask(h, 'BYE');
  assert.equal(settle(h), still('smile'), 'the place past the end: the first picture');
  h.tap('left', 90);
  assert.equal(settle(h, 5000), still(PICTURES.at(-1).id), 'round the end: the last built-in');
  assert.deepEqual(quiet(h), [], 'no diagnostics');
});

test('the stock firmware\'s saves stay as they were: only the Pictures items\' pages are written', { skip }, () => {
  const pages = 112;  // a stock board's save area (KC_API: hw.h FLASH_PAGES)
  const saves = new Uint8Array(pages * 256);
  for (let i = 0; i < saves.length; i++) saves[i] = (i * 7 + 3) & 0xff;
  const h = board({ usb: false, saves, drop: drop() });
  h.run(500);
  h.tap(['left', 'a'], 400);
  settle(h, 4000);
  h.tap('right', 90);
  h.run(32000);  // asleep: the place written
  const df = h.sim.dataFlash();
  const mine = new Set();
  for (let id = 11; id <= 15; id++) mine.add(ITEM_PAGE(id)).add(ITEM_PAGE(id) + 1);
  for (let p = 0; p < pages; p++) {
    if (mine.has(p)) continue;
    for (let i = p * 256; i < p * 256 + 256; i++) assert.equal(df[i], saves[i], `page ${p} untouched`);
  }
  assert.ok([...mine].some((p) => df.subarray(p * 256, p * 256 + 256).some((v, k) => v !== saves[p * 256 + k])), 'its own pages written');
});

/* The whole way a grown-up with no Web Serial takes: a stock board, Down + USB, the drawing board's .uf2 (the
   Pictures firmware and a drop: tools/pictures_drop.py) copied onto the drive; the board starts into the drawing. */
const STOCK_FULL = fw('kcusb.bin'), PIC_UF2 = fw('pictures', 'kcusb.uf2');
const driveSkip = skip || (existsSync(STOCK_FULL) && existsSync(PIC_UF2) ? false : 'make and make PICTURES=1 in firmware/ first');
test('the drive takes the Pictures .uf2 with drawings inside, and the board starts into them', { skip: driveSkip }, () => {
  const dir = mkdtempSync(join(tmpdir(), 'kc-pictures-'));
  const box = join(dir, 'box.txt'), out = join(dir, 'pictures.uf2');
  writeFileSync(box, DRAW_BOX.join('\n') + '\n');
  execFileSync('python3', [join(FW_TOOLS, 'pictures_drop.py'), PIC_UF2, out, '--draw', box, '--choice', 'cake', '--id', '5eed']);
  const uf2 = new Uint8Array(readFileSync(out));
  rmSync(dir, { recursive: true });

  const sim = new Simulator(BOARD);
  sim.board.setUsb(true);
  sim.press('down', true);
  sim.load(new Uint8Array(readFileSync(STOCK_FULL)), 'kcusb.bin');
  const h = sim.chip.usbHost;
  h.connect();
  sim.run(300);
  sim.press('down', false);
  for (let i = 0; i < 100 && h.state !== 'configured' && !h.errors.length; i++) sim.run(10);
  assert.equal(h.kind, 'drive');
  const blocks = uf2.length / 512;
  for (let b = 0; b < blocks; b += 32) {
    const n = Math.min(32, blocks - b), lba = 1000 + b;
    const c = h.scsi([0x2a, 0, lba >>> 24, (lba >> 16) & 255, (lba >> 8) & 255, lba & 255, 0, n >> 8, n & 255, 0],
      { out: uf2.subarray(512 * b, 512 * (b + n)) });
    for (let i = 0; i < 2000 && !c.done && !h.errors.length; i++) sim.run(2);
    assert.equal(c.status, 0, `WRITE at ${lba}`);
  }
  for (let i = 0; i < 300 && !sim.log.some(([, m]) => /software reset/.test(m)); i++) sim.run(10);
  assert.ok(sim.log.some(([, m]) => /software reset/.test(m)), 'the drive restarts once the file is in');
  sim.chip.symbols = loadFirmware(readFileSync(ELF), 'kcusb.elf').symbols;
  sim.run(6000);
  const fb = sim.framebuffer(), lights = [];
  for (let y = 0; y < 12; y++) for (let x = 0; x < 12; x++) lights.push(fb[x * 12 + y] ? '4' : '0');
  assert.equal(lights.join(''), rowsLights(DRAW_BOX), 'the drawing, on USB at once');
});

/* The page's way: a stock board over the link, UPDATE with the Pictures image (the drawing board does it after
   asking a grown-up), the drawings sent, then the stock image back the same way (KC Studio's Firmware tab): the
   drawings are still in the saves for the next time Pictures goes on. */
function imageOf(path, whole) {
  const d = readFileSync(path);
  const pages = new Map();
  for (let o = 0; o + 512 <= d.length; o += 512) if (whole || d.readUInt32LE(o + 12) < 0x20000) pages.set(d.readUInt32LE(o + 12), d.subarray(o + 32, o + 288));
  const bytes = new Uint8Array(Math.max(...pages.keys()) + 256 - 0x4000);
  for (const [a, p] of pages) bytes.set(p, a - 0x4000);
  const hd = Buffer.from(bytes.buffer, 0x100, 32);
  return { bytes, family: hd.readUInt32LE(4), length: whole ? bytes.length : hd.readUInt32LE(12), sum: hd.readUInt32LE(16) };
}
function update(h, img) {
  const u = h.chip.usbHost, X = (v) => v.toString(16).toUpperCase();
  assert.equal(ask(h, `UPDATE ${X(img.length)} ${X(img.sum)} ${X(img.family)}`), 'ok\n');
  u.write(img.bytes);
  let got = '';
  for (let t = 0; t < 20000 && !got.includes('\n') && u.state === 'configured'; t += 10) { h.run(10); got += u.take(); }
  assert.equal(got, 'ok\n', 'written');
  for (let t = 0; t < 1000 && u.state === 'configured'; t += 10) h.run(10);
  for (let t = 0; t < 4000 && !(u.state === 'configured' && u.strings[2] === 'KC-USB'); t += 50) h.run(50);
  u.open();
  h.run(200);
}
const STOCK_ELF = fw('kcusb.elf'), STOCK_UF2 = fw('kcusb.uf2');
const updSkip = skip || ([STOCK_ELF, STOCK_UF2, PIC_UF2].every(existsSync) ? false : 'make and make PICTURES=1 in firmware/ first');
test('over the link: stock -> Pictures (UPDATE) -> drawings -> stock again, the drawings kept in the saves', { skip: updSkip }, () => {
  const h = new Human({ elf: STOCK_ELF, usb: true });
  h.chip.usbHost.connect();
  h.chip.usbHost.open();
  h.run(1500);
  assert.match(ask(h, 'INFO'), /^ok fw=kcusb /);
  update(h, imageOf(PIC_UF2, false));
  assert.match(ask(h, 'INFO'), /^ok fw=pictures .* pics=1 /, 'Pictures on');
  assert.equal(ask(h, `ITEM 12 ${hex(pack(DRAW_X))}`), 'ok\n');
  assert.equal(ask(h, `ITEM 11 ${hex(settings())}`), 'ok\n');
  assert.equal(ask(h, 'BYE'), 'ok\n');
  h.chip.symbols = loadFirmware(readFileSync(ELF), 'kcusb.elf').symbols;
  h.run(4000);
  const fb = h.sim.framebuffer(), lights = [];
  for (let y = 0; y < 12; y++) for (let x = 0; x < 12; x++) lights.push(fb[x * 12 + y] ? '4' : '0');
  assert.equal(lights.join(''), rowsLights(DRAW_X), 'the drawing shown');
  update(h, imageOf(STOCK_UF2, true));
  assert.match(ask(h, 'INFO'), /^ok fw=kcusb /, 'the games back');
  assert.equal(ask(h, 'ITEM 12'), `ok ${hex(pack(DRAW_X)).toUpperCase()}\n`, 'the drawing still in the saves');
});

test('every pixel of every built-in: the firmware\'s frames bit for bit as the art, every still lit as drawn (tools/pictures_pixels.mjs)', { skip }, () => {
  const out = execFileSync('node', [join(dirname(fileURLToPath(import.meta.url)), '..', 'tools', 'pictures_pixels.mjs')], { encoding: 'utf8', env: process.env });
  assert.match(out, /^1\. the firmware's data: \d+ frames of \d+ pictures, every bit as the art$/m);
  assert.match(out, /^2\. the board: \d+ stills as the KC-USB lights them, every LED as the art$/m);
});

/* ---- text cards (pictures.h, marquee.h): a message among the drawings, scrolling round and round, non-stop ---- */

/* the font as src/font_data.h has it, and the marquee as marquee.h describes it */
const FONT = (() => {
  const t = readFileSync(join(FW_TOOLS, '..', 'src', 'font_data.h'), 'utf8'), g = {};
  for (const m of t.matchAll(/static const unsigned char (c_\w+)\[\] PROGMEM\s*=\s*\{([^}]*)\}/g)) g[m[1]] = m[2].split(',').map(Number).slice(1);
  return t.match(/char_table\[\] PROGMEM = \{([^}]*)\}/)[1].split(',').map((x) => x.trim()).filter(Boolean).map((n) => g[n]);
})();
function marquee(text) {
  const cols = [];
  for (const ch of text) {
    const gl = FONT[ch.charCodeAt(0) - 0x20];
    if (!gl) continue;
    if (cols.length) cols.push(0);
    cols.push(...gl);
  }
  const W = cols.length, home = W <= 12 ? (12 - W) >> 1 : 1, per = Math.max(12, W + 6);
  const frame = (p) => {
    const lit = new Array(144).fill('0');
    for (let x = 0; x < 12; x++) {
      const c = (((x - home + p) % per) + per) % per;
      if (c < W) for (let b = 0; b < 7; b++) if ((cols[c] >> b) & 1) lit[(2 + b) * 12 + x] = '4';
    }
    return lit.join('');
  };
  return { W, per, frames: Array.from({ length: per }, (_, p) => frame(p)) };
}
/* a card's record: its characters (0x7F a heart), zeros after them */
const card = (text) => { const b = new Uint8Array(18); [...text].forEach((c, i) => { b[i] = c.charCodeAt(0); }); return b; };
const HEART = '\x7f';
const MSG = `Ciao MAMMA ${HEART}`;
/* the pictures shown from t on, and the offsets they are at (repeated letters, like MAMMA's, fit two offsets) */
function scroll(h, m, t0) {
  const shown = h.frames.filter(([t]) => t >= t0);
  const fits = shown.map(([, f]) => m.frames.flatMap((g, p) => (g === f ? [p] : [])));
  return { shown, fits };
}
/* the path through them that only ever moves on by one column: -> its offsets, or null */
function path(fits, per) {
  const out = [];
  for (const c of fits) {
    const prev = out.at(-1);
    const p = prev === undefined ? c[0] : c.find((q) => q === (prev + 1) % per);
    if (p === undefined) return null;
    out.push(p);
  }
  return out;
}

test('a text card over the link: it scrolls round and round, non-stop, a column every 70 ms, to the wave\'s tune', { skip }, () => {
  const h = board({ computer: true });
  h.run(1500);
  const item = new Uint8Array([...card(MSG), ...pack(DRAW_X), 0b01]);
  assert.equal(ask(h, `ITEM 12 ${hex(item)}`), 'ok\n');
  assert.equal(ask(h, `ITEM 12`), `ok ${hex(item).toUpperCase()}\n`, 'kept as sent, the mask byte too');
  assert.equal(ask(h, `ITEM 11 ${hex(settings({ selected: 0, choice: ['smile'] }))}`), 'ok\n');
  const t0 = h.t;
  assert.equal(ask(h, 'BYE'), 'ok\n');
  h.run(6000);
  sameTune(h, t0, FX_TUNES.wave);
  const m = marquee(MSG);
  assert.ok(m.W > 12, `${m.W} columns: it has to scroll`);
  const { shown, fits } = scroll(h, m, t0 + 400);
  assert.ok(fits.every((c) => c.length), 'every picture is a frame of the message');
  const p = path(fits, m.per);
  assert.ok(p, 'one column at a time, to the left');
  assert.ok(new Set(p).size === m.per, `round the whole lap and on (${p.length} steps)`);
  const gaps = shown.slice(1).map(([t], i) => t - shown[i][0]);
  /* one scan frame (10 ms) either way: a step close to a frame's start shows in the next one, now and then */
  assert.ok(gaps.every((g) => g > 59.9 && g < 80.1), `a column every 70 ms, never a pause: ${Math.min(...gaps)}..${Math.max(...gaps)} ms`);

  h.tap('right', 90);
  assert.equal(settle(h, 5000), rowsLights(DRAW_X), 'Right: the drawing after it stands still');
  h.tap('left', 90);
  h.run(3000);
  assert.ok(path(scroll(h, m, h.t - 2500).fits, m.per), 'Left: back on the card, scrolling again');

  /* B: the speaker, then the words go on (no tune) */
  h.tap('b', 90);
  h.run(400);
  assert.ok(!m.frames.includes(now(h)), 'the speaker shows');
  const t1 = h.t;
  h.run(2000);
  const after = scroll(h, m, t1 + 500);
  assert.ok(after.shown.length > 15 && path(after.fits, m.per), 'then the card scrolls on');
  h.tap('b', 90);  // the sound back on

  /* A: from the start again, to the wave's tune */
  const t2 = h.t;
  h.tap('a', 90);
  h.run(2500);
  sameTune(h, t2, FX_TUNES.wave);
  const again = scroll(h, m, t2);
  const first = again.fits.findIndex((c) => c.includes(0));
  assert.ok(first >= 0 && path(again.fits.slice(first), m.per)?.[0] === 0, 'A: from its home frame, then on');
});

test('a short card stands centred at home, and goes round the screen too; the drop carries cards', { skip }, () => {
  const d = resum(drop({ draws: [DRAW_BOX, DRAW_BOX] }), (b) => { b.set(card(`${HEART}`), 44); b[476] = 0b01; });
  const h = board({ drop: d, usb: true });
  h.run(3000);
  const m = marquee(HEART);
  assert.equal(m.per, 12);
  const { fits } = scroll(h, m, 1000);
  assert.ok(fits.length > 20 && path(fits, 12), 'the heart goes round');
  assert.ok(h.frames.some(([, f]) => f === m.frames[0]), 'from its home frame: centred');
  h.tap('right', 90);
  assert.equal(settle(h, 5000), rowsLights(DRAW_BOX), 'the drop\'s drawing after it');
});

test('odd text cards over the link are refused, the drawings item as it was (K6)', { skip }, () => {
  const h = board({ computer: true });
  h.run(1000);
  const good = new Uint8Array([...card('HI'), 0b1]);
  assert.equal(ask(h, `ITEM 12 ${hex(good)}`), 'ok\n');
  const bad = [
    ['a mask bit past the records', new Uint8Array([...card('HI'), 0b10])],
    ['a mask of 0 with its byte', new Uint8Array([...pack(DRAW_X), 0])],
    ['two bytes after the records', new Uint8Array([...card('HI'), 1, 1])],
    ['a mask with no record', new Uint8Array([1])],
    ['a card starting with a space', new Uint8Array([...card(' HI'), 1])],
    ['an empty card', new Uint8Array([...card(''), 1])],
    ['a control character', new Uint8Array([...card('H\x07I'), 1])],
    ['a letter after its end', (() => { const c = card('HI'); c[5] = 0x41; return new Uint8Array([...c, 1]); })()],
    ['a byte past 0x7F', new Uint8Array([...card('H\x80'), 1])],
  ];
  for (const [what, b] of bad) assert.equal(ask(h, `ITEM 12 ${hex(b)}`), 'err argument\n', what);
  const seven = new Uint8Array([...Array.from({ length: 6 }, () => [...card('A')]).flat(), 0x7f]);
  assert.equal(ask(h, `ITEM 12 ${hex(seven)}`), 'err argument\n', 'a mask bit past six records');
  assert.match(ask(h, `ITEM 12 ${hex(new Uint8Array([...seven.subarray(0, 108), ...card('A'), 1]))}`), /^err /, 'seven records');
  assert.equal(ask(h, 'ITEM 12'), `ok ${hex(good).toUpperCase()}\n`, 'the good one stands');
  /* 18 letters: a whole record, no zero after it */
  const full = new Uint8Array([...card('ABCDEFGHIJKLMNOPQR'), 1]);
  assert.equal(ask(h, `ITEM 13 ${hex(full)}`), 'ok\n', 'eighteen letters fill a record');
  assert.equal(ask(h, `ITEM 11 ${hex(settings({ selected: 1, choice: ['smile'] }))}`), 'ok\n');
  ask(h, 'BYE');
  h.run(3000);
  const m = marquee('ABCDEFGHIJKLMNOPQR');
  assert.ok(path(scroll(h, m, 1500).fits, m.per), 'the 18-letter card scrolls');
  assert.deepEqual(quiet(h), [], 'no diagnostics');
});

/* ---- the text cards' hostile inputs ---- */

/* pictures.cpp's rule for a drawings item, as a model: n * 18 bytes, or n * 18 + 1 with a cards mask (no bit past the
   records, each marked record a card: the first byte 0x21..0x7F, then 0x20..0x7F, then only zeros) */
const cardOkModel = (r) => {
  if (!(r[0] > 0x20 && r[0] <= 0x7f)) return false;
  let i = 1;
  while (i < 18 && r[i] >= 0x20 && r[i] <= 0x7f) i++;
  while (i < 18 && r[i] === 0) i++;
  return i === 18;
};
function itemOkModel(b) {
  const n = b.length, records = Math.floor(n / 18);
  if (records > 6) return false;
  if (n % 18 === 0) return true;
  if (n % 18 !== 1 || !records) return false;
  const mask = b[n - 1];
  if (!mask || mask >> records) return false;
  for (let k = 0; k < records; k++) if (mask & (1 << k) && !cardOkModel(b.subarray(k * 18, k * 18 + 18))) return false;
  return true;
}
/* a seeded generator, so a failure replays */
function rng(seed) {
  let s = seed >>> 0;
  return (n) => { s = (Math.imul(s, 1664525) + 1013904223) >>> 0; return s % n; };
}
/* a record that is nearly a card: printable letters, zeros after, then perhaps one byte spoilt */
function nearCard(r) {
  const b = card(Array.from({ length: 1 + r(18) }, () => String.fromCharCode(0x21 + r(95))).join(''));
  if (r(2)) b[r(18)] = r(256);
  return b;
}
function hostileItem(r) {
  const records = r(8);  // up to 7: one past what an item holds
  const parts = [];
  for (let k = 0; k < records; k++) parts.push(...(r(3) ? nearCard(r) : Array.from({ length: 18 }, () => r(256))));
  const tail = [[], [r(256)], [1 << r(8)], [(1 << Math.min(records, 7)) - 1], [r(256), r(256)]][r(5)];
  return new Uint8Array([...parts, ...tail]).subarray(0, 116);
}

test('hostile drawings items over the link: each answered as the rule says, the board keeps working (K14)', { skip, timeout: 600000 }, () => {
  const h = board({ computer: true });
  h.run(1000);
  const r = rng(0xC0FFEE);
  let ok = 0, refused = 0;
  for (let i = 0; i < 300; i++) {
    const b = hostileItem(r);
    if (!b.length) continue;  // no bytes: a read, not a write (the empty item is `ITEM <id> -`, tested above)
    const want = itemOkModel(b) ? 'ok\n' : 'err argument\n';
    assert.equal(ask(h, `ITEM ${12 + r(4)} ${hex(b)}`), want, `case ${i}: ${hex(b)}`);
    want === 'ok\n' ? ok++ : refused++;
  }
  assert.ok(ok > 50 && refused > 50, `both kinds tried: ${ok} taken, ${refused} refused`);
  assert.equal(ask(h, 'BYE'), 'ok\n');
  h.run(3000);
  for (let i = 0; i < 26; i++) h.tap('right', 90);  // round the whole book, whatever it holds now
  const t = h.t;
  h.run(2000);
  assert.ok(h.frames.some(([at]) => at >= t) || now(h) !== '0'.repeat(144), 'the board still shows its book');
  assert.deepEqual(h.sim.log, [], 'no diagnostics, no reset (a watchdog\'s would show)');
});

/* An item planted with a right CRC (save.cpp's ItemRec: magic, id, len, seq, data[116], crc): what the link's ERASE and
   WRITE (K8) or a game file could leave, never seen by itemOk. */
const crc32 = (b) => {
  let c = 0xffffffff;
  for (const v of b) { c ^= v; for (let k = 0; k < 8; k++) c = (c >>> 1) ^ (0xedb88320 & -(c & 1)); }
  return ~c >>> 0;
};
function planted(data) {
  const h = board({ computer: true });
  h.run(1000);
  const mark = new Uint8Array([...card('PLANTMEHEREXYZ'), 1]);
  assert.equal(ask(h, `ITEM 12 ${hex(mark)}`), 'ok\n');
  ask(h, 'BYE');
  h.run(500);
  const df = h.sim.dataFlash();
  const hay = Buffer.from(df), at = hay.indexOf(Buffer.from(mark.subarray(0, 18))) - 8;
  assert.ok(at >= 0 && df[at + 2] === 12, 'the item\'s record found');
  df[at + 3] = data.length;
  df.fill(0, at + 8, at + 124);
  df.set(data, at + 8);
  new DataView(df.buffer, df.byteOffset).setUint32(at + 124, crc32(df.subarray(at, at + 124)), true);
  return board({ usb: true, saves: df });
}

test('planted card items (a right CRC, never checked by the link) never upset Pictures (K14)', { skip, timeout: 600000 }, () => {
  const r = rng(7);
  const junk = () => Array.from({ length: 18 }, () => r(256));
  const cases = [
    ['six records of junk, all marked cards', new Uint8Array([...Array.from({ length: 6 }, junk).flat(), 0x3f])],
    ['every mask bit, one record', new Uint8Array([...junk(), 0xff])],
    ['empty cards (all zeros)', new Uint8Array([...new Array(108).fill(0), 0x3f])],
    ['the widest letters, 18 of them', new Uint8Array([...card('MWMWMWMWMWMWMWMWMW'), 1])],
    ['control characters and 0xFF', new Uint8Array([...[1, 2, 0x1f, 0xff, 0x80, 0x7f, 0x41, 0, 0x41, 0, 0, 0, 0, 0, 0, 0, 0, 0], 1])],
    ['a length no rule takes (115)', new Uint8Array(115).fill(0x41)],
  ];
  for (const [what, data] of cases) {
    const h = planted(data);
    h.run(2500);
    for (let i = 0; i < 8; i++) { h.tap('right', 90); h.run(300); }
    h.tap('a', 90);
    h.run(1500);
    const t = h.t;
    h.tap('right', 90);
    h.run(1000);
    assert.ok(h.frames.some(([at]) => at >= t), `${what}: the board still answers`);
    assert.deepEqual(h.sim.log, [], `${what}: no diagnostics, no reset`);
  }
});

test('random drops with a right sum: the cards the rule takes scroll, the rest are drawings, never a fault (K14)', { skip, timeout: 600000 }, () => {
  const r = rng(99);
  for (let i = 0; i < 10; i++) {
    const count = 1 + r(24);
    const recs = Array.from({ length: count }, () => (r(2) ? nearCard(r) : Uint8Array.from({ length: 18 }, () => r(256))));
    const texts = r(4294967296) >>> 0;
    const d = resum(drop({ id: 0x5000 + i, draws: [] }), (b, v) => {
      b[5] = count;
      recs.forEach((rec, k) => b.set(rec, 44 + 18 * k));
      v.setUint32(476, texts, true);
    });
    const h = board({ drop: d, usb: true });
    h.run(2500);
    const first = recs[0], isCard = (texts & 1) && cardOkModel(first);
    if (isCard) {
      const text = String.fromCharCode(...first.subarray(0, first.indexOf(0) < 0 ? 18 : first.indexOf(0)));
      const m = marquee(text);
      const { fits } = scroll(h, m, 1000);
      assert.ok(fits.length > 10 && path(fits, m.per), `drop ${i}: its first record, a card, scrolls`);
    } else {
      const rows = Array.from({ length: 12 }, (_, y) => Array.from({ length: 12 }, (_, x) => { const k = y * 12 + x; return first[k >> 3] & (1 << (k & 7)) ? '#' : '.'; }).join(''));
      assert.equal(settle(h, 5000), rowsLights(rows), `drop ${i}: its first record, a drawing`);
    }
    for (let k = 0; k < count + 2; k++) { h.tap('right', 90); h.run(250); }
    assert.deepEqual(h.sim.log, [], `drop ${i}: no diagnostics, no reset`);
  }
});
