/* PINBALL as a casual player: launches with Down held about 0.4 s; when the ball comes down near the
   flippers (the view at the table's bottom: the flippers drawn), flips the one on the ball's side as it
   arrives, and holds it a moment. Sees the ball a reaction time late, so it flips a little early. */
import { find } from '../human.mjs';

let last = null, flipUntil = 0, flipKey = null, launchAt = 0;
export function setup() { last = null; flipUntil = 0; launchAt = 0; }
function theBall(v) {  // the lone bright pixel (a bumper's flash is a 2 x 2 block)
  const m = find(v, 4);
  return m.find(([x, y]) => !m.some(([a, b]) => (a !== x || b !== y) && Math.abs(a - x) <= 1 && Math.abs(b - y) <= 1)) || null;
}
export default function (v, h) {
  if (h.t < flipUntil) return [flipKey];
  const b = theBall(v);
  // in the lane, resting: pull the plunger
  if (b && b[0] === 11) {
    if (!launchAt) launchAt = h.t + 300;
    if (h.t >= launchAt && h.t < launchAt + 420) return ['down'];
    if (h.t >= launchAt + 420) launchAt = 0;
    return [];
  }
  if (!b) return [];
  const dy = last ? b[1] - last[1] : 0;
  if (last === null || last[0] !== b[0] || last[1] !== b[1]) last = b;
  // flippers on screen? (the bottom rows hold their high pixels)
  const flippers = find(v, 3).filter(([, y]) => y >= 8);
  if (flippers.length < 4) return [];
  // the ball low and coming down: flip its side
  if (b[1] >= 6 && dy >= 0) {
    flipKey = b[0] <= 5 ? 'left' : 'a';
    flipUntil = h.t + 220;
    return [flipKey];
  }
  return [];
}
