/*
 * kc_examples.mjs — every game file of a folder run on the simulated board, from the owner's
 * slot of the system built with the KC API (firmware: make KC_API=1; the game files: studio/api,
 * make all-examples).
 *
 *   node tools/kc_examples.mjs [DIR] [--ms 20000] [--seed N] [--elf FILE]
 *
 * DIR defaults to ../studio/api/build/gcc. For each game file: power on, open its card (the last
 * main card, a TOOL the last in TOOLS), then a monkey presses buttons for --ms (single buttons and
 * pairs, held 40 to 600 ms, never B + A together) or until the round ends; then B + A held leaves
 * (if still in the round) and the menu must be back on the same card. A GAME_FOR_TWO stops at the
 * pairing screen (the simulator's radio is dead air) and leaves with B.
 *
 * Fails (exit 1) on any diagnostic of the simulated chip (a fault, a bad access, a watchdog
 * reset), a game whose loop() never ran, or a menu not back on its card. Prints a line a game:
 * loops run, the result, the score, how many different pictures it showed, the tones heard.
 * One-shot: runs and exits.
 */
import { readdirSync } from 'fs';
import { dirname, join, resolve } from 'path';
import { fileURLToPath } from 'url';
import { Human } from './human/human.mjs';
import { fw } from './fw.mjs';  // the board and the firmware's build

const here = dirname(fileURLToPath(import.meta.url));
const args = process.argv.slice(2);
const opt = { ms: 20000, seed: 1, elf: fw('kcusb.elf') };
const pos = [];
for (let i = 0; i < args.length; i++) {
  if (args[i] === '--ms') opt.ms = +args[++i];
  else if (args[i] === '--seed') opt.seed = +args[++i];
  else if (args[i] === '--elf') opt.elf = args[++i];
  else pos.push(args[i]);
}
const dir = resolve(pos[0] || join(here, '..', '..', 'studio', 'api', 'build', 'gcc'));
const files = readdirSync(dir).filter((f) => f.endsWith('.kcg')).sort((a, b) => a.localeCompare(b, 'en', { numeric: true }));
if (!files.length) { console.error(`no .kcg in ${dir}`); process.exit(2); }

/* Diagnostics a correct firmware may produce (simulator/test/firmware.test.mjs). */
const EXPECTED = [/^reset: /, /^ROM jump/, /^power-on with the download pin/];
const BUTTONS = ['up', 'down', 'left', 'right', 'a', 'b'];
let failed = 0;

for (const f of files) {
  const h = new Human({ elf: opt.elf, slot: join(dir, f), seed: opt.seed });
  const two = h.slot.kind === 2;
  const problems = [];
  h.boot().open('SLOT');
  const card = () => h.u8(h.slot.tool ? '_ZN4menuL7toolSelE' : '_ZN4menuL8selectedE');
  const want = h.slot.tool ? h.cards.tools.indexOf('SLOT') : h.cards.main.indexOf('SLOT');
  if (two) {
    h.run(2000);
    h.tap('b', 90, 1500);
  } else {
    h.run(1200);  // the fade-in
    const end = h.t + opt.ms;
    while (h.t < end && !h.result) {
      const n = h.rand() < 0.2 ? 2 : h.rand() < 0.3 ? 0 : 1;
      const set = [];
      for (let i = 0; i < n; i++) set.push(BUTTONS[Math.floor(h.rand() * 6)]);
      if (set.includes('a') && set.includes('b')) set.pop();
      h.hold(set);
      h.run(40 + Math.floor(h.rand() * 560));
    }
    h.releaseAll();
    if (h.result) {
      h.run(15000);  // the end: tune, blink, face, score and record scrolled; any button skips
      for (let i = 0; i < 6 && card() !== want; i++) h.tap('a', 90, 800);
    } else {
      h.holdFor(['b', 'a'], 1500);
      h.run(600);
    }
  }
  if (h.chip.state === 'sleep') { h.tap(['left', 'a'], 400); h.run(1700); }
  if (h.frameCalls === 0 && !two) problems.push("loop() never ran");
  if (card() !== want) problems.push(`the menu is on card ${card()}, not ${want}`);
  const bad = h.sim.log.filter(([, m]) => !EXPECTED.some((re) => re.test(m)));
  for (const [t, m] of bad.slice(0, 3)) problems.push(`${(t / 1e6).toFixed(0)} ms: ${m}`);
  const pictures = new Set(h.frames.map(([, s]) => s)).size;
  const line = `${f.padEnd(26)} ${h.slot.name.padEnd(14)} ${String(h.frameCalls).padStart(5)} loops  ` +
    `${(h.result || (two ? 'pairing' : 'on')).padEnd(7)} score ${String(h.lastScore).padStart(3)}  ` +
    `${String(pictures).padStart(4)} pictures  ${String(h.tones.length).padStart(4)} tones`;
  console.log(problems.length ? `FAIL ${line}\n     ${problems.join('\n     ')}` : `ok   ${line}`);
  if (problems.length) failed++;
}
console.log(failed ? `${failed} of ${files.length} FAILED` : `PASS: ${files.length} game files`);
process.exit(failed ? 1 : 0);
