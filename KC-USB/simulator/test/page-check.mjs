/*
 * Open index.html in headless Chrome, power the board on with the keyboard,
 * and save screenshots; fails on any page error. Then draws one LED at each
 * of the firmware's lights (board.h LEVEL_UNITS, as measured currents
 * through the page's own lightLevel() and drawLight()) and fails unless each
 * looks clearly stronger than the one below and the faintest shows.
 *   node test/page-check.mjs [outdir]
 * Uses the DevTools protocol directly (Node's built-in WebSocket); needs
 * Google Chrome in /Applications.
 */
import { spawn } from 'child_process';
import { mkdtempSync, writeFileSync, mkdirSync, readFileSync } from 'fs';
import { tmpdir } from 'os';
import { dirname, join } from 'path';
import { fileURLToPath } from 'url';

const here = dirname(fileURLToPath(import.meta.url));
const page = 'file://' + join(here, '..', 'index.html');
const outDir = process.argv[2] ?? join(here, 'screenshots');
mkdirSync(outDir, { recursive: true });
const CHROME = '/Applications/Google Chrome.app/Contents/MacOS/Google Chrome';
const port = 9300 + Math.floor(Math.random() * 500);
const profile = mkdtempSync(join(tmpdir(), 'kcusb-chrome-'));
const chrome = spawn(CHROME, ['--headless=new', `--remote-debugging-port=${port}`, `--user-data-dir=${profile}`,
  '--no-first-run', '--autoplay-policy=no-user-gesture-required', '--window-size=1100,1000', 'about:blank'],
{ stdio: 'ignore' });
const sleep = (ms) => new Promise((r) => setTimeout(r, ms));

let target;
for (let i = 0; i < 50 && !target; i++) {
  await sleep(200);
  try { target = (await (await fetch(`http://127.0.0.1:${port}/json`)).json()).find((t) => t.type === 'page'); } catch { /* starting */ }
}
const ws = new WebSocket(target.webSocketDebuggerUrl);
await new Promise((r) => ws.addEventListener('open', r));
let id = 0;
const pending = new Map();
const errors = [], logs = [];
ws.addEventListener('message', (m) => {
  const msg = JSON.parse(m.data);
  if (msg.id && pending.has(msg.id)) { pending.get(msg.id)(msg); pending.delete(msg.id); }
  if (msg.method === 'Runtime.exceptionThrown') errors.push(msg.params.exceptionDetails.exception?.description ?? msg.params.exceptionDetails.text);
  if (msg.method === 'Runtime.consoleAPICalled') logs.push(msg.params.args.map((a) => a.value ?? a.description).join(' '));
  if (msg.method === 'Log.entryAdded' && msg.params.entry.level === 'error') errors.push(msg.params.entry.text);
});
const send = (method, params = {}) => new Promise((r) => { const i = ++id; pending.set(i, r); ws.send(JSON.stringify({ id: i, method, params })); });
const evaluate = async (expr) => (await send('Runtime.evaluate', { expression: expr, returnByValue: true })).result?.result?.value;
const key = (type, code, keyName) => send('Input.dispatchKeyEvent', { type, code, key: keyName, windowsVirtualKeyCode: { ArrowLeft: 37, KeyX: 88, ArrowRight: 39 }[code] });
const shot = async (name) => {
  const r = await send('Page.captureScreenshot', { format: 'png' });
  writeFileSync(join(outDir, name), Buffer.from(r.result.data, 'base64'));
};

