/*
 * pictures_pixels.mjs — every pixel of every built-in picture of the Pictures firmware, checked three ways.
 *
 *   node tools/pictures_pixels.mjs [--sheet out.html]      (a test in test/pictures-fw.test.mjs)
 *
 *   1. The firmware's data: every frame of every picture in firmware/pictures/pictures_data.cpp (FRAMES) decoded and
 *      compared with art/pictures.mjs, bit for bit (gen.mjs's packing: bit x = column x).
 *   2. The board: the KC-USB's Pictures image (make PICTURES=1) on the simulated board, every built-in chosen
 *      over the link, then flipped through with Right: each still as the LEDs show it, against the art.
 *   3. The art itself: a shape that is almost symmetric (left-right, or top-bottom) but for one to three pixels is
 *      listed with those pixels, for a look (a stray or missing pixel, as the car's). Not every such shape is wrong.
 *
 * --sheet: an HTML contact sheet of every frame, on white (lit red, unlit light grey), the art's
 * near-symmetry pixels ringed. One-shot: runs, prints, exits 1 if 1 or 2 found a difference.
 */
import { readFileSync, writeFileSync } from 'fs';
import { dirname, join } from 'path';
import { fileURLToPath } from 'url';
import { Human } from './human/human.mjs';
import { fw } from './fw.mjs';
import { PICTURES } from '../../firmware/pictures/art/pictures.mjs';

const here = dirname(fileURLToPath(import.meta.url));
const pics = join(here, '..', '..', 'firmware', 'pictures');
const uids = JSON.parse(readFileSync(join(pics, 'art', 'uids.json'), 'utf8'));
const args = process.argv.slice(2);
const sheetAt = args.includes('--sheet') ? args[args.indexOf('--sheet') + 1] : null;
let bad = 0;

/* 1. the firmware's data */
const src = readFileSync(join(pics, 'pictures_data.cpp'), 'utf8');
const body = src.slice(src.indexOf('FRAMES[NUM_FRAMES][12]'), src.indexOf('};', src.indexOf('FRAMES[NUM_FRAMES][12]')));
const data = [...body.matchAll(/\{([^{}]*)\}/g)].map((m) => m[1].split(',').map((v) => parseInt(v, 16)));
const art = PICTURES.flatMap((p) => p.frames.map((rows, i) => ({ id: p.id, i, rows })));
const bits = (rows) => rows.map((r) => [...r].reduce((w, c, x) => w | (c === '#' ? 1 << x : 0), 0));
if (data.length !== art.length) { console.log(`1. FAIL: ${data.length} frames in pictures_data.cpp, ${art.length} in the art`); bad++; }
let d1 = 0;
art.forEach((a, k) => {
  const want = bits(a.rows), got = data[k] ?? [];
  if (want.some((w, y) => w !== got[y])) { d1++; console.log(`1. FAIL ${a.id} frame ${a.i}: data ${got.map((v) => v.toString(16))} art ${want.map((v) => v.toString(16))}`); }
});
bad += d1;
console.log(`1. the firmware's data: ${art.length} frames of ${PICTURES.length} pictures, ${d1 ? `${d1} differ` : 'every bit as the art'}`);

/* 2. the board */
const h = new Human({ elf: fw('pictures', 'kcusb.elf'), usb: true, seed: 1 });
const u = h.chip.usbHost;
u.connect(); u.open();
h.run(1500);
const ask = (line) => { u.take(); u.write(line + '\n'); let got = ''; for (let t = 0; t < 3000 && !/^(ok|err)/m.test(got); t += 5) { h.run(5); got += u.take(); } return got.trim(); };
const set = new Uint8Array(40);
set[0] = 1; set[1] = 0; set[2] = 0;   // format 1, the first shown, sound off
for (const p of PICTURES) set[4 + (uids[p.id] >> 3)] |= 1 << (uids[p.id] & 7);
const hex = (b) => [...b].map((v) => v.toString(16).padStart(2, '0')).join('');
for (const id of [12, 13, 14, 15]) ask(`ITEM ${id} -`);   // no drawings: the book is the built-ins alone
const r1 = ask(`ITEM 11 ${hex(set)}`), r2 = ask('BYE');
if (r1 !== 'ok' || r2 !== 'ok') { console.log(`2. FAIL: the link said ${r1} / ${r2}`); process.exit(1); }
const lights = (rows) => rows.map((r) => [...r].map((c) => (c === '#' ? '1' : '0')).join('')).join('');
const shown = () => { h.run(6000); return h.frames.at(-1)[1].replace(/[^0]/g, '1'); };
let d2 = 0;
const grid = (s) => Array.from({ length: 12 }, (_, y) => s.slice(y * 12, y * 12 + 12).replace(/1/g, '#').replace(/0/g, '.'));
PICTURES.forEach((p, k) => {
  if (k) h.tap('right', 90);
  const got = shown(), want = lights(p.frames[0]);
  if (got !== want) {
    d2++;
    const g = grid(got), w = grid(want);
    console.log(`2. FAIL ${p.id}: the board shows (left) / the art (right)`);
    g.forEach((row, y) => console.log(`   ${row}   ${w[y]}${row !== w[y] ? '   <' : ''}`));
  }
});
bad += d2;
console.log(`2. the board: ${PICTURES.length} stills as the KC-USB lights them, ${d2 ? `${d2} differ` : 'every LED as the art'}`);

