/*
 * gen.mjs — the Pictures firmware's data, from art/pictures.mjs (the pictures and their shows) and art/tunes.mjs
 * (their tunes): writes pictures_data.h and pictures_data.cpp here (never edit those by hand; commit them, so a
 * build needs no Node). The Makefile runs it when an input changed (make PICTURES=1). One-shot: writes, exits.
 *
 *   node pictures/gen.mjs
 *
 * The uids (art/uids.json) are the 144's: every picture keeps its number for life, so a choice of built-ins
 * means the same on both boards and on the drawing board. A new picture gets the next free number.
 */
import fs from 'node:fs';
import path from 'node:path';
import { PICTURES, FX, ON_DEVICE_AT_START } from './art/pictures.mjs';
import { TUNES, FX_TUNES, WAKE_TUNE, SLEEP_TUNE, SOUND_ON_TUNE } from './art/tunes.mjs';

const HERE = path.dirname(new URL(import.meta.url).pathname);

/* ── uids ── */
const UIDS_FILE = path.join(HERE, 'art', 'uids.json');
const uids = JSON.parse(fs.readFileSync(UIDS_FILE, 'utf8'));
let nextUid = Math.max(-1, ...Object.values(uids)) + 1;
let newUids = false;
for (const p of PICTURES) if (!(p.id in uids)) { uids[p.id] = nextUid++; newUids = true; }
if (nextUid > 256) throw new Error('out of picture uids (the board keeps a 256-bit choice)');
if (newUids) {
  fs.writeFileSync(UIDS_FILE, JSON.stringify(Object.fromEntries(
    Object.entries(uids).sort((a, b) => a[1] - b[1])), null, 1) + '\n');
}
for (const id of ON_DEVICE_AT_START) if (!PICTURES.some(p => p.id === id)) throw new Error(`ON_DEVICE_AT_START: no picture ${id}`);
const defaultChoice = new Array(32).fill(0);
for (const id of ON_DEVICE_AT_START) defaultChoice[uids[id] >> 3] |= 1 << (uids[id] & 7);

