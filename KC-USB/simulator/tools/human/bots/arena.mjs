/* ARENA as a fair player: keeps away from the enemies (anything lit high or mid that moves inside the
   border), lines up with the nearest one along a row, column or diagonal, turns the aim to it (a tap of
   that way) and fires holding A (the aim stays while A is down), stepping away from anything close;
   dashes (B) out of a corner when boxed in. Remembers its own aim (the last way it pressed). */
import { find } from '../human.mjs';
const DIRS = { up: [0, -1], down: [0, 1], left: [-1, 0], right: [1, 0] };
let aim = [0, -1], tapUntil = 0, tapKeys = [], walls = null;
export function setup() { aim = [0, -1]; tapUntil = 0; walls = null; }
const keysFor = ([dx, dy]) => [dx < 0 ? 'left' : dx > 0 ? 'right' : null, dy < 0 ? 'up' : dy > 0 ? 'down' : null].filter(Boolean);
export default function (v, h) {
  if (h.t < tapUntil) return tapKeys;
  const own = h.seen(90);
  const me = find(own, 4)[0];
  if (!me) return [];
  // the border and the pillars: dim pixels that stay put (the aim mark moves with you)
  if (!walls && h.t - h.startAt > 2500) {
    walls = new Set();
    const a = h.seen(h.lastLate + 400), b = h.seen(h.lastLate + 900);
    for (let y = 0; y < 12; y++) for (let x = 0; x < 12; x++) if (v[y][x] === 1 && a[y][x] === 1 && b[y][x] === 1) walls.add(y * 12 + x);
  }
  if (!walls) return [];
  const foes = [];
  for (let y = 1; y < 11; y++) for (let x = 1; x < 11; x++) if ((v[y][x] === 3 || v[y][x] === 2) && !walls.has(y * 12 + x)) foes.push([x, y]);
  if (!foes.length) return [];
  foes.sort((a, b) => Math.hypot(a[0] - me[0], a[1] - me[1]) - Math.hypot(b[0] - me[0], b[1] - me[1]));
  const [fx, fy] = foes[0], dx = fx - me[0], dy = fy - me[1], d = Math.max(Math.abs(dx), Math.abs(dy));
  const free = (x, y) => x >= 1 && x <= 10 && y >= 1 && y <= 10 && !walls.has(y * 12 + x);
  // away: the free neighbour that is furthest from every foe
  const away = () => {
    let best = null, bs = -1;
    for (const ax of [-1, 0, 1]) for (const ay of [-1, 0, 1]) {
      if (!ax && !ay) continue;
      const nx = me[0] + ax, ny = me[1] + ay;
      if (!free(nx, ny)) continue;
      const s = Math.min(...foes.map(([x, y]) => Math.max(Math.abs(x - nx), Math.abs(y - ny))));
      if (s > bs) { bs = s; best = [ax, ay]; }
    }
    return best;
  };
  const aligned = dx === 0 || dy === 0 || Math.abs(dx) === Math.abs(dy);
  if (aligned) {
    const want = [Math.sign(dx), Math.sign(dy)];
    if (want[0] !== aim[0] || want[1] !== aim[1]) {  // turn the aim: a short tap that way
      aim = want; tapKeys = keysFor(want); tapUntil = h.t + 70; return tapKeys;
    }
    const keys = ['a'];
    if (d <= 2) { const a = away(); if (a) keys.push(...keysFor(a)); }
    return keys;
  }
  if (d <= 2) { const a = away(); if (a) { aim = a; return keysFor(a); } return ['b']; }
  // step to line up: along the smaller offset
  const step = Math.abs(dx) < Math.abs(dy) ? [Math.sign(dx), 0] : [0, Math.sign(dy)];
  if (free(me[0] + step[0], me[1] + step[1])) { aim = step; return keysFor(step); }
  return [];
}
