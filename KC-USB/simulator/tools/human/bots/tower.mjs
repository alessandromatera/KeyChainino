/* TOWER as a person plays it: not by reacting (too late) but by rhythm: watch the sliding row, learn
   its pace, and press A when it will be over the tower, the press off by a person's timing spread
   (about 35 ms either way). */
import { find } from '../human.mjs';

let track = [], pressAt = null, rowY = null;
export function setup() { track = []; pressAt = null; rowY = null; }
const gauss = (h) => { let s = 0; for (let i = 0; i < 6; i++) s += h.rand(); return (s - 3) / Math.sqrt(0.5); };
export default function (v, h) {
  if (pressAt !== null && h.t >= pressAt) { pressAt = null; track = []; return ['a']; }
  if (pressAt !== null) return [];
  let row = find(v, 4);
  if (!row.length) return [];
  const y = Math.min(...row.map((c) => c[1]));  // the sliding row: the top bright one (a perfect row shimmers below)
  row = row.filter((c) => c[1] === y);
  if (y !== rowY) { rowY = y; track = []; }
  const x0 = Math.min(...row.map(([x]) => x)), w = row.length;
  h.seen(h.lastLate);
  const t = h.seenAt;  // when that picture came on
  if (!track.length || track[track.length - 1][1] !== x0) track.push([t, x0]);
  if (track.length < 4) return [];
  // the pace and the way it goes, from the last moves
  const a = track[track.length - 4], b = track[track.length - 1];
  const dir = Math.sign(b[1] - track[track.length - 2][1]);
  if (!dir) return [];
  const gaps = track.slice(1).map((e, i) => e[0] - track[i][0]).sort((p, q) => p - q);
  const per = gaps[0];  // the pace: the shortest gap between moves (a pause at an edge is two steps)
  // the tower's top under this row
  let tl = null;
  for (let x = 0; x < 12; x++) if (y + 1 < 12 && v[y + 1][x] >= 2) { tl = x; break; }
  if (tl === null) return [];
  // walk the row ahead to when x0 == tl (bouncing at the edges), from the picture's time
  let x = b[1], d = dir, at = b[0], steps = 0;
  const due = () => at + per * 0.5;
  // the next time it is over the tower that is still to come (a moment away: a press needs planning)
  while ((x !== tl || due() < h.t + 120) && steps < 80) { if (x + d < 0 || x + d > 12 - w) d = -d; else x += d; at += per; steps++; }
  if (x !== tl) return [];
  pressAt = due() + (+(process.env.SIGMA ?? 35)) * gauss(h);
  return [];
}