/* ── tunes: the notation of art/tunes.mjs into src/sound.h's bytes ── */
const SND_TEMPO = 0xF0, SND_END = 0xFF;
const NAMES = { C: 0, D: 2, E: 4, F: 5, G: 7, A: 9, B: 11 };
function tuneBytes(text, what) {
  const out = [];
  let tempoMs = 0, ms = 0;
  for (const tok of text.trim().split(/\s+/)) {
    let m;
    if ((m = /^T(\d+)$/.exec(tok))) {
      const bpm = +m[1];
      tempoMs = Math.round(60000 / bpm / 4);  // one 16th
      if (tempoMs < 1 || tempoMs > 255) throw new Error(`${what}: tempo ${bpm} out of range`);
      out.push(SND_TEMPO, tempoMs);
      continue;
    }
    if (!(m = /^(R|([A-G])([#b]?)([5-8]))(?::(\d+))?$/.exec(tok))) throw new Error(`${what}: can't read "${tok}"`);
    const len = m[5] === undefined ? 2 : +m[5];
    if (len < 1 || len > 255) throw new Error(`${what}: length ${len} in "${tok}"`);
    if (!tempoMs) { tempoMs = 125; out.push(SND_TEMPO, tempoMs); }
    let pitch = 0;
    if (m[1] !== 'R') {
      pitch = 12 * (+m[4] + 1) + NAMES[m[2]] + (m[3] === '#' ? 1 : m[3] === 'b' ? -1 : 0);
      if (pitch < 72 || pitch > 119) throw new Error(`${what}: ${tok} outside C5..B8 (sound.h)`);
    }
    out.push(pitch, len);
    ms += len * tempoMs;
  }
  out.push(SND_END);
  if (ms > 4000) throw new Error(`${what}: ${ms} ms, longer than 4 s`);
  return { bytes: out, ms };
}

const tunePool = [];
const tuneAt = new Map();  // text -> offset (the same tune is stored once)
function addTune(text, what) {
  if (tuneAt.has(text)) return tuneAt.get(text);
  const { bytes } = tuneBytes(text, what);
  const at = tunePool.length;
  if (at > 0xFFFF) throw new Error('the tunes pass 64 KB');
  tunePool.push(...bytes);
  tuneAt.set(text, at);
  return at;
}
for (const p of PICTURES) if (!TUNES[p.id]) throw new Error(`${p.id}: no tune in art/tunes.mjs`);
for (const id of Object.keys(TUNES)) if (!PICTURES.some(p => p.id === id)) throw new Error(`tunes.mjs: ${id} is no picture`);
for (const n of FX) if (!FX_TUNES[n]) throw new Error(`FX_TUNES: no tune for ${n}`);

/* ── pictures: frames, shows ── */
const STEP_FRAME = 0x1F, STEP_DIM = 0x20, STEP_MIRROR = 0x40, STEP_FX = 0x80;
const rowsOf = frame => frame.map(r => [...r].reduce((w, c, x) => w | (c === '#' ? 1 << x : 0), 0));
const frames = [];
const pics = [];
const steps = [];
for (const p of PICTURES) {
  if (p.frames.length > STEP_FRAME + 1) throw new Error(`${p.id}: too many frames`);
  if (!p.anim.length) throw new Error(`${p.id}: empty animation`);
  const base = frames.length;
  p.frames.forEach(fr => frames.push(rowsOf(fr)));
  const first = steps.length;
  for (const s of p.anim) {
    if (s.fx) { steps.push([STEP_FX | FX.indexOf(s.fx), 0, 0, 0]); continue; }
    if (s.frame >= p.frames.length) throw new Error(`${p.id}: step uses frame ${s.frame}`);
    const d = Math.round(s.ms / 10);
    if (d < 1 || d > 255) throw new Error(`${p.id}: step of ${s.ms} ms out of range`);
    if (Math.abs(s.dx) > 127 || Math.abs(s.dy) > 127) throw new Error(`${p.id}: offset out of range`);
    steps.push([s.frame | (s.dim ? STEP_DIM : 0) | (s.mirror ? STEP_MIRROR : 0), s.dx & 0xFF, s.dy & 0xFF, d]);
  }
  if (steps.length - first > 255) throw new Error(`${p.id}: more than 255 steps`);
  pics.push({ id: p.id, uid: uids[p.id], frame: base, step: first, nsteps: steps.length - first,
    tune: addTune(TUNES[p.id], p.id) });
}
if (frames.length > 0xFFFF) throw new Error('too many frames');
if (pics.length > 200) throw new Error('too many pictures: the list index is a byte');
const fxTunes = FX.map(n => addTune(FX_TUNES[n], `fx ${n}`));
const wakeTune = addTune(WAKE_TUNE, 'wake');
const sleepTune = addTune(SLEEP_TUNE, 'sleep');
const soundOnTune = addTune(SOUND_ON_TUNE, 'sound on');

/* ── the files ── */
const hex = (v, n) => '0x' + v.toString(16).toUpperCase().padStart(n, '0');
const banner = '/* GENERATED by pictures/gen.mjs from pictures/art/ — do not edit. */\n';
const header = banner + `#ifndef KC_PICTURES_DATA_H
#define KC_PICTURES_DATA_H

#include "board.h"

#define NUM_BUILTIN ${pics.length}
#define NUM_FRAMES ${frames.length}
#define NUM_STEPS ${steps.length}

/* the generic effects (show.cpp), in the order a child's drawing goes through them */
${FX.map((n, i) => `#define FX_${n.toUpperCase()} ${i}`).join('\n')}
#define NUM_FX ${FX.length}

/* an animation step: { frame | flags, dx, dy, duration in 10 ms } */
#define STEP_FRAME 0x${STEP_FRAME.toString(16)}
#define STEP_DIM 0x${STEP_DIM.toString(16)}
#define STEP_MIRROR 0x${STEP_MIRROR.toString(16)}
#define STEP_FX 0x${STEP_FX.toString(16)}  // run an effect (the frame field is its FX id)

struct PicDef {
  uint16_t step;   // its first animation step in STEPS
  uint16_t frame;  // its still picture in FRAMES; its animation's frames follow it
  uint16_t tune;   // its tune in TUNES (sound.h's format)
  uint8_t nsteps;
  uint8_t uid;     // the picture's number for life (art/uids.json)
};

extern const uint16_t FRAMES[NUM_FRAMES][12] PROGMEM;
extern const PicDef PICS[NUM_BUILTIN] PROGMEM;
extern const uint8_t STEPS[NUM_STEPS][4] PROGMEM;
extern const uint8_t TUNES[] PROGMEM;
extern const uint16_t FX_TUNE[NUM_FX] PROGMEM;  // each effect's tune in TUNES
#define TUNE_WAKE ${wakeTune}
#define TUNE_SLEEP ${sleepTune}
#define TUNE_SOUND_ON ${soundOnTune}
/* the built-ins a fresh board shows: bit (uid & 7) of byte uid / 8 (${ON_DEVICE_AT_START.join(', ')}) */
extern const uint8_t DEFAULT_CHOICE[32] PROGMEM;

#endif
`;
let src = banner + '#include "pictures_data.h"\n\nconst uint16_t FRAMES[NUM_FRAMES][12] PROGMEM = {\n';
PICTURES.forEach((p, i) => {
  src += `  /* ${p.id} */\n`;
  p.frames.forEach((_, k) => { src += `  {${frames[pics[i].frame + k].map(v => hex(v, 3)).join(', ')}},\n`; });
});
src += '};\n\nconst PicDef PICS[NUM_BUILTIN] PROGMEM = {\n';
src += pics.map(p => `  {${p.step}, ${p.frame}, ${p.tune}, ${p.nsteps}, ${p.uid}},  // ${p.id}`).join('\n');
src += '\n};\n\nconst uint8_t STEPS[NUM_STEPS][4] PROGMEM = {\n';
for (let i = 0; i < steps.length; i += 6) {
  src += '  ' + steps.slice(i, i + 6).map(s => `{${s.map(v => hex(v, 2)).join(', ')}}`).join(', ') + ',\n';
}
src += '};\n\nconst uint8_t TUNES[] PROGMEM = {\n';
for (let i = 0; i < tunePool.length; i += 16) {
  src += '  ' + tunePool.slice(i, i + 16).map(v => hex(v, 2)).join(', ') + ',\n';
}
src += '};\n\nconst uint16_t FX_TUNE[NUM_FX] PROGMEM = {' + fxTunes.join(', ') + '};\n';
src += '\nconst uint8_t DEFAULT_CHOICE[32] PROGMEM = {\n  ' + defaultChoice.map(v => hex(v, 2)).join(', ') + '\n};\n';

for (const [name, text] of [['pictures_data.h', header], ['pictures_data.cpp', src]]) {
  const p = path.join(HERE, name);
  if (!fs.existsSync(p) || fs.readFileSync(p, 'utf8') !== text) fs.writeFileSync(p, text);
}
const longest = Math.max(...Object.entries(TUNES).map(([id, t]) => tuneBytes(t, id).ms));
console.log(`pictures_data: ${pics.length} pictures, ${frames.length} frames (${frames.length * 24} B), ` +
  `${steps.length} steps (${steps.length * 4} B), tunes ${tunePool.length} B (longest ${longest} ms)`);
