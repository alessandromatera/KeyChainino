/* FROG as a careful player who has watched the lanes long enough to know them: each lane's cells,
   pace and way (read from the game, as the picture showed them a reaction time ago: a person
   can't see under the frog, but knows a log goes on under it), then a look a few seconds ahead
   for a run of hops that keeps the frog off the cars and on the logs, with a margin; it makes the
   first hop of it (at least ~200 ms between hops), or waits. */
const W = 12;
const LANE_MS = [0, 640, 480, 720, 540, 420, 0, 400, 300, 500, 260, 0];
let hist = [], nextHop = 0;
export function setup() { hist = []; nextHop = 0; }
const rotR = (m, k) => { k = ((k % W) + W) % W; return ((m << k) | (m >> (W - k))) & 0xfff; };
function snapshot(h) {
  const p = h.pool(0, 57);
  const lane = [], acc = [];
  for (let r = 0; r < 12; r++) { lane.push(p[2 * r] | (p[2 * r + 1] << 8)); acc.push(p[24 + 2 * r] | (p[25 + 2 * r] << 8)); }
  return { t: h.t, lane, acc, fx: p[48], fy: p[49], bays: p[52], phase: p[53], level: p[56] };
}
export default function (v, h) {
  hist.push(snapshot(h));
  while (hist.length > 2 && hist[1].t <= h.t - h.lastLate) hist.shift();
  if (h.t < nextHop) return [];
  const S = hist[0];  // the lanes as seen a reaction time ago
  /* the lanes stand still while a frog blinks out or sits in a bay: wait till they are seen moving again
     (before 2026-11-22 the bot's clock ran on through it and it hopped into a car parked over the start) */
  if (S.phase !== 0) return [];
  const own = h.seen(90);
  let fx = -1, fy = -1;
  for (let y = 0; y < 12; y++) for (let x = 0; x < W; x++) if (own[y][x] === 4) { fx = x; fy = y; }
  if (fx < 0) return [];
  const filled = [0, 1, 2, 3].filter((i) => (S.bays >> i) & 1).length;
  const per = (r) => Math.floor(Math.ceil(LANE_MS[r] * Math.max(50, 100 - 12 * S.level - 8 * filled) / 100 / 20) * 20);
  /* lane r's mask at time t: the steps it takes from S.t on (each when its accumulator fills) */
  const steps = (r, t) => { const p = per(r); return Math.max(0, Math.floor((t - S.t + S.acc[r]) / p)); };
  const maskAt = (r, t) => { const k = steps(r, t); return (r & 1) ? rotR(S.lane[r], -k) : rotR(S.lane[r], k); };
  const dir = (r) => ((r & 1) ? -1 : 1);
  const at = (x, y, t) => x >= 0 && x < W && (maskAt(y, t) >> x) & 1;
  const bays = [1, 4, 7, 10].filter((x, i) => !((S.bays >> i) & 1));
  const T0 = h.t + 40, STEP = 250, N = 16;  // a hop each 250 ms at most, as the bot hops
  const margin = (x, y, t0, t1) => {
    if (x < 0 || x >= W) return false;
    if (y === 6 || y === 11) return true;
    if (y >= 7) { for (let t = t0 - 60; t <= t1 + 80; t += 20) if (at(x, y, t)) return false; return true; }
    for (let t = t0 - 40; t <= t0 + 60; t += 20) if (!at(x, y, t)) return false;
    const ex = x + (steps(y, t1 + 80) - steps(y, t0)) * dir(y);
    return ex >= 0 && ex < W;
  };
  const q = [[fx, fy, 0, null]], seen = new Set([`${fx},${fy},0`]);
  let best = null;
  while (q.length) {
    const [x, y, k, first] = q.shift();
    if (y === 0) { best = first; break; }
    if (k >= N) continue;
    const ta = T0 + k * STEP, tb = T0 + (k + 1) * STEP;
    const rx = (y >= 1 && y <= 5) ? x + (steps(y, ta) - steps(y, T0 + (k - 1) * STEP)) * dir(y) * (k > 0) : x;
    for (const [dx, dy, name] of [[0, -1, 'up'], [0, 0, null], [-1, 0, 'left'], [1, 0, 'right'], [0, 1, 'down']]) {
      const nx = rx + dx, ny = y + dy, f = k === 0 ? (name || 'wait') : first;
      if (ny > 11) continue;
      if (ny === 0) { if (bays.includes(nx)) q.unshift([nx, 0, k + 1, f]); continue; }
      if (!margin(nx, ny, ta, tb)) continue;
      const kk = `${nx},${ny},${k + 1}`;
      if (seen.has(kk)) continue;
      seen.add(kk);
      q.push([nx, ny, k + 1, f]);
    }
  }
  if (best && best !== 'wait') { nextHop = h.t + 230 + h.rand() * 40; return [best]; }
  return [];
}
