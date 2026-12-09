/*
 * piezo_jitter_stock.mjs — how evenly the piezo's square wave comes out of the stock firmware, one-shot: the
 * owner playing (the wake, the menu, games with their tunes and effects, the screen lit), every edge of the piezo
 * against the instant TMR1's count ended for it. TMR1's interrupt toggles the pins (src/sound.cpp) and waits
 * behind the LED scan's (no nesting, start.S): a late edge is a rough note. This times each edge from its count's
 * end, so sweeps and noise are measured too. Written 2026-11-28 (the games' sound was a little rough): the early
 * edge (src/sound.h) took it from 9.4 % to 0.19 % here, and by ear the old image was the worse one.
 *
 *   node tools/piezo_jitter_stock.mjs [--elf FILE] [--ms MS] [SCENE...]
 *
 * Scenes (default all): wake (Left + A, the hello jingle over the logo), menu (steps through the cards), and any
 * card with a bot in tools/human/bots/ (snake, pinball, ...: opened from the menu, played by its bot for --ms, 20 s
 * by default). Prints for each scene and for all: the edges, each edge's lateness from its count's end (p50, p90,
 * p99, max) and the share over 5, 10 and 20 us; and a half period's error (an edge's lateness less the one
 * before: what the ear hears as an uneven wave) with the share over 10 and 20 us.
 */
import { dirname, join } from 'path';
import { fileURLToPath, pathToFileURL } from 'url';
import { Human, ELF_PATH } from './human/human.mjs';

const here = dirname(fileURLToPath(import.meta.url));
export const SCENES = ['wake', 'menu', 'snake', 'invaders', 'bricks', 'pinball', 'tennis'];

/* TMR1's count ends, as instants in ns: recorded where the timer model moves its base past them. On the class:
   every reset (the bootloader's hand-over is one) makes the chip's timers anew. */
let hooked = null;  // the chip whose TMR1 is recorded, and into which list
function hookCountEnds(chip) {
  const ends = [];
  hooked = { chip, ends };
  const proto = Object.getPrototypeOf(chip.tmr[1]);
  if (!proto.syncUnhooked) {
    proto.syncUnhooked = proto.sync;
    proto.sync = function (c) {
      if (!this.running || this.name !== 'TMR1' || !hooked || this.chip !== hooked.chip) return this.syncUnhooked(c);
      const p = this.period(), b0 = this.base, k = this.chip;
      this.syncUnhooked(c);
      for (let b = b0 + p; b <= this.base + 1e-9; b += p) hooked.ends.push(k.t0Ns + (b - k.t0Cycles) * 1e9 / k.fsys);
    };
  }
  return ends;
}

/* Who made each edge: the piezo's interrupt (TMR1), the scan's (TMR0: the early edge) or the main code (kick():
   a tune or an effect started or changed now, halt(), setVolume()). Indexed as board.audio, a pair per edge. */
function hookMakers(h) {
  const board = h.sim.board, chip = h.chip, makers = [];
  const changed = board.piezoChanged.bind(board);
  board.piezoChanged = (c, now, vcc) => {
    const n = board.audio.length;
    changed(c, now, vcc);
    if (board.audio.length !== n) {
      const act = chip.pfic.iact[0];
      makers[(board.audio.length - 2) >> 1] = act & (1 << 24) ? 'tmr1' : act & (1 << 16) ? 'scan' : 'main';
    }
  };
  return makers;
}

/* Each edge's lateness from the count end before it (us), the interrupts' edges only: the main code's are made
   when a sound starts or changes, on purpose at that moment (counted apart); an edge with no count end in the
   last 3/4 of a half period before it isn't one a count asked for either. */
function lateness(audio, ends, from, to, makers) {
  const late = [], half = [], main = { n: 0 };
  let j = 0, prev = null;
  for (let i = from; i < to; i += 2) {
    const tn = audio[i];
    if (makers[i >> 1] === 'main') { main.n++; prev = null; continue; }
    while (j + 1 < ends.length && ends[j + 1] <= tn) j++;
    if (j >= ends.length || ends[j] > tn) { prev = null; continue; }
    const p = j > 0 ? ends[j] - ends[j - 1] : Infinity;
    const l = (tn - ends[j]) / 1000;
    if (l * 1000 > 0.75 * p || l > 200) { prev = null; continue; }
    late.push(l);
    if (prev && prev.j === j - 1) half.push(Math.abs(l - prev.l));
    prev = { j, l };
  }
  return { late, half, main: main.n };
}

const q = (a, p) => a[Math.min(a.length - 1, Math.floor(p * a.length))] ?? 0;
const pct = (a, th) => (100 * a.filter((x) => x > th).length / (a.length || 1)).toFixed(2);
export function report(name, r) {
  const a = [...r.late].sort((x, y) => x - y), h = [...r.half].sort((x, y) => x - y);
  console.log(`${name.padEnd(9)} ${String(a.length).padStart(7)} edges  late us p50 ${q(a, 0.5).toFixed(1)} p90 ${q(a, 0.9).toFixed(1)} ` +
    `p99 ${q(a, 0.99).toFixed(1)} max ${(a[a.length - 1] ?? 0).toFixed(1)}  over 5/10/20 us ${pct(a, 5)}/${pct(a, 10)}/${pct(a, 20)} %  ` +
    `half period off >10/>20 us ${pct(h, 10)}/${pct(h, 20)} %  (+${r.main} from the main code)`);
}

/* One scene on a fresh board (seed 3): { late, half, main } as lateness() gives them; null for a card with no bot. */
export async function measure(scene, { elf = ELF_PATH, ms = 20000 } = {}) {
  const h = new Human({ elf, seed: 3 });
  const ends = hookCountEnds(h.chip), makers = hookMakers(h);
  const audio = h.sim.board.audio;
  let from = 0;
  const take = () => { const r = lateness(audio, ends, from, audio.length, makers); from = audio.length; return r; };
  if (scene === 'wake') {
    h.sim.run(200);
    take();
    h.tap(['left', 'a'], 400);
    h.run(1700);
  } else if (scene === 'menu') {
    h.boot();
    take();
    for (let i = 0; i < 12; i++) { h.tap('right', 90); h.run(400); }
    for (let i = 0; i < 4; i++) { h.tap('down', 90); h.run(400); }
  } else {
    const bot = await import(pathToFileURL(join(here, 'human', 'bots', `${scene}.mjs`)).href).catch(() => null);
    if (!bot) { hooked = null; return null; }
    h.boot();
    take();
    h.open(scene);
    h.play(bot.default, { ms, untilEnd: false });
  }
  const r = take();
  hooked = null;
  return r;
}

if (process.argv[1] && import.meta.url === pathToFileURL(process.argv[1]).href) {
  const args = process.argv.slice(2);
  let elf = ELF_PATH, ms = 20000;
  const scenes = [];
  for (let i = 0; i < args.length; i++) {
    if (args[i] === '--elf') elf = args[++i];
    else if (args[i] === '--ms') ms = +args[++i];
    else scenes.push(args[i].toLowerCase());
  }
  if (!scenes.length) scenes.push(...SCENES);
  const all = { late: [], half: [], main: 0 };
  for (const scene of scenes) {
    const r = await measure(scene, { elf, ms });
    if (!r) { console.log(`${scene}: no bot (tools/human/bots/${scene}.mjs)`); continue; }
    report(scene, r);
    all.late.push(...r.late); all.half.push(...r.half); all.main += r.main;
  }
  if (scenes.length > 1) report('all', all);
}