await send('Runtime.enable');
await send('Log.enable');
await send('Page.enable');
await send('Page.navigate', { url: page });
await sleep(1500);
const state0 = await evaluate("document.getElementById('state').textContent");
await shot('1-asleep.png');
await key('keyDown', 'ArrowLeft', 'ArrowLeft');
await key('keyDown', 'KeyX', 'x');
await sleep(450); // the firmware wants Left + A down for 0.3 s
await key('keyUp', 'ArrowLeft', 'ArrowLeft');
await key('keyUp', 'KeyX', 'x');
await sleep(300);
const state1 = await evaluate("document.getElementById('state').textContent");
await shot('2-face.png');
await sleep(1200);
await key('keyDown', 'ArrowRight', 'ArrowRight');
await sleep(100);
await key('keyUp', 'ArrowRight', 'ArrowRight');
await sleep(900);
await shot('3-menu.png');
// the cell: it has run down a little, a worn one is shown as such, and a new one is full again
await sleep(1500);
const text = (id) => evaluate(`document.getElementById('${id}').textContent`);
const cell1 = `${await text('cellinfo')} | ${await text('celldraw')}`;
await evaluate("(() => { const s = document.getElementById('cellv'); s.value = '2.65'; s.dispatchEvent(new Event('input')); })()");
await sleep(400);
const cell2 = `${await text('cellinfo')} | ${await evaluate("document.getElementById('cellmeter').dataset.s")}`;
await shot('4-worn-cell.png');
await evaluate("document.getElementById('replace').click()");
await sleep(1500);
const cell3 = `${await text('cellinfo')} | ${await text('cellvv')} | ${await text('state')}`;
await shot('5-new-cell.png');
const cellOk = /^9\d\.\d+% left .* mAh used \| drawing \d+\.\d mA .* until the cell is spent$/.test(cell1) &&
  /^1\d\.\d% left .*\| low$/.test(cell2) && /^100\.00% left · 0\.000 of 225 mAh used \| 3\.20 V \| asleep$/.test(cell3);
// the ladder on the page: one LED per distinct light, on the white mask
const boardH = readFileSync(join(here, '..', '..', 'firmware', 'src', 'board.h'), 'utf8');
const units = [...new Set(JSON.parse('[' + /#define LEVEL_UNITS \{([^}]*)\}/.exec(boardH)[1] + ']'))].filter((u) => u > 0);
const ladder = await evaluate(`(() => {
  const units = ${JSON.stringify(units)}, full = units[units.length - 1], S = 40, P = 12;
  const c = document.createElement('canvas');
  c.width = units.length * P * S; c.height = P * S;
  c.style.cssText = 'position:fixed;left:0;top:0;z-index:9;width:' + (c.width / 2) + 'px';
  document.body.appendChild(c);
  const g = c.getContext('2d');
  g.fillStyle = '#f2f3f1'; g.fillRect(0, 0, c.width, c.height);
  g.scale(S, S);
  units.forEach((u, k) => {
    const x = P * k + P / 2, y = P / 2;
    g.fillStyle = '#ebe7e1'; g.fillRect(x - 0.8, y - 0.4, 1.6, 0.8);
    __m_ui.drawLight(g, x, y, __m_board.lightLevel(__m_board.LONE_FULL_MA * u / full));
  });
  g.setTransform(1, 0, 0, 1, 0, 0);
  // the light each dot adds: green and blue taken out of the mask, summed over its cell
  return units.map((u, k) => {
    const d = g.getImageData(P * S * k, 0, P * S, P * S).data;
    let sum = 0;
    for (let i = 0; i < d.length; i += 4) sum += Math.max(0, 243 - d[i + 1]) + Math.max(0, 241 - d[i + 2]);
    return { units: u, light: Math.round(sum / S / S) };
  });
})()`);
await shot('6-levels.png');
// each light at least half again the one below; the faintest a plain dot
const ladderOk = ladder.length >= 2 && ladder[0].light > 20 && ladder.every((l, k) => !k || l.light > 1.5 * ladder[k - 1].light);
const perf = await evaluate("document.getElementById('perf').textContent");
const log = await evaluate("document.getElementById('log').textContent");
ws.close();
chrome.kill();
console.log({ state0, state1, cell1, cell2, cell3, cellOk, ladder: ladder.map((l) => `${l.units}u: ${l.light}`).join(', '), ladderOk, perf, chipMessages: log, errors, logs: logs.slice(0, 10) });
process.exit(errors.length || state0 !== 'asleep' || state1 !== 'running' || !cellOk || !ladderOk ? 1 : 0);
