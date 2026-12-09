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
  assert.match(ask(h, 'INFO'), /^ok fw=pictures proto=3 ver=1\.0 family=[0-9A-F]{8} uid=[0-9a-f]{16} image=[0-9A-F]{8} boot=[0-9A-F]{8} saves=16384 items=16 item_max=116 pics=1 clock=0\n$/);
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
