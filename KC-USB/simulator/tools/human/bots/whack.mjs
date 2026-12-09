/* WHACK as a person: when a hole lights bright (a target), press its button (the extra moment to pick
   the button: 80-200 ms over the reaction time); leave the dim blinking ones (bombs) alone. */
const HOLES = { up: [2, 1], left: [0, 4], right: [4, 4], down: [2, 7], b: [7, 6], a: [10, 4] };
let pending = {}, hitAt = {};
export function setup() { pending = {}; hitAt = {}; }
export default function (v, h) {
  const out = [];
  for (const [k, [x, y]] of Object.entries(HOLES)) {
    const lit = v[y][x] === 4 && v[y + 1][x + 1] === 4;
    if (lit && !pending[k] && !(hitAt[k] > h.t - 400)) pending[k] = h.t + 80 + h.rand() * 120;
    if (!lit && !(v[y][x] === 3)) delete pending[k];
    if (pending[k] && h.t >= pending[k]) { out.push(k); delete pending[k]; hitAt[k] = h.t; }
  }
  return out.slice(0, 1);
}
