/* ECHO as a person: watches the pads light (bright) during the playback and remembers the order (a
   person's memory: past 8 steps each step has a 6 % chance of a slip), and when the pads turn mid
   (your turn) presses them back at a person's pace (250-400 ms apart). */
const PADS = { up: [2, 1], left: [0, 4], right: [4, 4], down: [2, 7], b: [7, 6], a: [10, 4] };
let seq = [], litPad = null, queue = [], nextAt = 0, wasTurn = false, ready = false, lastPress = -1e9;
export function setup() { seq = []; litPad = null; queue = []; nextAt = 0; wasTurn = false; ready = false; lastPress = -1e9; }
const padAt = (v, lv) => Object.keys(PADS).find((k) => { const [x, y] = PADS[k]; return v[y][x] === lv && v[y + 1][x + 1] === lv; });
export default function (v, h) {
  const lowPads = Object.keys(PADS).filter((k) => { const [x, y] = PADS[k]; return v[y][x] === 1 && v[y + 1][x + 1] === 1; }).length;
  if (!ready) { if (lowPads >= 5) ready = true; else return []; }  // the board shows its pads: the game is on
  const lit = padAt(v, 4);
  const mid = Object.keys(PADS).filter((k) => { const [x, y] = PADS[k]; return v[y][x] === 2; }).length >= 4;
  if (!mid) {
    if (wasTurn) { seq = []; wasTurn = false; }
    if (lit && lit !== litPad && h.t - lastPress > h.lastLate + 400) { seq.push(lit); if (process.env.EDBG) console.log((h.t/1000).toFixed(2), 'lit', lit, 'seen at', (h.seenAt/1000).toFixed(2)); }  // (not your own last press, still lit)
    litPad = lit || null;
    return [];
  }
  if (!wasTurn) {  // the playback is over: our turn
    wasTurn = true;
    queue = seq.map((p, i) => (i >= 8 && h.rand() < 0.06 ? Object.keys(PADS)[(Object.keys(PADS).indexOf(p) + 1) % 6] : p));
    nextAt = h.t + 200 + h.rand() * 200;
    if (process.env.EDBG) console.log((h.t/1000).toFixed(2), 'turn, saw', seq.join(' '));
  }
  if (queue.length && h.t >= nextAt) { nextAt = h.t + 250 + h.rand() * 150; lastPress = h.t; return [queue.shift()]; }
  return [];
}
