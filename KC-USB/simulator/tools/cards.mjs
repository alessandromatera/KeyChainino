/*
 * cards.mjs — the firmware's menu cards, for the tools that open a game on the
 * simulator (render_games.mjs, play_check.mjs, frame_timing.mjs).
 *
 * The carousel (firmware menu.h): the games' table of registry.cpp without its
 * tools, in its order, then the TOOLS card and the gear; the TOOLS card opens
 * its own carousel in the order of registry.cpp's TOOLS table. Only the games
 * the image has count (TENNIS FOR TWO needs the radio).
 *
 * Until 2026-11-22 each tool counted the games' rows of the whole file (the
 * TOOLS table's rows twice) and put the cursor on "the card before" by that
 * count: since the tools moved into the TOOLS card (2026-11-13) and the groups
 * went (2026-11-22), the first game and every tool opened another card, and
 * the renders showed the wrong pictures.
 */
import { readFileSync } from 'fs';
import { dirname, join } from 'path';
import { fileURLToPath } from 'url';

const registryPath = join(dirname(fileURLToPath(import.meta.url)), '..', '..', 'firmware', 'src', 'games', 'registry.cpp');

function rowsOf(src, table) {
  const at = src.indexOf(`${table}[] PROGMEM = {`);
  if (at < 0) throw new Error(`registry.cpp: no ${table} table`);
  const body = src.slice(at, src.indexOf('};', at));
  return [...body.matchAll(/&GAME_(\w+),/g)].map((m) => m[1]);
}

/* symbols: the image's (sim.chip.symbols). { main, tools, all }: the main
   carousel's games, the TOOLS carousel's, and both (main first). library: the
   game files in the library (a KC_API=1 image, firmware/src/kcapi.h), in the
   flash's order, each { tool } or null (not a game: no card): the cards
   'SLOT', 'SLOT2'..., after the stock games of the main carousel (a TOOL: after
   TOOLS'). */
export function readCards(symbols, library = []) {
  const src = readFileSync(registryPath, 'utf8');
  const has = (g) => {
    for (const k of symbols.keys()) if (k === `GAME_${g}` || k.startsWith(`GAME_${g}.`)) return true;
    return false;
  };
  const tools = rowsOf(src, 'TOOLS').filter(has);
  const main = rowsOf(src, 'GAMES').filter((g) => has(g) && !tools.includes(g));
  if (library && !Array.isArray(library)) library = [library];
  (library || []).forEach((g, i) => { if (g) (g.tool ? tools : main).push(i ? `SLOT${i + 1}` : 'SLOT'); });
  return { main, tools, all: [...main, ...tools] };
}

const ramAt = (sim, name) => {
  for (const [k, s] of sim.chip.symbols) if (k === name || k.startsWith(name + '.')) return s.addr - 0x20000000;
  throw new Error(`no ${name} in the image`);
};

/* Put the menu's cursor on game `name` as a player would: the card before it,
   then Right (a press goes round from the last card to the first). A tool:
   onto the TOOLS card, A, then the same in its carousel. The caller presses
   A to play. The menu must be on screen, settled. */
export function toCard(sim, cards, name) {
  const ram = sim.chip.ram;
  const step = (selName, i, n) => {
    ram[ramAt(sim, selName)] = i === 0 ? n - 1 : i - 1;
    sim.tap('right', 80, 300);
  };
  const check = (selName, i) => {
    const v = ram[ramAt(sim, selName)];
    if (v !== i) throw new Error(`toCard ${name}: ${selName} is ${v}, not ${i}: the menu isn't what cards.mjs reads`);
  };
  const nMain = cards.main.length + 2;  // the games, TOOLS, the gear
  if (ram[ramAt(sim, '_ZN4menuL5nMainE')] !== nMain) throw new Error(`toCard: the image's carousel has ${ram[ramAt(sim, '_ZN4menuL5nMainE')]} cards, cards.mjs counts ${nMain}`);
  const m = cards.main.indexOf(name);
  if (m >= 0) {
    step('_ZN4menuL8selectedE', m, nMain);
    return check('_ZN4menuL8selectedE', m);
  }
  const t = cards.tools.indexOf(name);
  if (t < 0) throw new Error(`no card ${name}`);
  step('_ZN4menuL8selectedE', cards.main.length, nMain);  // the TOOLS card
  sim.tap('a', 80, 400);  // its carousel slides up
  step('_ZN4menuL7toolSelE', t, cards.tools.length);
  check('_ZN4menuL7toolSelE', t);
}
