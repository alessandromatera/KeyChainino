/* BLOCKS as a fair player: looks at the falling piece (the bright pixels) and the stack (mid),
   picks a place with the usual rules of thumb (low, few holes, flat, lines), then turns it with A,
   steps it with taps and holds Down to drop it, a tap at a time, each after seeing the last one's
   effect (a reaction time). Mistakes: one piece in fifteen goes a column off. */
let plan = null, pieceKey = null, nextAt = 0;
export function setup() { plan = null; pieceKey = null; nextAt = 0; }
const norm = (cells) => { const mx = Math.min(...cells.map((c) => c[0])), my = Math.min(...cells.map((c) => c[1])); return cells.map(([x, y]) => [x - mx, y - my]).sort((a, b) => a[1] - b[1] || a[0] - b[0]); };
const key = (cells) => norm(cells).map((c) => c.join(',')).join(' ');
const rot = (cells) => norm(cells.map(([x, y]) => [-y, x]));
/* El-Tetris (Thiery and Scherrer's weights): landing height, lines, row and column transitions,
   holes, wells. */
function evaluate(board, cells) {
  const W = 12, H = 12;
  const b = board.map((r) => r.slice());
  for (const [x, y] of cells) b[y][x] = 1;
  const landing = H - (Math.min(...cells.map((c) => c[1])) + Math.max(...cells.map((c) => c[1]))) / 2;
  let lines = 0, used = 0;
  for (let y = 0; y < H; y++) if (b[y].every((v) => v)) { lines++; used += cells.filter((c) => c[1] === y).length; b.splice(y, 1); b.unshift(new Array(W).fill(0)); }
  let rowT = 0, colT = 0, holes = 0, wells = 0;
  for (let y = 0; y < H; y++) { let p = 1; for (let x = 0; x < W; x++) { if (b[y][x] !== p) rowT++; p = b[y][x]; } if (p !== 1) rowT++; }
  for (let x = 0; x < W; x++) {
    let p = 0;
    for (let y = 0; y < H; y++) { if (b[y][x] !== p) colT++; p = b[y][x]; if (!b[y][x] && y > 0 && b.slice(0, y).some((r) => r[x])) holes++; }
    if (!p) colT++;
    let depth = 0;
    for (let y = 0; y < H; y++) {
      const l = x === 0 ? 1 : b[y][x - 1], r = x === W - 1 ? 1 : b[y][x + 1];
      if (!b[y][x] && l && r) { depth++; wells += depth; } else depth = 0;
    }
  }
  return -4.5 * landing + 3.42 * lines * used - 3.22 * rowT - 9.35 * colT - 7.9 * holes - 3.39 * wells;
}
function choose(board, cells, h) {
  let best = null;
  let shape = norm(cells);
  const seen = new Set();
  for (let r = 0; r < 4; r++, shape = rot(shape)) {
    const k = key(shape);
    if (seen.has(k)) continue;
    seen.add(k);
    const w = Math.max(...shape.map((c) => c[0])) + 1;
    for (let x = 0; x + w <= 12; x++) {
      let y = 0;
      const fits = (yy) => shape.every(([cx, cy]) => cy + yy < 12 && !board[cy + yy][cx + x]);
      if (!fits(0)) continue;
      while (fits(y + 1)) y++;
      const placed = shape.map(([cx, cy]) => [cx + x, cy + y]);
      const s = evaluate(board, placed);
      if (!best || s > best.s) best = { s, key: k, x, r };
    }
  }
  if (best && h.rand() < 1 / 15) best.x += h.rand() < 0.5 ? -1 : 1;
  return best;
}
export default function (v, h) {
  if (h.t < nextAt) return [];
  const piece = [], board = [];
  for (let y = 0; y < 12; y++) { board.push([]); for (let x = 0; x < 12; x++) { board[y].push(v[y][x] === 2 || v[y][x] === 3 ? 1 : 0); if (v[y][x] === 4) piece.push([x, y]); } }
  if (piece.length !== 4) return [];
  // a new piece: the stack changed or it appeared at the top
  const top = Math.min(...piece.map((c) => c[1]));
  let sh = norm(piece); const ks = []; for (let r = 0; r < 4; r++, sh = rot(sh)) ks.push(key(sh));
  const sig = board.map((r) => r.join('')).join('') + ks.sort()[0];  // the stack, and which piece
  if (!plan || plan.sig !== sig) { plan = choose(board, piece, h); if (plan) plan.sig = sig; if (process.env.BDBG) console.log('plan', JSON.stringify(plan && {x: plan.x, key: plan.key, s: plan.s.toFixed(2)}), board.map((r) => r.join('')).join('/')); }
  if (!plan) return [];
  if (plan.dropping) return ['down'];  // until the stack changes (a new plan)
  const gap = 120 + h.rand() * 80;  // between taps of one burst
  if (plan.taps && plan.taps.length) { nextAt = h.t + gap; return [plan.taps.shift()]; }
  if (plan.taps) { plan.taps = null; nextAt = h.t + h.reaction(); return []; }  // look again
  if (key(piece) !== plan.key) { nextAt = h.t + gap + h.reaction(); return ['a']; }
  const x = Math.min(...piece.map((c) => c[0]));
  if (x !== plan.x) { plan.taps = new Array(Math.abs(x - plan.x)).fill(x > plan.x ? 'left' : 'right'); return []; }
  plan.dropping = true;
  return ['down'];  // held until it settles (no hard drop since 2026-11-22)
}
