/*
 * embed.test.mjs: the way KC Studio's Run takes the simulated board to a game it has just put in the library
 * (src/script.mjs): a GAME and a TOOL, each built by KC Studio's compiler's way (studio/api's .kcg), start and run on the stock
 * system after the 28 stock games, from blank saves. Needs make in firmware/ and studio/api's examples built.
 */
import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'fs';
import { dirname, join } from 'path';
import { fileURLToPath } from 'url';
import { ELF_PATH, Human } from '../tools/human/human.mjs';
import { openLastGame } from '../src/script.mjs';

const here = dirname(fileURLToPath(import.meta.url));
const ELF = ELF_PATH;  // the board's build (tools/fw.mjs)
const kcg = (n) => readFileSync(join(here, '..', '..', 'studio', 'api', 'build', 'gcc', `${n}.kcg`));

function play(name, kind) {
  const h = new Human({ elf: ELF, slot: kcg(name) });
  h.hookFrame('SLOT');
  const sim = h.sim;
  const steps = openLastGame(kind);
  let t = 0;
  for (const [at, what, names] of steps) {
    sim.run(at - t);
    t = at;
    for (const n of names) sim.press(n, what === 'down');
  }
  assert.equal(h.frameCalls, 0, 'not in the game before its last press');
  sim.run(3000);
  return h;
}

test('a GAME put last in the library: Run opens it', () => {
  const h = play('1.Catch', 'GAME');
  assert.ok(h.frameCalls > 100, `${h.frameCalls} frames of CATCH`);
});

test('a TOOL put last in the library: Run opens it', () => {
  const h = play('1.OnePixel', 'TOOL');
  assert.ok(h.frameCalls > 100, `${h.frameCalls} frames of ONE PIXEL`);
});
