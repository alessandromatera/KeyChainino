/* SNAKE as a casual player: find the food (the blinking pixel, or a lit one apart from the snake),
   walk the shortest way round the board (the edges wrap) that doesn't cross the body, press the
   turn when the path turns; with no way to the food, the free way with the most room. One wrong
   turn in twenty-five (a slip of the thumb). */
const DIRS = [[0, -1, 'up'], [1, 0, 'right'], [0, 1, 'down'], [-1, 0, 'left']];
let food = null, lastFood = null, slip = 0;
export function setup() { food = null; }
const wrap = (v) => (v + 12) % 12;
function snakeCells(v) {  // head (light 4) and the lit chain from it
  let head = null;
  for (let y = 0; y < 12; y++) for (let x = 0; x < 12; x++) if (v[y][x] === 4) head = [x, y];
  if (!head) return null;
  const seen = new Set([head.join()]), q = [head];
  while (q.length) {
    const [x, y] = q.shift();
    for (const [dx, dy] of DIRS) {
      const nx = wrap(x + dx), ny = wrap(y + dy), k = nx + ',' + ny;
      if (!seen.has(k) && v[ny][nx] > 0 && v[ny][nx] < 4 && !(food && food[0] === nx && food[1] === ny)) { seen.add(k); q.push([nx, ny]); }
    }
  }
  return { head, body: seen };
}
export default function (v, h) {
  const own = h.seen(90);
  // the food: a lit pixel that comes and goes where the snake isn't
  const now = h.lights();  // (only to spot a blink: a person sees the blink too, late or not)
  const s0 = snakeCells(own);
  if (!s0) return [];
  for (let y = 0; y < 12; y++) for (let x = 0; x < 12; x++) {
    const k = x + ',' + y;
    if (v[y][x] === 3 && !s0.body.has(k)) {
      // isolated lit pixel: no lit 4-neighbour, or not chained to the head
      food = [x, y];
    }
  }
  const s = snakeCells(own);
  const { head, body } = s;
  // BFS from the head to the food
  const start = head.join(), prev = new Map([[start, null]]), q = [head];
  let goal = null;
  while (q.length && !goal) {
    const [x, y] = q.shift();
    for (const [dx, dy, name] of DIRS) {
      const nx = wrap(x + dx), ny = wrap(y + dy), k = nx + ',' + ny;
      if (prev.has(k) || (body.has(k) && k !== start)) continue;
      prev.set(k, [x + ',' + y, name]);
      if (food && nx === food[0] && ny === food[1]) { goal = k; break; }
      q.push([nx, ny]);
    }
  }
  let step = null;
  if (goal) { let k = goal; while (prev.get(k) && prev.get(k)[0] !== start) k = prev.get(k)[0]; step = prev.get(k)?.[1]; }
  if (!step) {  // no way: the neighbour with the most room
    let best = -1;
    for (const [dx, dy, name] of DIRS) {
      const nx = wrap(head[0] + dx), ny = wrap(head[1] + dy), k = nx + ',' + ny;
      if (body.has(k)) continue;
      const seen = new Set([k]), qq = [[nx, ny]];
      while (qq.length) { const [x, y] = qq.shift(); for (const [ex, ey] of DIRS) { const mx = wrap(x + ex), my = wrap(y + ey), kk = mx + ',' + my; if (!seen.has(kk) && !body.has(kk)) { seen.add(kk); qq.push([mx, my]); } } }
      if (seen.size > best) { best = seen.size; step = name; }
    }
  }
  if (h.rand() < 0.002) slip = 8;
  if (slip > 0) { slip--; return [DIRS[(h.t / 1000 | 0) % 4][2]]; }
  return step ? [step] : [];
}
export function report(h) { return ''; }
