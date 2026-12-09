/*
 * board-art.mjs: the KC-USB's front as KC Studio draws it (since
 * 2026-11-24). Everything comes from the routed board, in millimetres:
 * the outline with the key ring's tab and its plated hole, the 144 0603 LEDs
 * (turned 45 degrees, as placed), the six switches, the silkscreen's arrows
 * round the D-pad and its A and B tiles, and
 * the USB-C plug at the bottom edge (J1 is on the back, its mouth at the edge).
 * The key ring hole is plated: a gold ring drawn to its pad's size from the board. The antenna runs along the tab
 * under the white mask and isn't drawn.
 *
 * tools/build-uploader.mjs hands the data over (simulator/board.json, and the
 * drive's arrow picture leds::WAIT from the bootloader's own ELF), so the
 * drive's picture is the one the board shows: Down held, the matrix lights the
 * arrow pointing at the cable; B held (WCH's bootloader), the matrix is dark.
 * No DOM: it returns the SVG text.
 */

/* The silkscreen (art.py): the D-pad's arrows, A's and B's tiles. */
const D_PAD = [7.65, 40.9], ARROW = [1.25, 0.72], ARROW_UP = 38.15, ARROW_DOWN = 44.0, ARROW_SIDE = 3.1;
const TILES = { A: [18.4, 38.29], B: [16.3, 45.45] }, TILE = 2.3, TILE_R = 0.45;
const SWITCH = [4.2, 3.2], CAP = [2.7, 1.7]; // TS1145A: body and its cap, long side along the footprint's x
/* the held button in the website's blue (KC Studio's design pass, 2026-11-27); the callout outside the board in currentColor,
   so the page colours it for its light or dark stage (the board itself stays white) */
const BLUE = '#2e6bc9', BLUE_DARK = '#1d4f9c';

const f = (n) => +n.toFixed(3);

function tri(tipX, tipY, way) {
  const [w, h] = ARROW;
  const pts = {
    up: [[tipX, tipY], [tipX - w / 2, tipY + h], [tipX + w / 2, tipY + h]],
    down: [[tipX, tipY], [tipX - w / 2, tipY - h], [tipX + w / 2, tipY - h]],
    left: [[tipX, tipY], [tipX + h, tipY - w / 2], [tipX + h, tipY + w / 2]],
    right: [[tipX, tipY], [tipX - h, tipY - w / 2], [tipX - h, tipY + w / 2]],
  }[way];
  return `<polygon points="${pts.map(([x, y]) => `${f(x)},${f(y)}`).join(' ')}"/>`;
}

/*
 * art: { board (kc-boards.mjs' key), name ("KC-USB"), outline: [[x, y], ...], hole: { pos: [x, y], d, plated, pad }, usbX,
 *        leds: [[x, y, col, row], ...], buttons: { up: [x, y, rot], ... },
 *        wait: [12 row bitmasks, bit x = column] }
 * hold: 'down' (the drive) or 'b' (WCH's bootloader, the rescue).
 */
/* The pieces, shared by boardSvg (the upload pictures) and boardFaceSvg (the simulator's board, since 2026-11-26). */
/* the board, white mask, with the key ring's hole cut out: nothing is drawn inside it, so what is behind the board shows
   through; the outline's edge
   apart, so that its grey line doesn't run round the hole under the ring */
