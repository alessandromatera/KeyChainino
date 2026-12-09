/* LEAP as a newcomer who has got the idea: hold Right (it becomes a run), and jump (A held about
   0.3 s) when the next few columns ahead show a pit (no ground under the feet's row), something high
   (a spike, an enemy) near the feet, or a wall; jump again if it hasn't moved for a while. */
import { find } from '../human.mjs';
let jumpUntil = 0, lastX = null, lastMove = 0, cool = 0;
export function setup() { jumpUntil = 0; lastX = null; lastMove = 0; cool = 0; }
export default function (v, h) {
  if (h.t - h.startAt < 900) return [];  // the round fades in (a key already down then is swallowed)
  if (h.t < jumpUntil) return ['right', 'a'];
  const own = h.seen(90);
  const me = find(own, 4).filter(([x, y]) => own[y + 1]?.[x] === 4 || own[y - 1]?.[x] === 4);
  if (!me.length) return ['right'];
  const x = me[0][0], feet = Math.max(...me.map(([, y]) => y));
  if (lastX !== x) { lastX = x; lastMove = h.t; }
  let danger = false, dist = 99;
  for (let dx = 1; dx <= 6 && !danger; dx++) {
    const cx = x + dx;
    if (cx > 11) break;
    // a pit: nothing solid in the column below the feet
    let ground = false;
    for (let y = feet + 1; y < 12; y++) if (v[y][cx] >= 1 && v[y][cx] !== 3) { ground = true; break; }
    if (!ground && feet < 11) danger = true;
    // something to avoid near the feet's height
    for (let y = Math.max(0, feet - 1); y <= Math.min(11, feet); y++) if (v[y][cx] === 3) danger = true;
    // a wall in the way
    if (dx === 1 && v[feet][cx] === 1) danger = true;
    if (danger) dist = dx;
  }
  // what it saw was a reaction time ago: at a run (12 px/s) it has gone about 2.6 columns since
  danger = danger && dist - 12 * h.lastLate / 1000 <= 1.8;
  if ((danger && h.t > cool) || h.t - lastMove > 1500) { jumpUntil = h.t + 300; cool = h.t + 380; lastMove = h.t; return ['right', 'a']; }
  return ['right'];
}
