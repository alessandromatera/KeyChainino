/* STEROIDS as a careful player: stays put, turns to face the nearest rock (on the wrapping screen) and
   fires; when a rock is about to reach the ship, a short thrust away from it (or hyperspace, never).
   The ship and nose it follows closely; the rocks a reaction time late. */
import { find } from '../human.mjs';
const HD = [[0, -1], [1, -1], [1, 0], [1, 1], [0, 1], [-1, 1], [-1, 0], [-1, -1]];
const wd = (d) => ((d + 18) % 12) - 6;  // wrapped difference, -6..5
let fireAt = 0;
export function setup() { fireAt = 0; }
export default function (v, h) {
  const own = h.seen(90);
  const ship = find(own, 4)[0], nose = find(own, 2)[0];
  if (!ship || !nose) return [];
  const heading = HD.findIndex(([dx, dy]) => wd(nose[0] - ship[0]) === dx && wd(nose[1] - ship[1]) === dy);
  if (heading < 0) return [];
  const rocks = find(v, 3).filter(([x, y]) => Math.abs(wd(x - ship[0])) + Math.abs(wd(y - ship[1])) > 1 || true);
  if (!rocks.length) return [];
  let best = null, bd = 1e9;
  for (const [x, y] of rocks) { const dx = wd(x - ship[0]), dy = wd(y - ship[1]); const d = Math.hypot(dx, dy); if (d < bd && d > 0) { bd = d; best = [dx, dy]; } }
  if (!best) return [];
  const want = Math.round(((Math.atan2(best[0], -best[1]) / (Math.PI / 4)) + 8)) % 8;
  if (bd <= 1.5) {  // too close: thrust away (face away first)
    const away = (want + 4) % 8;
    if (heading === away) return ['up'];
  }
  let diff = (want - heading + 8) % 8;
  const out = [];
  if (diff !== 0) out.push(diff <= 4 ? 'right' : 'left');
  else if (h.t >= fireAt) { fireAt = h.t + 280; out.push('a'); }
  return out;
}
