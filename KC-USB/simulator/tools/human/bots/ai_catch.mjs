/* CATCH (the example, and the AI's golden-fruit change of it for launch step L4, web/design/kc-studio-ai/trials):
   moves the basket under the lowest fruit. The basket is the full row 11 line, 3 wide; a fruit is any light above
   row 10. Not a stock game: only for the "Ask an AI" trials. */
export default function (v) {
  const row = v[11];
  const left = row.findIndex((l) => l === 4);
  if (left < 0 || row[left + 1] !== 4 || row[left + 2] !== 4) return [];
  let fx = -1;
  for (let y = 9; y >= 0 && fx < 0; y--) for (let x = 0; x < 12; x++) if (v[y][x]) { fx = x; break; }
  if (fx < 0) return [];
  const mid = left + 1;
  return fx < mid ? ['left'] : fx > mid ? ['right'] : [];
}
