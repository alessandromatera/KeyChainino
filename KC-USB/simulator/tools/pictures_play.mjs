/*
 * pictures_play.mjs — the Pictures firmware (firmware/pictures/) played as a small child plays it, on the
 * simulated board (human.mjs: what a person sees and hears), with a report.
 *
 *   node tools/pictures_play.mjs [--minutes N] [--seed N] [--cell] [--drawings N]
 *
 * The child: presses at random, a button or two or three at once, taps and long holds (up to 4 s), bursts of
 * fast taps, pauses; a grown-up's drawings first (--drawings, sent over the link) so the tricks are played too.
 * The report: every press's reaction (from the press to the picture changing), the longest; frames per second
 * in a slide; the stack's deepest; tunes still sounding 4 s after the last press; diagnostics and watchdog
 * resets; and at the end, untouched, whether it sleeps (--cell). One-shot: runs, prints, exits.
 */
import { Human, ascii } from './human/human.mjs';
import { fw } from './fw.mjs';

const args = process.argv.slice(2);
const opt = { minutes: 3, seed: 1, cell: false, drawings: 3 };
for (let i = 0; i < args.length; i++) {
  if (args[i] === '--minutes') opt.minutes = +args[++i];
  else if (args[i] === '--seed') opt.seed = +args[++i];
  else if (args[i] === '--cell') opt.cell = true;
  else if (args[i] === '--drawings') opt.drawings = +args[++i];
  else throw new Error(`what is ${args[i]}?`);
}

const h = new Human({ elf: fw('pictures', 'kcusb.elf'), usb: !opt.cell, seed: opt.seed });
let r = opt.seed * 7919 + 1;
const rnd = () => { r ^= r << 13; r >>>= 0; r ^= r >>> 17; r ^= r << 5; r >>>= 0; return r / 4294967296; };
const pick = (a) => a[Math.floor(rnd() * a.length)];

function ask(line) {
  const u = h.chip.usbHost;
  u.take();
  u.write(line + '\n');
  let got = '';
  for (let t = 0; t < 3000 && !/^(ok|err)/m.test(got); t += 5) { h.run(5); got += u.take(); }
  return got.trim();
}

if (opt.cell) {
  h.run(400);
  h.tap(['left', 'a'], 400);
} else if (opt.drawings) {
  h.chip.usbHost.connect();
  h.chip.usbHost.open();
  h.run(1500);
  const bytes = [];
  for (let k = 0; k < opt.drawings; k++) for (let i = 0; i < 18; i++) bytes.push(Math.floor(rnd() * 256));
  console.log('drawings:', ask(`ITEM 12 ${bytes.map((v) => v.toString(16).padStart(2, '0')).join('')}`), '| BYE:', ask('BYE'));
}
h.run(3000);

const BUTTONS = ['up', 'down', 'left', 'right', 'a', 'b'];
const reactions = [];
let presses = 0, lastPress = 0, stuckTunes = 0;
const end = h.t + opt.minutes * 60000;
while (h.t < end) {
  const kind = rnd();
  const before = h.frames.length, t0 = h.t;
  if (kind < 0.55) {  // a tap
    const b = pick(BUTTONS);
    h.tap(b, 60 + rnd() * 140);
    presses++;
  } else if (kind < 0.7) {  // a burst of fast taps on one button
    const b = pick(BUTTONS), n = 2 + Math.floor(rnd() * 6);
    for (let i = 0; i < n; i++) { h.tap(b, 50 + rnd() * 40); h.run(40 + rnd() * 60); }
    presses += n;
  } else if (kind < 0.85) {  // two or three at once
    const set = [...new Set([pick(BUTTONS), pick(BUTTONS), ...(rnd() < 0.4 ? [pick(BUTTONS)] : [])])];
    h.tap(set, 80 + rnd() * 600);
    presses++;
  } else {  // a long hold
    h.tap(pick(BUTTONS), 1000 + rnd() * 3000);
    presses++;
  }
  /* the reaction: the first picture change after the press began (a press with nothing to change, a chord
     of opposites, may change none: not counted) */
  const changed = h.frames.slice(before).find(([t]) => t >= t0);
  if (changed) reactions.push(changed[0] - t0);
  lastPress = h.t;
  h.run(rnd() < 0.2 ? 2000 + rnd() * 3000 : 100 + rnd() * 700);
  if (h.t - lastPress > 4000 && h.toneNow) stuckTunes++;
}

reactions.sort((a, b) => a - b);
const pct = (p) => reactions[Math.min(reactions.length - 1, Math.floor(p * reactions.length))]?.toFixed(0);
const stack = h.sim.stack();
const diag = h.sim.log.filter(([, m]) => !/^reset: |^power-on with the download pin/.test(m));
console.log(`played ${opt.minutes} min (seed ${opt.seed}, ${opt.cell ? 'on the cell' : 'on USB'}): ${presses} presses, ${h.frames.length} pictures, ${h.tones.length} notes`);
console.log(`reaction (press -> picture changes), ms: median ${pct(0.5)}, 95% ${pct(0.95)}, longest ${reactions.at(-1)?.toFixed(0)} (of ${reactions.length})`);
console.log(`stack: ${stack ? `${stack.used} of ${stack.size} bytes at most` : 'n/a'}`);
console.log(`tunes still sounding 4 s after a press: ${stuckTunes}`);
console.log(`diagnostics: ${diag.length ? diag.slice(0, 5).map(([t, m]) => `${(t / 1e6).toFixed(0)} ms ${m}`).join('; ') : 'none'}`);
const resets = h.sim.log.filter(([, m]) => /watchdog/i.test(m)).length;
console.log(`watchdog resets: ${resets}`);
if (opt.cell) {
  const t = h.t;
  h.run(33000);
  const dark = h.frames.at(-1)[1] === '0'.repeat(144);
  console.log(`untouched 33 s on the cell: ${dark ? `asleep (dark from ${((h.frames.at(-1)[0] - t) / 1000).toFixed(1)} s), chip ${h.chip.state}` : 'STILL AWAKE'}`);
}
console.log('the picture now:\n' + ascii(h.frames.at(-1)[1]).join('\n'));
