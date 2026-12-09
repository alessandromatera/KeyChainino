/* MUNCHER as a fair player: learns the maze in the first moment (the walls don't move: the high
   pixels), keeps track of the chasers (bright pixels that blink and move; a pellet blinks in a corner;
   you are the steady bright one), and steers along the shortest
   way to the nearest dot that doesn't pass next to a chaser; with a chaser close, the way that gets
   furthest from it; timid chasers (blinking fast) are chased instead. A press when it wants a new
   heading, a person's pace. */
const DIRS = [[0, -1, 'up'], [1, 0, 'right'], [0, 1, 'down'], [-1, 0, 'left']];
let walls = null, wallVotes = null, frames = 0, pellets = new Set(), hist = [], lastPress = 0, lastDir = null, myPos = [0, 0];
export function setup() { walls = null; wallVotes = null; frames = 0; pellets = new Set(); hist = []; lastPress = 0; lastDir = null; myPos = [0, 0]; }
const k = (x, y) => y * 12 + x;
function bfs(start, block) {
  const d = new Array(144).fill(Infinity), first = new Array(144).fill(null);
  const q = [start]; d[k(...start)] = 0;
  while (q.length) {
    const [x, y] = q.shift();
    for (const [dx, dy, n] of DIRS) {
      const nx = x + dx, ny = y + dy;
      if (nx < 0 || nx > 11 || ny < 0 || ny > 11 || walls[k(nx, ny)] || block?.has(k(nx, ny))) continue;
      if (d[k(nx, ny)] !== Infinity) continue;
      d[k(nx, ny)] = d[k(x, y)] + 1; first[k(nx, ny)] = first[k(x, y)] || n;
      q.push([nx, ny]);
    }
  }
  return { d, first };
}
export default function (v, h) {
  frames++;
  if (!wallVotes) wallVotes = new Array(144).fill(0);
  if (frames < 60) { for (let y = 0; y < 12; y++) for (let x = 0; x < 12; x++) if (v[y][x] === 3) wallVotes[k(x, y)]++; return []; }
  if (!walls) walls = wallVotes.map((c) => c > 25);
  // a new maze: the mid pixels no longer match the walls learnt: learn again
  let off = 0;
  for (let y = 0; y < 12; y++) for (let x = 0; x < 12; x++) if ((v[y][x] === 3) !== walls[k(x, y)] && v[y][x] !== 4 && v[y][x] !== 0) off++;
  if (off > 12) { frames = 0; walls = null; wallVotes = null; return []; }
  hist.push(v.map((r) => r.slice())); if (hist.length > 12) hist.shift();
  const own = h.seen(90);
  // you: the bright pixel that stays lit, next to where you were (the chasers and the pellets blink)
  let me = null, bd = 99;
  for (let y = 0; y < 12; y++) for (let x = 0; x < 12; x++) if (own[y][x] === 4) {
    const d = Math.abs(x - myPos[0]) + Math.abs(y - myPos[1]);
    if (d < bd) { bd = d; me = [x, y]; }
  }
  if (!me || bd > 2) return [];
  myPos = me;
  // pellets: blink in place (on and off within the last frames, never moving); chasers: the rest that is lit high
  const chasers = [], timid = [];
  for (let y = 0; y < 12; y++) for (let x = 0; x < 12; x++) {
    if (me[0] === x && me[1] === y) continue;
    const corner = (x === 0 || x === 11) && (y === 0 || y === 11);
    const vals = hist.map((f) => f[y][x]);
    const blinks = vals.filter((c, i) => i && c !== vals[i - 1]).length;
    if (walls[k(x, y)]) { if (blinks >= 4 && vals.includes(1)) timid.push([x, y]); continue; }
    if (corner && blinks >= 2 && !vals.includes(0)) continue;  // a pellet: bright and low in turn
    if (vals.slice(-6).includes(4)) chasers.push([x, y]);         // bright and off in turn, or just now: a chaser
    else if (blinks >= 4 && (vals.includes(3))) timid.push([x, y]);
  }
  const near = new Set();
  for (const [cx, cy] of chasers) { near.add(k(cx, cy)); for (const [dx, dy] of DIRS) near.add(k(cx + dx, cy + dy)); }
  const { d, first } = bfs(me, near);
  let goal = null, best = Infinity;
  const targets = timid.length ? timid : [];
  if (!targets.length) for (let y = 0; y < 12; y++) for (let x = 0; x < 12; x++) if (v[y][x] === 1 && !walls[k(x, y)]) targets.push([x, y]);
  for (const [x, y] of targets) if (d[k(x, y)] < best) { best = d[k(x, y)]; goal = [x, y]; }
  let want = goal ? first[k(...goal)] : null;
  if (!want) {  // boxed in by a chaser: the neighbour furthest from them
    let far = -1;
    for (const [dx, dy, n] of DIRS) {
      const nx = me[0] + dx, ny = me[1] + dy;
      if (nx < 0 || nx > 11 || ny < 0 || ny > 11 || walls[k(nx, ny)]) continue;
      const m = Math.min(...chasers.map(([cx, cy]) => Math.abs(cx - nx) + Math.abs(cy - ny)), 99);
      if (m > far) { far = m; want = n; }
    }
  }
  if (process.env.MDBG && h.t < 9000) console.log(h.t.toFixed(0), 'me', me, 'chasers', JSON.stringify(chasers), 'timid', JSON.stringify(timid), 'goal', goal, 'want', want);
  if (!want) return [];
  if (want === lastDir && h.t - lastPress < 400) return [];
  lastDir = want; lastPress = h.t;
  return [want];
}
