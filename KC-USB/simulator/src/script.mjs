/*
 * script.mjs: the presses that take a freshly powered KC-USB to a game that is the last card before TOOLS (or the last
 * tool): what KC Studio's Run does on the simulated board after putting a built game in its library (ui.mjs, message
 * 'kc-run'), and the test that proves the way (test/embed.test.mjs). A board with blank saves starts on its first card.
 * Wake (Left + A), the greeting, then Left from the first card goes round to the gear, TOOLS, and the last game before
 * it; a tool is the last of TOOLS' own carousel (A opens it, Left from its first goes round to the last).
 *
 * -> [[ms from the power-on, 'down' | 'up', buttons]].
 */
export function openLastGame(kind) {
  const steps = [];
  const tap = (at, name) => { steps.push([at, 'down', [name]], [at + 80, 'up', [name]]); return at + 400; };
  steps.push([250, 'down', ['left', 'a']], [700, 'up', ['left', 'a']]);
  let t = 3000;  // the greeting is over
  if (kind === 'TOOL') {
    t = tap(t, 'left');  // the gear
    t = tap(t, 'left');  // TOOLS
    t = tap(t, 'a');
    t += 400;            // its carousel slides up
    t = tap(t, 'left');  // the last tool
    tap(t, 'a');
  } else {
    t = tap(t, 'left');  // the gear
    t = tap(t, 'left');  // TOOLS
    t = tap(t, 'left');  // the game before it
    tap(t, 'a');
  }
  return steps;
}
export const SCRIPT_END_MS = 5600;
