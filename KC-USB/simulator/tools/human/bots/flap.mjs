/* FLAP as a casual player: watch your bird (closely) and the next pipe's gap (a reaction time late);
   flap when the bird is falling and low in the gap, so it rises toward the gap's middle; a tap at a
   time, not quicker than every 150 ms. */
import { find } from '../human.mjs';

let lastY = null, lastT = 0, nextFlap = 0, started = false;
export function setup() { lastY = null; nextFlap = 0; started = false; }
export default function (v, h) {
  const own = h.seen(90);
  const bird = find(own, 4).filter(([x]) => x === 2);
  if (!bird.length) return [];
  const y = bird[0][1];
  if (!started && h.t - h.startAt > 1500) { started = true; nextFlap = h.t + 200; return ['a']; }  // the bird waits for a first flap
  const falling = lastY !== null && y > lastY;
  if (lastY !== y) { lastY = y; lastT = h.t; }
  // the next pipe at or ahead of the bird: columns with lit pixels from x = 1 on
  let gap = null;
  for (let x = 2; x < 12 && !gap; x++) {  // (a pipe in columns 0-1 is behind the bird)
    const col = v.map((r) => r[x]);
    if (!col.some((c) => c === 2 || c === 3)) continue;
    const open = [];
    for (let r = 0; r < 12; r++) if (col[r] === 0 || (x === 2 && col[r] === 4)) open.push(r);
    if (open.length && open.length < 12) gap = { top: Math.min(...open), bot: Math.max(...open) };
  }
  const top = gap ? gap.top : 3, bot = gap ? gap.bot : 7;
  const aim = gap ? Math.min(bot - 1, Math.max(top + 1, (top + bot) / 2 + 0.5)) : 6;
  if (h.t >= nextFlap && y >= aim && (falling || y >= bot)) { nextFlap = h.t + 150 + h.rand() * 60; return ['a']; }
  if (h.t >= nextFlap && y >= 10 && falling) { nextFlap = h.t + 150; return ['a']; }
  return [];
}
