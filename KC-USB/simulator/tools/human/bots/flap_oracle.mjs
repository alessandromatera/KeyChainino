/* FLAP played by an oracle: reads the game's state and searches the flap-or-not choice frame by
   frame (the game's physics copied), to see what the game allows at best. Not a person. */
const G = 4, FLAP = -72, MAXV = 120, BIRD_X = 2;
export default function (v, h) {
  const p = h.pool(0, 20);
  const s8 = (o) => (p[o] << 24) >> 24;
  const pipes = [{ x: s8(0), gy: p[1], gh: p[2] }, { x: s8(4), gy: p[5], gh: p[6] }];
  const y8 = ((p[8] | (p[9] << 8)) << 16) >> 16, vy = ((p[10] | (p[11] << 8)) << 16) >> 16;
  const started = p[12];
  if (!started) return h.held.has('a') ? [] : ['a'];
  const pipeMs = p[14] | (p[15] << 8), acc = p[16] | (p[17] << 8);
  const row = (y) => (y + 128) >> 8;
  // can the bird survive N frames from (y, v, frame f) with some flap plan? flap at most every 4 frames
  const alive = (y, f) => {
    const r = row(y);
    if (r >= 12) return false;
    const shift = Math.floor((acc + 20 * f) / pipeMs);
    for (const q of pipes) { const x = q.x - shift; const dx = x - BIRD_X; if ((dx === 0 || dx === 1) && !(r >= q.gy && r < q.gy + q.gh)) return false; }
    return true;
  };
  const memo = new Map();
  const ok = (y, vv, f, cool) => {
    if (f >= 40) return true;
    const k = `${y},${vv},${f},${cool}`;
    if (memo.has(k)) return memo.get(k);
    let res = false;
    for (const fl of cool ? [false] : [false, true]) {
      let nv = fl ? FLAP : vv; nv += G; if (nv > MAXV) nv = MAXV;
      let ny = y + nv; if (ny < 0) { ny = 0; if (nv < 0) nv = 0; }
      if (alive(ny, f + 1) && ok(ny, nv, f + 1, fl ? 3 : Math.max(0, cool - 1))) { res = true; break; }
    }
    memo.set(k, res);
    return res;
  };
  // no flap now if that survives; else flap
  let nv = vy + G; if (nv > MAXV) nv = MAXV; let ny = y8 + nv; if (ny < 0) { ny = 0; }
  if (alive(ny, 1) && ok(ny, nv, 1, 0)) return [];
  return h.held.has('a') ? [] : ['a'];
}
