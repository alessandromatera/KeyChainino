/* TENNIS as a casual player: follow the ball coming your way to where it will cross row 10 (the side
   walls turn it), aim the middle of the paddle there; A (a smash) now and then as it arrives. */
import { find } from '../human.mjs';

let last = null, target = 6, lastDx = 0;
export function setup() { last = null; target = 6; }
export default function (v, h) {
  const own = h.seen(90);
  const pad = find(own, 4).filter(([, y]) => y === 11);
  if (!pad.length) return [];
  const left = Math.min(...pad.map(([x]) => x)), right = Math.max(...pad.map(([x]) => x));
  const balls = find(v, 3).filter(([x, y]) => y > 0 && y < 11);
  if (balls.length !== 1) return [];
  const [x, y] = balls[0];
  if (last && (last[0] !== x || last[1] !== y)) {
    let dx = Math.sign(x - last[0]) || (x === 0 ? 1 : x === 11 ? -1 : lastDx);
    lastDx = dx;
    const dy = Math.sign(y - last[1]);
    if (dy > 0) {
      let px = x;
      for (let yy = y; yy < 10; yy++) { px += dx; if (px < 0) { px = 0; dx = 1; } if (px > 11) { px = 11; dx = -1; } }
      target = px;
    } else target = 5.5;  // going away: back to the middle
  }
  if (!last || last[0] !== x || last[1] !== y) last = [x, y];
  const out = [];
  if (target < left) out.push('left');
  else if (target > right) out.push('right');
  else if (target !== (left + right) / 2 && Math.abs(target - (left + right) / 2) >= 1 && h.rand() < 0.3) out.push(target < left + 1 ? 'left' : 'right');
  if (y >= 9 && last && h.rand() < 0.04) out.push('a');
  return out;
}
