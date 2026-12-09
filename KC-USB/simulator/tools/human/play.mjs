/*
 * play.mjs — play a card on the simulated board by hand (a script) or with a
 * bot, and see and hear what a person would.
 *
 *   node tools/human/play.mjs GAME 'script' [--seed N] [--usb] [--react MS] [--tones] [--events]
 *   node tools/human/play.mjs GAME --bot NAME [--runs N] [--ms MS] [--seed N] [--die]
 *   --elf FILE plays another build (an old one, to compare a bot's rounds before and after a change)
 *   --slot FILE.kcg puts a game file in the owner's slot (GAME is then SLOT; --elf defaults to the
 *              KC API build, firmware/build/kcapi/kcusb.elf)
 *
 * The script, commands split by ';' or new lines (times in ms):
 *   w 500          wait
 *   h right 300    hold (h right+a 300: both)
 *   t a            tap (90 ms);  t a 3 200: three taps, 200 ms apart
 *   d a / u a      press / let go
 *   s              show the screen now (lights: . dark, - low, + mid, o high, @ max)
 *   f 2000 100     film: run 2000 ms, a picture every 100 ms (only the ones that changed)
 *   F 2000 100     the same, every picture even if unchanged
 *   end 60000      run until frame() returns lose or win (or the time)
 *   bot NAME 30000 hand over to bots/NAME.mjs for up to 30 s (stops at the end)
 *   tones          print what was heard so far
 *
 * After the script: the events (score changes, the round's result), what was heard
 * with --tones, the picture now.
 *
 * --bot: plays bots/NAME.mjs (its default export is the policy, `film` its
 * optional list of moments to film) `--runs` times with seeds seed..seed+runs-1
 * (each run waits up to 1 s at random before the A that opens the card, so each
 * plays its own round: human.mjs, openPauseMs) and prints each run's result, score and time; --die films the 2 s before each end,
 * --after MS what is shown for MS after it.
 */
import { ELF_PATH, Human, strip, film, ascii } from './human.mjs';
import { dirname, join } from 'path';
import { fileURLToPath, pathToFileURL } from 'url';

const here = dirname(fileURLToPath(import.meta.url));
const args = process.argv.slice(2);
const opt = { seed: 1, usb: false, react: 220, tones: false, events: true, runs: 1, ms: 120000, die: false };
const pos = [];
for (let i = 0; i < args.length; i++) {
  const a = args[i];
  if (a === '--seed') opt.seed = +args[++i];
  else if (a === '--usb') opt.usb = true;
  else if (a === '--react') opt.react = +args[++i];
  else if (a === '--tones') opt.tones = true;
  else if (a === '--quiet') opt.events = false;
  else if (a === '--bot') opt.bot = args[++i];
  else if (a === '--runs') opt.runs = +args[++i];
  else if (a === '--ms') opt.ms = +args[++i];
  else if (a === '--die') opt.die = true;
  else if (a === '--after') opt.after = +args[++i];
  else if (a === '--elf') opt.elf = args[++i];
  else if (a === '--slot') opt.slot = args[++i];
  else pos.push(a);
}
const KCAPI_ELF = ELF_PATH;  // the stock build (../fw.mjs)
if (opt.slot && (pos[0] || '').toUpperCase() !== 'SLOT') pos.unshift('SLOT');  // with --slot the game is the slot's
const game = (pos[0] || '').toUpperCase();
if (!game) { console.error('usage: play.mjs GAME [script] | --bot NAME'); process.exit(2); }

const loadBot = async (name) => import(pathToFileURL(join(here, 'bots', `${name}.mjs`)).href);
const out = (s) => process.stdout.write(s + '\n');

