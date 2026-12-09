/* INVADERS as a careful player: keep out from under the falling shots (a bright pixel with a dim
   tail above it), stepping to the nearest column no shot is coming down near; otherwise stand under
   the nearest low alien and fire. Sees the shots a reaction time late; its own cannon sooner.
   `--react 0` gives a player with no delay at all: what the game allows at best. */
import { find } from '../human.mjs';

let bombAt = -1e9;
export function setup(h) { bombAt = h.t; }

export default function (v, h) {
  const own = h.seen(Math.min(90, h.reactMs));
  const cannon = find(own, 4).filter(([, y]) => y === 11);
  if (!cannon.length) return [];
  const cx = Math.round(cannon.reduce((s, [x]) => s + x, 0) / cannon.length);
  // (the top row of aliens wears its feelers up too: a row of them, two apart, is the formation)
  const tailed = (x, y) => y >= 1 && v[y]?.[x] === 3 && v[y - 1][x] === 1;
  const shots = find(v, 3).filter(([x, y]) => y >= 2 && y <= 11 && tailed(x, y) && !(v[y][x - 1] === 1 || v[y][x + 1] === 1) &&
    !tailed(x - 2, y) && !tailed(x + 2, y));
  // your own shots climb: a pixel that was a row lower a moment before
  const before = h.seen(h.lastLate + 70), before2 = h.seen(h.lastLate + 130);
  const rising = (x, y) => (before[y + 1]?.[x] === 3 || before2[y + 2]?.[x] === 3) && before[y][x] !== 3;
  const aliens = find(v, 3).filter(([x, y]) => !shots.some(([sx, sy]) => sx === x && sy === y) && y < 10 && !rising(x, y));
  const danger = (x) => shots.some(([sx, sy]) => Math.abs(sx - x) <= 1 + (sy < 6 ? 1 : 0));
  if (danger(cx)) {
    let best = null;
    for (let d = 1; d < 12 && best === null; d++) for (const s of [-1, 1]) { const x = cx + s * d; if (x >= 1 && x <= 10 && !danger(x) && best === null) best = x; }
    return best === null ? [] : [best < cx ? 'left' : 'right'];
  }
  if (!aliens.length) return [];
  const lowest = Math.max(...aliens.map(([, y]) => y));
  const target = aliens.filter(([, y]) => y >= lowest - 1).sort((a, b) => Math.abs(a[0] - cx) - Math.abs(b[0] - cx))[0];
  const tx = Math.min(10, Math.max(1, target[0]));
  if (lowest >= 7 && h.t - bombAt > 3000 && v[11][11] === 1) { bombAt = h.t; return ['b']; }  // low: the bomb, once
  if (tx < cx) return danger(cx - 1) ? [] : ['left'];
  if (tx > cx) return danger(cx + 1) ? [] : ['right'];
  return h.held.has('a') ? [] : ['a'];  // tapping fires quicker than holding
}
