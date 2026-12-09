/* RALLY as a casual driver: holds A all the way, looks a few rows ahead for the road's edges (the mid
   lines) and the rivals (high blocks), and steers toward the middle of the free part of the road. */
import { find } from '../human.mjs';
export default function (v, h) {
  if (h.t - h.startAt < 800) return [];
  const own = h.seen(90);
  const car = find(own, 4);
  if (!car.length) return ['a'];
  const cx = (Math.min(...car.map(([x]) => x)) + Math.max(...car.map(([x]) => x))) / 2;
  const top = Math.min(...car.map(([, y]) => y));
  // the road a few rows ahead: edges and rivals
  let target = null;
  for (const y of [top - 3, top - 2, top - 4, top - 1]) {
    if (y < 0) continue;
    const row = v[y];
    // the road: between the two edge lines (mid); off it, steer back toward it
    const edges = row.map((c, x) => (c === 2 ? x : -1)).filter((x) => x >= 0);
    if (!edges.length) continue;
    let l = Math.min(...edges), r = Math.max(...edges);
    if (l === r) { if (l < cx) r = 12; else l = -1; }
    // rivals in this stretch: pick the wider free gap
    const free = [];
    for (let x = l + 1; x < r; x++) free.push(!(row[x] === 3 || (y + 1 < 12 && v[y + 1][x] === 3)));
    let best = null, run = 0, bestLen = 0;
    for (let i = 0; i <= free.length; i++) { if (i < free.length && free[i]) run++; else { if (run > bestLen) { bestLen = run; best = l + 1 + i - run + (run - 1) / 2; } run = 0; } }
    if (best !== null) { target = best; break; }
  }
  const out = ['a'];
  if (target !== null) { if (target < cx - 0.6) out.push('left'); else if (target > cx + 0.6) out.push('right'); }
  return out;
}