async function script(h, text) {
  const cmds = text.split(/[;\n]/).map((c) => c.trim()).filter(Boolean);
  for (const c of cmds) {
    const [k, ...r] = c.split(/\s+/);
    if (k === 'w') h.run(+r[0]);
    else if (k === 'h') { const bs = r[0].split('+'); bs.forEach((b) => h.press(b)); h.run(+r[1]); bs.forEach((b) => h.release(b)); }
    else if (k === 't') {
      const bs = r[0].split('+'), n = +(r[1] || 1), gap = +(r[2] || 0);
      for (let i = 0; i < n; i++) { h.tap(bs, 90); if (gap) h.run(gap); }
    }
    else if (k === 'd') h.press(r[0]);
    else if (k === 'u') h.release(r[0]);
    else if (k === 's') out(`--- ${(h.t / 1000).toFixed(2)} s, score ${h.score()}${h.result ? ', ' + h.result : ''}\n` + ascii(h.lights().map((row) => row.join('')).join('')).join('\n'));
    else if (k === 'f' || k === 'F') {
      const t0 = h.t, ms = +r[0], step = +(r[1] || 100);
      h.run(ms);
      let fr = film(h, t0, t0 + ms, step);
      if (k === 'f') fr = fr.filter((f, i) => i === 0 || f[1] !== fr[i - 1][1]);
      out(strip(fr));
    }
    else if (k === 'end') { const until = h.t + +(r[0] || 60000); while (h.t < until && !h.result) h.run(20); }
    else if (k === 'bot') { const m = await loadBot(r[0]); m.setup?.(h); h.play(m.default, { ms: +(r[1] || 30000) }); }
    else if (k === 'tones') out(h.heard().join('\n'));
    else throw new Error(`what is "${c}"?`);
  }
}

if (opt.bot) {
  const m = await loadBot(opt.bot);
  const rows = [];
  for (let k = 0; k < opt.runs; k++) {
    const h = new Human({ seed: opt.seed + k, reactMs: opt.react, usb: opt.usb, openPauseMs: 1000, ...(opt.elf && { elf: opt.elf }), ...(opt.slot && { slot: opt.slot, elf: opt.elf || KCAPI_ELF }) }).boot().open(game);
    m.setup?.(h);
    const r = h.play(m.default, { ms: opt.ms });
    const secs = ((h.t - h.startAt) / 1000).toFixed(1);
    const info = m.report ? m.report(h) : '';
    rows.push({ r, score: h.score(), secs });
    out(`run ${k + 1} seed ${opt.seed + k}: ${r || 'still on'} after ${secs} s, score ${h.score()} ${info}`);
    if (opt.die && h.resultAt) out(strip(film(h, h.resultAt - 2000, h.resultAt, 100).filter((f, i, a) => i === 0 || f[1] !== a[i - 1][1])));
    if (opt.after && h.resultAt) { h.run(opt.after); out(strip(film(h, h.resultAt, h.resultAt + opt.after, 100).filter((f, i, a) => i === 0 || f[1] !== a[i - 1][1]))); }
    if (m.after) m.after(h, out);
  }
  const sc = rows.map((x) => x.score).sort((a, b) => a - b);
  if (rows.length > 1) out(`scores: min ${sc[0]} median ${sc[sc.length >> 1]} max ${sc[sc.length - 1]}; ` +
    `${rows.filter((x) => x.r === 'win').length} won, ${rows.filter((x) => x.r === 'lose').length} lost; ` +
    `time median ${rows.map((x) => +x.secs).sort((a, b) => a - b)[rows.length >> 1]} s`);
} else {
  const h = new Human({ seed: opt.seed, reactMs: opt.react, usb: opt.usb, ...(opt.elf && { elf: opt.elf }), ...(opt.slot && { slot: opt.slot, elf: opt.elf || KCAPI_ELF }) }).boot().open(game);
  await script(h, pos.slice(1).join(';'));
  if (opt.events) out(h.events.map(([t, e]) => `${(t / 1000).toFixed(2)}s ${e}`).join('\n'));
  if (opt.tones) out('heard:\n' + h.heard().join('\n'));
}