function boardPath(art) {
  const outline = `M${art.outline.map(([x, y]) => `${f(x)} ${f(y)}`).join('L')}Z`;
  const [hx, hy] = art.hole.pos, hr = art.hole.d / 2;
  const hole = `M${f(hx + hr)} ${hy}A${hr} ${hr} 0 1 0 ${f(hx - hr)} ${hy}A${hr} ${hr} 0 1 0 ${f(hx + hr)} ${hy}Z`;
  return `<path d="${outline}${hole}" fill="#f8f8f5" fill-rule="evenodd"/>` +
    `<path d="${outline}" fill="none" stroke="#b5bac2" stroke-width="0.25"/>`;
}
/* the key ring's hole: plated, a gold ring to its pad's size (board.json's hole.pad), or bare; its inside left empty */
function holeParts(art) {
  const [hx, hy] = art.hole.pos, hr = art.hole.d / 2;
  if (art.hole.plated) {
    const pr = (art.hole.pad ?? art.hole.d + 1) / 2;
    return [`<circle cx="${hx}" cy="${hy}" r="${f((hr + pr) / 2)}" fill="none" stroke="#c9a54b" stroke-width="${f(pr - hr)}" data-ring="1"/>`,
      `<circle cx="${hx}" cy="${hy}" r="${f(hr)}" fill="none" stroke="#b08d36" stroke-width="0.12"/>`];
  }
  return [`<circle cx="${hx}" cy="${hy}" r="${f(hr)}" fill="none" stroke="#b5bac2" stroke-width="0.25"/>`];
}
/* the LEDs: 0603s at 45 degrees (as placed: KiCad -45), the lit ones red with a glow */
function ledParts(art, lit) {
  const glow = [], leds = [];
  for (const [x, y, col, row] of art.leds) {
    const on = lit(col, row);
    if (on) glow.push(`<circle cx="${x}" cy="${y}" r="1.05" fill="#ff3a28" opacity="0.28"/>`);
    leds.push(`<rect x="-0.8" y="-0.4" width="1.6" height="0.8" rx="0.12" transform="translate(${x} ${y}) rotate(45)" ` +
      (on ? 'fill="#ff2e1f" stroke="#c4190d"' : 'fill="#e2ddd1" stroke="#c4bca9"') + ` stroke-width="0.1"${on ? ' data-lit="1"' : ''}/>`);
  }
  return [...glow, ...leds];
}
/* the silkscreen: the D-pad's arrows, A's and B's tiles */
function silkParts() {
  const [dx, dy] = D_PAD, out = [];
  out.push(`<g fill="#17181a">${tri(dx, ARROW_UP, 'up')}${tri(dx, ARROW_DOWN, 'down')}` +
    `${tri(dx - ARROW_SIDE, dy, 'left')}${tri(dx + ARROW_SIDE, dy, 'right')}</g>`);
  for (const [ch, [tx, ty]] of Object.entries(TILES)) {
    out.push(`<rect x="${f(tx - TILE / 2)}" y="${f(ty - TILE / 2)}" width="${TILE}" height="${TILE}" rx="${TILE_R}" fill="#17181a"/>`,
      `<text x="${tx}" y="${f(ty + 0.68)}" font-size="1.9" font-weight="700" font-family="Menlo, ui-monospace, monospace" fill="#f8f8f5" text-anchor="middle">${ch}</text>`);
  }
  return out;
}
/* the switches: body, cap; the one to hold (if any) in blue */
function switchParts(art, hold) {
  const out = [];
  for (const [name, [x, y, rot]] of Object.entries(art.buttons)) {
    const [bw, bh, cw, ch] = switchSize(rot);
    const held = name === hold;
    out.push(`<rect x="${f(x - bw / 2)}" y="${f(y - bh / 2)}" width="${bw}" height="${bh}" rx="0.35" fill="#eceef1" stroke="#a7adb7" stroke-width="0.2"/>`,
      `<rect x="${f(x - cw / 2)}" y="${f(y - ch / 2)}" width="${cw}" height="${ch}" rx="0.75" ` +
      (held ? `fill="${BLUE}" stroke="${BLUE_DARK}" data-held="${name}"` : 'fill="#e8dcc1" stroke="#b5a37f"') + ' stroke-width="0.18"/>');
  }
  return out;
}
/* a switch's body and cap, [w, h] each, for its rotation: also the simulator's, to mark a pressed cap */
export function switchSize(rot) {
  const turned = Math.round(rot) % 180 !== 0;
  return turned ? [SWITCH[1], SWITCH[0], CAP[1], CAP[0]] : [SWITCH[0], SWITCH[1], CAP[0], CAP[1]];
}

/* The simulator's board: everything but the light, no cable, no button marked (the inside of an <svg>, in mm). */
export function boardFaceSvg(art) {
  return [boardPath(art), ...holeParts(art), ...ledParts(art, () => false), ...silkParts(), ...switchParts(art, null)].join('');
}

export function boardSvg(art, hold) {
  const lit = (col, row) => hold === 'down' && ((art.wait[row] >> col) & 1) === 1;
  const out = [];
  /* the cable, under the board's edge */
  const ux = art.usbX, edge = Math.max(...art.outline.map((p) => p[1]));
  out.push(`<rect x="${f(ux - 1.5)}" y="${f(edge + 5)}" width="3" height="9" fill="#5b6270"/>`,
    `<rect x="${f(ux - 4.1)}" y="${f(edge - 0.4)}" width="8.2" height="6.2" rx="1.4" fill="#454a53"/>`,
    `<rect x="${f(ux - 3.2)}" y="${f(edge + 1.3)}" width="6.4" height="0.5" rx="0.25" fill="#6d737d"/>`);
  /* the board, white mask; the hole; the LEDs, the drive's arrow lit */
  out.push(boardPath(art), ...holeParts(art), ...ledParts(art, lit));
  /* the button to hold: a ring under the silkscreen, so B's tile stays readable over it */
  const [bx, by] = art.buttons[hold];
  out.push(`<circle cx="${bx}" cy="${by}" r="3.7" fill="${BLUE}" opacity="0.14"/>`,
    `<circle cx="${bx}" cy="${by}" r="3.7" fill="none" stroke="${BLUE}" stroke-width="0.45"/>`);
  out.push(...silkParts(), ...switchParts(art, hold));
  /* the callout, outside the board */
  const xMax = Math.max(...art.outline.map((p) => p[0]));
  if (hold === 'down') {
    out.push(`<line x1="-1" y1="${by}" x2="${f(bx - 3.8)}" y2="${by}" stroke="currentColor" stroke-width="0.4"/>`,
      `<text x="-1.6" y="${f(by + 0.95)}" font-size="2.7" font-weight="700" font-family="-apple-system, Helvetica, Arial, sans-serif" fill="currentColor" text-anchor="end">Down</text>`);
  } else {
    out.push(`<line x1="${f(bx + 3.8)}" y1="${by}" x2="${f(xMax + 1)}" y2="${by}" stroke="currentColor" stroke-width="0.4"/>`,
      `<text x="${f(xMax + 1.6)}" y="${f(by + 0.95)}" font-size="2.7" font-weight="700" font-family="-apple-system, Helvetica, Arial, sans-serif" fill="currentColor">B</text>`);
  }
  const what = hold === 'down'
    ? 'Down, the bottom of the arrow pad, is marked; the LEDs show the arrow the board lights when its drive is open, pointing at the cable'
    : 'B, the lower of the two round-capped buttons on the right, is marked';
  return `<svg viewBox="-11.5 -1 48 66" data-board="${art.board}" role="img" aria-label="The ${art.name ?? 'KC-USB'}'s front: the key ring's hole at the top, the 144 LEDs, ` +
    `the arrow pad at the bottom left, buttons A and B at the bottom right, the USB cable at the bottom edge. ${what}.">` +
    out.join('') + '</svg>';
}
