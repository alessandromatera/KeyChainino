/* SKI, the game an AI wrote for launch step L4 (web/design/kc-studio-ai/trials/1-ski): steers for the gap of the
   nearest gate coming up (two bright flags on one row), and steps aside from a dim tree on the row about to reach
   the skier. Not a stock game: only for the "Ask an AI" trials. */
import { find } from '../human.mjs';
export default function (v, h) {
  const me = find(v, 4)[0];
  if (!me || me[1] > 9) return [];
  const [x, y] = me;
  let want = x;
  for (let r = y + 1; r < 12; r++) {
    const flags = [];
    for (let c = 0; c < 12; c++) if (v[r][c] === 3) flags.push(c);
    if (flags.length === 2) { const lo = flags[0] + 1, hi = flags[1] - 1; want = x < lo ? lo + 1 : x > hi ? hi - 1 : x; break; }
  }
  if (v[y + 1][want] === 1) want += want > 5 ? -1 : 1;  // a tree arriving where we would be
  return want < x ? ['left'] : want > x ? ['right'] : [];
}
