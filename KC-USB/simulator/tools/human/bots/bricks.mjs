/* BRICKS as a casual player: watch the ball, guess where it comes down (bounces off the side
   walls included), slide the paddle there (a pixel off on one descent in ten); A when the ball
   sits on the paddle. The ball is seen a reaction time late; the paddle sooner (a hand follows
   what it moves). */
import { find } from '../human.mjs';

let last = null, aim = 0, lastDx = 1, falling = false, target = 6;
export function setup() { last = null; aim = 0; falling = false; }
export default function (v, h) {
  const own = h.seen(90);
  const bar = find(own, 4).filter(([, y]) => y === 11);
  const ball = find(v, 4).filter(([x, y]) => y < 11);
  if (!bar.length) return [];
  const bx = bar.map(([x]) => x), left = Math.min(...bx), right = Math.max(...bx), mid = (left + right) / 2;
  if (ball.length !== 1) { last = null; return []; }
  const [x, y] = ball[0];
  if (y === 10 && last && last[0] === x && last[1] === y && x >= left && x <= right) return ['a'];  // waiting on the paddle
  if (!falling) target = x;
  if (last && (last[0] !== x || last[1] !== y)) {
    let dx = Math.sign(x - last[0]) || (x === 0 ? 1 : x === 11 ? -1 : lastDx);
    lastDx = dx;
    const dy = Math.sign(y - last[1]);
    if (dy > 0) {
      if (!falling) { falling = true; aim = h.rand() < 0.1 ? (h.rand() < 0.5 ? -1 : 1) : 0; }
      let px = x;
      for (let yy = y; yy < 11; yy++) { px += dx; if (px < 0) { px = 0; dx = 1; } if (px > 11) { px = 11; dx = -1; } }
      target = px + aim;
    } else { falling = false; target = x; }
  }
  if (!last || last[0] !== x || last[1] !== y) last = [x, y];
  if (target < left) return ['left'];
  if (target > right) return ['right'];
  if (right - left === 2 && target !== Math.round(mid) && h.rand() < 0.3) return [target < mid ? 'left' : 'right'];
  return [];
}