/* 3. the art: near-symmetric shapes */
const at = (rows, x, y) => rows[y]?.[x] === '#';
function asym(rows, flip) {
  const lit = [];
  for (let y = 0; y < 12; y++) for (let x = 0; x < 12; x++) if (at(rows, x, y)) lit.push([x, y]);
  if (lit.length < 8) return null;
  let best = null;
  /* the axes through the shape's own middle (its bounding box's centre, and half a pixel either side) */
  const c = flip === 'lr' ? lit.map(([x]) => x) : lit.map(([, y]) => y);
  const mid = Math.min(...c) + Math.max(...c);
  for (let a2 = mid - 1; a2 <= mid + 1; a2++) {
    const odd = [];
    for (let y = 0; y < 12; y++) for (let x = 0; x < 12; x++) {
      const [mx, my] = flip === 'lr' ? [a2 - x, y] : [x, a2 - y];
      const inside = mx >= 0 && mx < 12 && my >= 0 && my < 12;
      if (at(rows, x, y) && inside && !at(rows, mx, my)) odd.push([x, y, mx, my]);
    }
    if (!best || odd.length < best.odd.length) best = { a2, odd };
  }
  return best;
}
const notes = [];
for (const a of art) {
  for (const flip of ['lr', 'tb']) {
    const b = asym(a.rows, flip);
    if (b && b.odd.length >= 1 && b.odd.length <= 3) {
      notes.push({ ...a, flip, odd: b.odd });
      const axis = flip === 'lr' ? `column ${b.a2 / 2}` : `row ${b.a2 / 2}`;
      console.log(`3. ${a.id} frame ${a.i}: ${flip === 'lr' ? 'left-right' : 'top-bottom'} about ${axis} but for ${b.odd.map(([x, y, mx, my]) => `(${x},${y}) lit, (${mx},${my}) dark`).join('; ')}`);
    }
  }
}
console.log(`3. the art: ${notes.length} near-symmetric frames to look at`);

if (sheetAt) {
  const ring = new Map();
  for (const n of notes) for (const [x, y, mx, my] of n.odd) { ring.set(`${n.id}/${n.i}/${x},${y}`, 1); ring.set(`${n.id}/${n.i}/${mx},${my}`, 1); }
  const cell = (rows, id, i) => `<svg viewBox="0 0 12 12" width="96" height="96">${rows.flatMap((r, y) => [...r].map((c, x) =>
    `<circle cx="${x + 0.5}" cy="${y + 0.5}" r="0.36" fill="${c === '#' ? 'rgb(255,46,32)' : 'rgb(227,224,216)'}"${c === '#' ? ' filter="url(#g)"' : ''}${ring.has(`${id}/${i}/${x},${y}`) ? ' stroke="#1a6dff" stroke-width="0.12"' : ''}/>`)).join('')}</svg>`;
  const rowsHtml = PICTURES.map((p) => `<div class="p"><b>${p.id}</b>${p.frames.map((fr, i) => `<span>${cell(fr, p.id, i)}<i>${i}</i></span>`).join('')}</div>`).join('\n');
  writeFileSync(sheetAt, `<!doctype html><meta charset="utf-8"><title>Pictures: every frame</title>
<style>body{background:#fff;font:13px system-ui;margin:16px;color:#222}.p{display:flex;align-items:center;gap:10px;margin:6px 0;flex-wrap:wrap}
.p b{width:90px}span{display:inline-flex;flex-direction:column;align-items:center}i{color:#999;font-size:10px}</style>
<svg width="0" height="0"><filter id="g" x="-1" y="-1" width="3" height="3"><feGaussianBlur stdDeviation="0.12"/><feMerge><feMergeNode/><feMergeNode in="SourceGraphic"/></feMerge></filter></svg>
<p>Every frame of the ${PICTURES.length} built-in pictures, from firmware/pictures/art/pictures.mjs. Blue ring: a pixel that breaks a near-symmetry (3.).</p>
${rowsHtml}`);
  console.log(`sheet: ${sheetAt}`);
}
process.exit(bad ? 1 : 0);
