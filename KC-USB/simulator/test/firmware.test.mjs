/*
 * The KC-USB firmware (firmware/build/kcusb.elf) on the simulated chip and
 * board. Run: node --test test/   (from simulator/)
 *
 * The picture is decoded from the pins through the board's own wiring
 * (board.json, from KiCad) and compared with the firmware's framebuffer,
 * read from RAM by its ELF symbol: that checks the CPU, TMR0, the scan
 * ISR, the GPIO model, LED_MAP and the routed matrix in one go.
 */
import test from 'node:test';
import assert from 'node:assert/strict';
import { readFileSync } from 'fs';
import { dirname, join } from 'path';
import { fileURLToPath } from 'url';
import { Simulator } from '../src/sim.mjs';
import { IRQ } from '../src/ch592.mjs';
import { CELL_MAH, cellUsedAt, cellVoltageAt } from '../src/board.mjs';
import { BOARD, fw } from '../tools/fw.mjs';

const here = dirname(fileURLToPath(import.meta.url));
const ELF = readFileSync(fw('kcusb.elf'));

/* Diagnostics a correct firmware may produce (everything else fails). */
const EXPECTED = [/^reset: /, /^ROM jump/, /^power-on with the download pin/];

/* Power-on to asleep: Trpor (15 ms), then the start-up code clears .bss and copies .highcode and .data
   from flash at the reset clock (6.4 MHz, R8_FLASH_CFG 0x07: ~88 ms with flash's timing), then main. */
function boot(config = {}) {
  const sim = new Simulator(BOARD, config);
  sim.load(ELF, 'kcusb.elf');
  sim.run(200);
  return sim;
}

/* Make a firmware function hang ("c.j 0", a jump to itself) where it runs: in flash, or in RAM for the
   code the start-up copies there (.highcode: input::poll() since 2026-11-22). Returns the undo; a reset
   copies RAM code from flash again by itself. */
function hangAt(sim, name) {
  const s = sim.chip.symbols.get(name);
  assert.ok(s, name);
  const inRam = s.addr >= 0x20000000;
  const mem = inRam ? sim.chip.ram : sim.chip.flash, at = inRam ? s.addr - 0x20000000 : s.addr;
  const code = mem.slice(at, at + 2);
  mem[at] = 0x01;
  mem[at + 1] = 0xa0; // c.j 0
  return () => mem.set(code, at);
}

function wake(sim) {
  sim.hold(['left', 'a'], 400);
  sim.run(1100); // the KC face's hello (about 0.9 s); the wake reads no cell (since 2026-11-11)
}

function cleanDiagnostics(sim, extra = []) {
  const bad = sim.log.filter(([, m]) => ![...EXPECTED, ...extra].some((re) => re.test(m)));
  assert.deepEqual(bad.map(([t, m]) => `${(t / 1e6).toFixed(1)} ms: ${m}`), []);
}

function sym(sim, name, size = 1) {
  /* a file-static may carry a suffix from LTO (".lto_priv.0"), or have lost it, from one build to the next */
  if (!sim.chip.symbols.has(name)) {
    const base = name.replace(/\.lto_priv\.\d+$/, '');
    for (const k of sim.chip.symbols.keys()) if (k === base || k.startsWith(base + '.')) { name = k; break; }
  }
  const b = sim.chip.peek(name, size);
  assert.ok(b, `symbol ${name}`);
  return size === 1 ? b[0] : b;
}

/* A file-static's name, with the suffix LTO may have added (".lto_priv.0"). */
function symbolLike(sim, name) {
  for (const k of sim.chip.symbols.keys()) if (k === name || k.startsWith(name + '.')) return k;
  assert.fail(`symbol ${name}`);
}

test('boots, parks the matrix and sleeps on a cell', () => {
  const sim = boot();
  assert.equal(sim.chip.state, 'sleep');
  assert.equal(sim.chip.fsys, 16e6, 'HSE / 2');
  for (const [port, bit] of sim.board.lines) {
    const c = sim.chip.pinCfg(port, bit);
    assert.equal(c.mode, 'out', `line P${port}${bit} parked as an output`);
    assert.equal(c.level, 0, `line P${port}${bit} at 0 V`);
  }
  assert.ok(sim.board.chipCurrent() < 2.5e-6, `sleep current ${sim.board.chipCurrent()}`);
  assert.equal(sim.chip.powerPlan & 0x12, 0x12, 'RAM2K and RAM24K kept');
  cleanDiagnostics(sim);
});

test('a single wake button does nothing; Left + A wakes', () => {
  const sim = boot();
  sim.hold(['a'], 200);
  sim.run(100);
  assert.equal(sim.chip.state, 'sleep', 'A alone');
  sim.hold(['left'], 200);
  sim.run(100);
  assert.equal(sim.chip.state, 'sleep', 'Left alone');
  sim.hold(['up', 'down', 'right', 'b'], 200);
  sim.run(100);
  assert.equal(sim.chip.state, 'sleep', 'the other four');
  wake(sim);
  assert.equal(sim.chip.state, 'run');
  cleanDiagnostics(sim);
});

test('asleep, a pressed button that cannot wake the board draws nothing; the pull-ups are back after', () => {
  const sim = boot();
  const idle = sim.board.chipCurrent();
  for (const b of ['up', 'down', 'right', 'b']) {
    sim.press(b, true);
    sim.run(5);
    assert.ok(sim.board.chipCurrent() - idle < 0.2e-6, `${b} pressed: ${(sim.board.chipCurrent() * 1e6).toFixed(1)} uA, idle ${(idle * 1e6).toFixed(1)}`);
    sim.press(b, false);
    sim.run(5);
  }
  // the wake buttons keep their pull-ups: a pressed one is the sleep's price
  sim.press('left', true);
  sim.run(5);
  assert.ok(sim.board.chipCurrent() - idle > 20e-6, 'Left pressed: its pull-up flows');
  sim.press('left', false);
  sim.run(5);
  // what is set while asleep: pull-down on the four, pull-up on the two that wake the board
  for (const [name, b] of Object.entries(sim.board.buttons)) {
    const c = sim.chip.pinCfg(b.port, b.bit);
    const wakes = name === 'left' || name === 'a';
    assert.ok(c.pu === wakes && c.pd === !wakes, `${name} asleep: ${JSON.stringify(c)}`);
  }
  wake(sim);
  for (const b of Object.values(sim.board.buttons)) {
    const c = sim.chip.pinCfg(b.port, b.bit);
    assert.ok(c.pu && !c.pd, `after the wake: pull-up on, pull-down off (${JSON.stringify(c)})`);
  }
  cleanDiagnostics(sim);
});

test('the matrix shows exactly the framebuffer, at the right brightness, without ghosts', () => {
  const sim = boot();
  wake(sim);
  sim.run(100); // the menu's first card, before its name scrolls
  const fb = Array.from(sim.framebuffer());
  const pic = sim.picture(200);
  assert.deepEqual(Array.from(sim.framebuffer()), fb, 'static picture during the window');
  const byLevel = Array.from({ length: 8 }, () => []);
  sim.board.leds.forEach((l, i) => byLevel[fb[l.col * 12 + l.row] & 7].push(pic[i]));
  assert.ok(byLevel[7].length >= 6, 'face has bright pixels');
  const lit = Math.min(...byLevel[7]);
  const dark = Math.max(...byLevel[0]);
  const faintest = Math.min(...byLevel.slice(1).flat());
  assert.ok(dark < faintest / 10, `unlit LEDs stay dark: max ${dark.toFixed(5)} mA vs the faintest lit ${faintest.toFixed(5)} mA`);
  for (let v = 1; v < 7; v++) if (byLevel[v].length) assert.ok(Math.max(...byLevel[v]) < lit, `level ${v} below BR_MAX`);
  cleanDiagnostics(sim);
});

/* Call a firmware function by its symbol, then park the main program in a
   "j ." in spare RAM, interrupts still on: the scan ISR keeps showing
   whatever the call left in the scan lists. */
function callAndPark(sim, name, ...args) {
  const fn = sim.chip.symbols.get(name);
  assert.ok(fn, `symbol ${name}`);
  const park = 0x20005800; // above .bss (about 0x20001c00), below the stack
  sim.chip.ram[park - 0x20000000] = 0x01;
  sim.chip.ram[park - 0x20000000 + 1] = 0xa0; // c.j 0
  const cpu = sim.chip.cpu;
  // never from inside an interrupt: its mret would never come, and the scan would stop (the ISR
  // waits out each lit slot's end since 2026-11-11, so it is often inside one)
  for (let i = 0; i < 100000 && !(cpu.mstatus & 8); i++) sim.run(0.001);
  cpu.x[1] = park; // ra
  cpu.x[2] = (cpu.x[2] - 256) & ~15; // below whatever the interrupted code had on the stack
  args.forEach((v, i) => { cpu.x[10 + i] = v >>> 0; }); // a0, a1, ...: the arguments; a0 holds the result after
  cpu.pc = fn.addr;
  for (let i = 0; i < 2000 && cpu.pc !== park; i++) sim.run(0.01); // an ISR may be running at the end
  assert.equal(cpu.pc, park, `${name} returned`);
}

const peekU16 = (sim, name) => { const b = sym(sim, name, 2); return b[0] | (b[1] << 8); };
const peekU32 = (sim, name) => { const b = sym(sim, name, 4); return (b[0] | (b[1] << 8) | (b[2] << 16) | (b[3] << 24)) >>> 0; };

/* A window over whole frames of one LED: a window cut anywhere holds one of its lights more or fewer (a lone
   LED lights once a frame, every 10 ms: 10 % of a 100 ms window). Q18 step 7d: the RAM a smaller radio ring
   gave back moved the frames' phase, and the 10th pulse fell 0.0 ms past a 100 ms window's end: level 3 read
   0.9 of levels 1 and 2 (the same units). So: find two of the LED's lights in a row (its frame), go to the
   middle of the dark after the second, and take the whole number of frames nearest ms. Returns that length. */
function wholeFrames(sim, led, ms) {
  const STEP = 0.05;
  const lit = () => sim.picture(STEP)[led] > 0;
  const until = (want) => {
    for (let k = 0; k < 2000; k++) if (lit() === want) return sim.nowMs;
    throw new Error(`LED ${led} never ${want ? 'lit' : 'dark'} in 100 ms`);
  };
  until(false);
  const a = until(true);
  until(false);
  const b = until(true);
  const frame = b - a;
  sim.run(frame / 2 - (sim.nowMs - b));  // its light lasts 0.7 ms at most: the middle of the dark
  return Math.max(1, Math.round(ms / frame)) * frame;
}

/* Show a picture through display::flush(), then measure each LED's light
   (average mA) over ms; the unit the flush chose comes along. alignLed: over
   whole frames of that LED (wholeFrames()). */
function showPicture(sim, pixels, ms = 100, alignLed = -1) {
  const fb = sim.chip.symbols.get('_ZN7display2fbE').addr - 0x20000000;
  sim.chip.ram.fill(0, fb, fb + 144);
  for (const [x, y, v] of pixels) sim.chip.ram[fb + x * 12 + y] = v;
  // at full light, whatever fade the parked program was in (the menu's fade-in follows the face)
  const fade = sim.chip.symbols.get([...sim.chip.symbols.keys()].find((k) => k.startsWith('_ZN7displayL7fadeNowE'))).addr - 0x20000000;
  sim.chip.ram[fade] = 0; sim.chip.ram[fade + 1] = 1;
  callAndPark(sim, '_ZN7display5flushEv');
  sim.run(25);
  if (alignLed >= 0) ms = wholeFrames(sim, alignLed, ms);
  return { pic: sim.picture(ms), unit: peekU16(sim, '_ZN7displayL10lastUnitQ8E') };
}
const ledAt = (sim, x, y) => sim.board.leds.findIndex((l) => l.col === x && l.row === y);
/* The ladder, from firmware/src/board.h (LEVEL_UNITS: on-time units per level, 0..7). */
const BOARD_H = readFileSync(join(here, '..', '..', 'firmware', 'src', 'board.h'), 'utf8');
const UNITS = JSON.parse('[' + /#define LEVEL_UNITS \{([^}]*)\}/.exec(BOARD_H)[1] + ']');
const FULL = UNITS[7];

test('the 8 levels give the lights of board.h LEVEL_UNITS, through display::flush()', () => {
  const sim = boot();
  // the binary's own table is board.h's (a stale build fails here)
  const g = sim.chip.symbols.get([...sim.chip.symbols.keys()].find((k) => k.startsWith('_ZN7displayL5GAMMAE'))); // LTO may add a .lto_priv suffix
  assert.ok(g, 'symbol display::GAMMA');
  const bytes = sim.chip.flash.subarray(g.addr, g.addr + 16);
  assert.deepEqual(Array.from({ length: 8 }, (_, i) => bytes[2 * i] | (bytes[2 * i + 1] << 8)), UNITS, 'GAMMA in the ELF');
  wake(sim);
  sim.run(100);
  const led = ledAt(sim, 5, 5);
  const lone = showPicture(sim, [[5, 5, 7]], 100, led);
  const perUnit = lone.pic[led] / lone.unit / FULL;
  const tick = 256 / lone.unit; // one timer tick, in units: about 1/21
  const light = [0];
  for (let v = 1; v <= 7; v++) {
    const { pic, unit } = showPicture(sim, [[5, 5, v]], 100, led);
    const rel = pic[led] / unit / perUnit;
    light.push(rel);
    // 6 %, and 2 ticks: the faintest light is a pulse of about 21 ticks
    assert.ok(Math.abs(rel - UNITS[v]) < 0.06 * UNITS[v] + 2 * tick, `level ${v}: ${rel.toFixed(2)} units, want ${UNITS[v]}`);
    for (let i = 0; i < pic.length; i++) if (i !== led) assert.ok(pic[i] < pic[led] / 50 + 1e-6, `LED ${sim.board.leds[i].ref} dark`);
  }
  // names that share units share the light; the distinct lights are at least 4x apart (the eye
  // can't tell a 2x step on the real LEDs, 2026-11-11)
  for (let v = 2; v <= 7; v++) {
    if (UNITS[v] === UNITS[v - 1]) assert.ok(Math.abs(light[v] / light[v - 1] - 1) < 0.01, `levels ${v - 1} and ${v}: the same light`);
    else {
      assert.ok(UNITS[v] >= 4 * UNITS[v - 1], `board.h: level ${v} at least 4x level ${v - 1}`);
      // the same 2-tick slack as each level above: a 1-unit pulse is ~21 ticks, and a code layout can
      // move it by a few cycles (2026-11-21: 1.13 units after the eight games went; the 1-unit light
      // went anyway, 2026-11-21)
      assert.ok(light[v] / light[v - 1] > 0.9 * UNITS[v] / (UNITS[v - 1] + 2 * tick), `levels ${v - 1} -> ${v}: ${(light[v] / light[v - 1]).toFixed(2)}x, want ${UNITS[v] / UNITS[v - 1]}x`);
    }
  }
  cleanDiagnostics(sim);
});

test('a pixel looks the same however many LEDs share its line', () => {
  const sim = boot();
  wake(sim);
  sim.run(100);
  const led = ledAt(sim, 5, 5);
  // (5,5)'s anode is line 6: (5, 0..5) and (6, 7..11) share it
  const lineOf = (lv) => {
    const line = [];
    for (let y = 0; y <= 5; y++) line.push([5, y, lv]);
    for (let y = 7; y < 12; y++) line.push([6, y, lv]);
    return line;
  };
  // BR_MID: a dim plane, never cut to fit the line's window
  let lone = showPicture(sim, [[5, 5, 4]], 100, led), busy = showPicture(sim, lineOf(4), 100, led);
  const ratio = (busy.pic[led] / busy.unit) / (lone.pic[led] / lone.unit);
  assert.ok(ratio > 0.9 && ratio < 1.1, `per unit, 11 on the line vs alone: ${ratio.toFixed(3)}`);
  // BR_MAX: 11 on one line don't fit its 769 us, so they are cut (display.cpp
  // LINE_TICKS), but each still gets more than 80 us of a lone LED's light a
  // frame: where a lone LED already looks full (board.h)
  lone = showPicture(sim, [[5, 5, 7]], 100, led);
  busy = showPicture(sim, lineOf(7), 100, led);
  const cut = (busy.pic[led] / busy.unit) / (lone.pic[led] / lone.unit);
  assert.ok(cut < 0.5 && cut * 673 > 80, `11 at BR_MAX on the line vs alone: ${cut.toFixed(3)}`);
  // a full screen: even, and held only by each line's window (no current cap since 2026-11-15):
  // about 34 mA, the most the matrix draws
  const all = [];
  for (let x = 0; x < 12; x++) for (let y = 0; y < 12; y++) all.push([x, y, 7]);
  const full = showPicture(sim, all, 200);
  const lo = Math.min(...full.pic), hi = Math.max(...full.pic);
  assert.ok(hi < lo * 1.25, `full screen ${lo.toFixed(3)}..${hi.toFixed(3)} mA`);
  const total = full.pic.reduce((a, b) => a + b, 0);
  assert.ok(total > 25 && total < 34 * 1.15, `full screen draws ${total.toFixed(2)} mA (about 34)`);
  cleanDiagnostics(sim);
});

test('the scan keeps 100 frames a second, sparse or busy', () => {
  const sim = boot();
  wake(sim);
  sim.run(100);
  for (const pixels of [[[5, 5, 7]], Array.from({ length: 144 }, (_, i) => [i / 12 | 0, i % 12, i % 8])]) {
    showPicture(sim, pixels, 10);
    const f0 = peekU32(sim, '_ZN7displayL10frameCountE'), t0 = sim.nowMs;
    sim.run(1000);
    const fps = (peekU32(sim, '_ZN7displayL10frameCountE') - f0) / ((sim.nowMs - t0) / 1000);
    assert.ok(Math.abs(fps - 100) < 2.5, `${pixels.length} pixels: ${fps.toFixed(1)} frames/s`);
  }
  cleanDiagnostics(sim);
});

/* With flash's real timing (2026-11-13) the menu idles ~40 % (84 % when flash code took one cycle an
   instruction): every wake runs input::poll() from flash, and its millis() a 64-bit divide (__udivdi3). */
test('the core idles between interrupts', () => {
  const sim = boot();
  wake(sim);
  sim.run(2000);
  let waiting = 0, n = 0;
  for (let i = 0; i < 2000; i++) { sim.run(0.25); n++; if (sim.chip.cpu.waiting) waiting++; }
  assert.ok(waiting / n > 0.3, `in WFI ${(100 * waiting / n).toFixed(0)}% of the samples in the menu`);
  cleanDiagnostics(sim);
});

/* The main loop's pass comes at the first interrupt HW_IDLE_US (2 ms) or more after the last (hw.h; 1 ms until
   Q18 step 7b, 2026-11-28): the menu standing still makes ~430 passes a second, none closer than 2 ms. Timed at
   hw::idle()'s return, where a pass starts (its 2 ms count from there: two passes' entries come closer when a long
   pass, a redraw, is followed by a short one). */
test('the main loop makes a pass every 2-3 ms', () => {
  const sim = boot();
  wake(sim);
  sim.run(2000);
  const chip = sim.chip, cpu = chip.cpu, idle = chip.symbols.get('_ZN2hw4idleEv').addr & ~1;
  const at = [], fetch16 = chip.fetch16.bind(chip);
  let ret = null;
  chip.fetch16 = (a) => {
    if (a === cpu.pc) {
      if (a === idle) ret = cpu.x[1] >>> 0;
      else if (a === ret) { at.push(chip.nowNs() / 1e6); ret = null; }
    }
    return fetch16(a);
  };
  sim.run(1000);
  chip.fetch16 = fetch16;
  const gaps = at.slice(1).map((t, i) => t - at[i]).sort((a, b) => a - b);
  const min = gaps[0], median = gaps[gaps.length >> 1];
  assert.ok(at.length >= 300 && at.length <= 500, `${at.length} passes in 1 s on the menu`);
  assert.ok(min >= 2.0, `the closest passes ${min.toFixed(3)} ms apart`);
  assert.ok(median < 2.6, `half of them over ${median.toFixed(3)} ms apart (a pass that redraws makes one gap longer)`);
  cleanDiagnostics(sim);
});

/* The median frequency of the piezo's first edges after an index. */
function firstPitch(sim, from, edges = 40) {
  const ev = sim.board.audio.slice(from);
  const t = [];
  for (let i = 0; i < ev.length; i += 2) t.push(ev[i]);
  const halves = [];
  for (let i = 1; i < Math.min(t.length, edges); i++) halves.push(t[i] - t[i - 1]);
  halves.sort((a, b) => a - b);
  return { f: 1e9 / (2 * halves[halves.length >> 1]), edges: t.length };
}

test('menu: Right and Left step through the games with a click at 3.8 kHz; A plays', () => {
  const sim = boot();
  wake(sim);
  sim.run(700);
  const sel = () => sym(sim, '_ZN4menuL8selectedE');
  const n = sim.chip.peek('_ZN6engine8numGamesEv') ? null : null; // (count comes from the wrap below)
  const first = sel();
  const audioFrom = sim.board.audio.length;
  sim.tap('right', 80, 200);
  const click = firstPitch(sim, audioFrom, 20);
  assert.ok(Math.abs(click.f - 3800) < 3800 * 0.02, `click ${click.f.toFixed(0)} Hz`);
  assert.equal(sel(), first + 1, 'next game');
  sim.tap('left', 80, 200);
  assert.equal(sel(), first, 'back');
  sim.tap('left', 80, 200);
  assert.ok(sel() > first, 'Left from the first wraps to the last');
  sim.tap('right', 80, 200);
  sim.tap('a', 80, 600);
  assert.equal(sym(sim, '_ZN4menuL8selectedE'), first, 'A plays the game shown');
  void n;
  cleanDiagnostics(sim);
});

test('the debug interface (factory default) keeps the piezo silent', () => {
  const sim = boot({ debugEn: true });
  wake(sim);
  sim.run(700);
  sim.tap('right', 80, 300);
  sim.tap('a', 80, 300);
  assert.equal(sim.board.audio.length, 0);
  cleanDiagnostics(sim);
});

test('launching saves the last game in DataFlash, from RAM-only flash code; a power cycle keeps it', () => {
  const sim = boot();
  wake(sim);
  sim.run(700);
  sim.tap('right');
  sim.tap('right');
  const chosen = sym(sim, '_ZN4menuL8selectedE');
  sim.tap('a', 80, 400);
  // a valid record (128 bytes): magic "KC" 0x4B43, layout 2, lastGame
  const df = sim.dataFlash();
  let found = -1;
  for (let i = 0; i < 4096; i += 128) if (df[i] === 0x43 && df[i + 1] === 0x4b && df[i + 2] === 2 && df[i + 3] === chosen) found = i;
  assert.ok(found >= 0, 'a record with the chosen game');
  // power cycle: cell out long enough for the bulk capacitor to drain
  sim.board.setCell(false);
  sim.run(30000, 10);
  assert.equal(sim.chip.state, 'off');
  sim.board.setCell(true);
  sim.run(200);  // the start takes 146 ms: the radio (2026-11-15) and the library's scan of the stock game files (2026-11-25)
  assert.equal(sim.chip.state, 'sleep', 'boots and sleeps again');
  assert.equal(sim.chip.resetFlag, 1, 'real power-on reset');
  wake(sim);
  sim.run(200);
  assert.equal(sym(sim, '_ZN4menuL8selectedE'), chosen, 'menu starts at the saved game');
  // pulled while a game runs, the chip reads its buttons on the way down
  // from 2.0 V to the 1.5 V reset: undefined levels, as on the real chip
  cleanDiagnostics(sim, [/reads 1\.\d+ V, between VIL and VIH/]);
});

test('pulling the cell for 5 s while asleep loses nothing (the bulk capacitor)', () => {
  const sim = boot();
  const keep = sim.chip.ram.slice(0, 0x6000);
  sim.board.setCell(false);
  sim.run(5000, 10);
  assert.equal(sim.chip.state, 'sleep');
  sim.board.setCell(true);
  sim.run(10);
  assert.deepEqual(sim.chip.ram.slice(0, 0x6000), keep, 'RAM intact');
  wake(sim);
  assert.equal(sim.chip.state, 'run');
  cleanDiagnostics(sim);
});

test('B + USB: the ROM bootloader, asleep, awake and at power-on', () => {
  // asleep
  let sim = boot();
  sim.press('b', true);
  sim.run(50);
  sim.board.setUsb(true);
  sim.run(50);
  assert.equal(sim.chip.state, 'bootloader', 'asleep');
  // awake, in the menu
  sim = boot();
  wake(sim);
  sim.run(300);
  sim.press('b', true);
  sim.run(50);
  sim.board.setUsb(true);
  sim.run(50);
  assert.equal(sim.chip.state, 'bootloader', 'awake');
  // power-on: no cell, B held, plug in
  sim = new Simulator(BOARD);
  sim.load(ELF, 'kcusb.elf');
  sim.board.setCell(false);
  sim.run(10);
  sim.press('b', true);
  sim.board.setUsb(true);
  sim.run(50);
  assert.equal(sim.chip.state, 'bootloader', 'power-on (ROM)');
  cleanDiagnostics(sim);
});

/* 2026-11-23: the jump fits one bootloader build; the firmware checks the fingerprint
   (hw::romBootloaderFits) against kc_rom_boot_sum, 0 until 2.30's is measured (then every one fits). */
test('B + USB with another ROM bootloader: no jump once its fingerprint is set, a cross, the board carries on', () => {
  const sim = boot({ romBoot: 'other' });
  const s = sim.chip.symbols.get('kc_rom_boot_sum');
  assert.ok(s && s.addr < 0x80000, 'kc_rom_boot_sum in flash');
  const armed = (sim.chip.flash[s.addr] | sim.chip.flash[s.addr + 1] | sim.chip.flash[s.addr + 2] | sim.chip.flash[s.addr + 3]) !== 0;
  wake(sim);
  sim.run(300);
  sim.press('b', true);
  sim.run(50);
  sim.board.setUsb(true);
  if (!armed) {
    sim.run(50);
    assert.equal(sim.chip.state, 'bootloader', 'fingerprint not measured yet: every bootloader fits');
    cleanDiagnostics(sim);
    return;
  }
  sim.run(300);
  assert.equal(sim.chip.state, 'run', 'no jump');
  const fb = Array.from(sim.framebuffer());
  for (let i = 2; i <= 9; i++) {
    assert.equal(fb[i * 12 + i], 7, `the cross at (${i}, ${i})`);
    assert.equal(fb[i * 12 + 11 - i], 7, `the cross at (${11 - i}, ${i})`);
  }
  sim.press('b', false);
  sim.run(2000);
  assert.equal(sim.chip.state, 'run', 'the board carries on');
  assert.notEqual(Array.from(sim.framebuffer()).join(''), fb.join(''), 'the cross has gone');
  cleanDiagnostics(sim);
});

test('USB without B wakes the board and it stays awake', () => {
  const sim = boot();
  sim.board.setUsb(true);
  sim.run(1000);
  assert.equal(sim.chip.state, 'run');
  cleanDiagnostics(sim);
});

test('a hung main loop is reset by the watchdog after about 2.1 s', () => {
  const sim = boot();
  wake(sim);
  sim.run(800);
  // patch input::poll() to "j ." so the firmware hangs where it would
  hangAt(sim, '_ZN5input4pollEv');
  const t0 = sim.nowMs;
  let resetAt = null;
  sim.onDiag = (m, t) => { if (/watchdog/.test(m)) resetAt = t / 1e6; };
  sim.run(3500);
  assert.ok(resetAt !== null, 'watchdog reset');
  const dt = resetAt - t0;
  assert.ok(dt > 1500 && dt < 2300, `reset after ${dt.toFixed(0)} ms (8-bit count of Fsys/131072: 2.1 s)`);
  assert.equal(sim.chip.resetFlag, 2, 'reset flag WTR');
  // a hang is not the board switching itself off: no sleep, no greeting, the menu, and one reset counted
  assert.equal(sim.chip.state, 'run', 'awake after the reset');
  assert.equal(sim.chip.peek(symbolLike(sim, '_ZN4saveL3curE'), 128)[108], 1, 'one watchdog reset in the saved record');
  assert.equal(sym(sim, '_ZN4menuL6screenE'), 0, 'in the menu, on the games');
  cleanDiagnostics(sim);
});

test('the menu sleeps by itself after 15 s idle (the default), and Left + A brings it back', () => {
  const sim = boot();
  wake(sim);
  sim.tap('right', 80, 150);
  sim.run(13000, 5);
  assert.equal(sim.chip.state, 'run', 'awake at 13 s');
  sim.run(4000, 5);
  assert.equal(sim.chip.state, 'sleep');
  wake(sim);
  assert.equal(sim.chip.state, 'run');
  cleanDiagnostics(sim);
});

test('a wake nobody follows up sleeps again after 5 s; one press and the usual sleep time (15 s) counts', () => {
  const sim = boot();
  wake(sim);
  sim.run(3500, 5);
  assert.equal(sim.chip.state, 'run', 'left alone: still awake 3.5 s after the hello');
  sim.run(3000, 5);
  assert.equal(sim.chip.state, 'sleep', 'asleep again 5 s after the hello (+ the goodbye)');
  wake(sim);
  sim.run(2000, 5);
  sim.tap('up', 80, 150);
  sim.run(12000, 5);
  assert.equal(sim.chip.state, 'run', 'a press in those 5 s: awake 12 s after it');
  sim.run(5000, 5);
  assert.equal(sim.chip.state, 'sleep', 'and asleep after the sleep time');
  cleanDiagnostics(sim);
});

test('the menu left alone on the cell dims to half after 5 s; a press brings it back', () => {
  const sim = boot();
  wake(sim);
  sim.tap('up', 80, 500); // a touch: the sleep time counts, not the 5 s after a wake; the record's text starts
  sim.run(3000); // ...and is gone by now
  const fade = () => peekU16(sim, '_ZN7displayL7fadeNowE');
  assert.equal(fade(), 256, 'full 3.5 s after the touch');
  const full = sim.picture(300).reduce((a, b) => a + b, 0);
  sim.run(2500);
  assert.equal(fade(), 128, 'half 6 s after it');
  const dim = sim.picture(300).reduce((a, b) => a + b, 0);
  assert.ok(dim > full * 0.4 && dim < full * 0.6, `the LEDs' current halves: ${full.toFixed(2)} -> ${dim.toFixed(2)} mA`);
  sim.press('down', true);
  sim.run(60);
  assert.equal(fade(), 256, 'a press: full at once');
  sim.press('down', false);
  cleanDiagnostics(sim);
});

test('the wake chord must stay down about 300 ms', () => {
  const sim = boot();
  sim.hold(['left', 'a'], 150);
  sim.run(300);
  assert.equal(sim.chip.state, 'sleep', 'a 150 ms squeeze');
  sim.hold(['left', 'a'], 250);
  sim.run(300);
  assert.equal(sim.chip.state, 'sleep', 'a 250 ms squeeze');
  wake(sim);
  assert.equal(sim.chip.state, 'run', '400 ms wakes it');
  cleanDiagnostics(sim);
});

test('VBUS sense reads low unplugged and high plugged, with the board divider', () => {
  const sim = boot();
  assert.equal(sim.chip.pinLevel('b', 12), 0);
  sim.board.setUsb(true);
  assert.equal(sim.chip.pinLevel('b', 12), 1);
  // the firmware leaves PB12 without pulls: a pull-up would fight R3
  const c = sim.chip.pinCfg('b', 12);
  assert.equal(c.pu, false);
  cleanDiagnostics(sim);
});

test('the wake lights no load to read the cell (nothing does: the BATTERY card is gone)', () => {
  // until 2026-11-11 it lit line L1's 12 LEDs for 0.7 ms at every wake, seen as a flash of the
  // first column; since 2026-11-15 no load test is left anywhere in the stock firmware
  const sim = boot();
  sim.press('left', true);
  sim.press('a', true);
  let loadUs = 0;
  for (let i = 0; i < 20000; i++) { // 0.4 s in 20 us steps: the chord is confirmed after 0.3 s
    sim.run(0.02, 0.02);
    if (sim.board.totalLedMa > 30) loadUs += 20;
  }
  sim.press('left', false);
  sim.press('a', false);
  assert.equal(loadUs, 0, `a load of ${loadUs} us at the wake`);
  sim.run(1100);
  cleanDiagnostics(sim);
});

/* Launch a game: Right to it, A, and wait out the launch. */
function launch(sim, game) {
  for (let i = 0; i < game; i++) sim.tap('right', 80, 150);
  assert.equal(sym(sim, '_ZN4menuL8selectedE'), game);
  sim.tap('a', 80, 1000);
}

/* The pictures the framebuffer holds over ms, sampled every 3 ms. One sample can land between a game's
   clear and the rest of its drawing, and at a fixed phase every sample can (2026-11-15: BLOCKS read as its
   ghost alone, before and after, so "the game moves" failed on a game that moved). */
function pictures(sim, ms = 120) {
  const seen = new Set();
  for (let t = 0; t < ms; t += 3) { seen.add(Array.from(sim.framebuffer()).join('')); sim.run(3); }
  return seen;
}
const anyNew = (after, before) => [...after].some((p) => !before.has(p));

test('a game runs on the chip, and only a held B + A leaves it', () => {
  const sim = boot();
  wake(sim);
  sim.run(700);
  launch(sim, 2);
  const sel = () => sym(sim, '_ZN4menuL8selectedE');
  const before = pictures(sim);
  sim.run(1500);
  assert.ok(anyNew(pictures(sim), before), 'the game moves');
  sim.hold(['left', 'a'], 2000);
  sim.run(100);
  sim.tap('right', 80, 300);
  assert.equal(sel(), 2, 'Left + A held 2 s stays in the game');
  sim.hold(['b', 'a'], 1000);
  sim.run(100);
  // let go before the bar was full: the game is paused, its picture frozen and dimmed with the pause mark
  const paused = Array.from(sim.framebuffer());
  sim.run(500);
  assert.deepEqual(Array.from(sim.framebuffer()), paused, 'B + A held 1 s: paused, the picture stays');
  assert.equal(paused[4 * 12 + 3], 7, 'the pause mark');
  sim.tap('right', 80, 300); // any press resumes (and doesn't reach the game)
  assert.equal(sel(), 2, 'a resuming press stays in the game');
  assert.ok(anyNew(pictures(sim), new Set([paused.join('')])), 'the game runs again');
  sim.hold(['b', 'a'], 1500);
  sim.run(400);
  sim.tap('right', 80, 300);
  assert.equal(sel(), 3, 'B + A held 1.5 s is back in the menu');
  cleanDiagnostics(sim);
});

test('cards one after another share the game pool, and the stack stays far from the variables', () => {
  /* The games keep their RAM in one pool (engine.h), zeroed when another card starts: LANTERN,
     then LEAP (the largest) over it, LANTERN again over LEAP's, then SNAKE. Each must run. Then
     the stack's high-water mark (stack.h): the firmware paints the free RAM at power-on. */
  const sim = boot();
  wake(sim);
  sim.run(700);
  const selAddr = sim.chip.symbols.get('_ZN4menuL8selectedE').addr - 0x20000000;
  for (const [name, idx] of [['LANTERN', 16], ['LEAP', 14], ['LANTERN', 16], ['SNAKE', 1]]) {
    sim.chip.ram[selAddr] = idx - 1;
    sim.tap('right', 80, 300);
    assert.equal(sym(sim, '_ZN4menuL8selectedE'), idx, `the menu on ${name}`);
    sim.tap('a', 80, 1200);
    const before = Array.from(sim.framebuffer());
    for (const b of ['up', 'right', 'a', 'down', 'left']) sim.tap(b, 120, 250);
    assert.notDeepEqual(Array.from(sim.framebuffer()), before, `${name} runs`);
    sim.hold(['b', 'a'], 1500);
    sim.run(400);
    assert.equal(sym(sim, '_ZN4menuL8selectedE'), idx, `out of ${name}, back in the menu`);
  }
  const st = sim.stack();
  assert.ok(st, 'the firmware painted the stack');
  assert.ok(st.used < 3072, `the stack's deepest: ${st.used} B`);
  /* 3 KB spare (it was 4 KB until 2026-11-15: the radio is in the standard image now, and LANTERN's
     light runs from RAM; the stack itself is no deeper) */
  assert.ok(st.room > 3072, `RAM the stack never reached: ${st.room} B`);
  console.log(`  stack: ${st.used} B used of ${st.size}, ${st.room} B never reached`);
  cleanDiagnostics(sim);
});

test('a game paused, then B + A held again, leaves from the pause', () => {
  const sim = boot();
  wake(sim);
  sim.run(700);
  launch(sim, 2);
  sim.run(500);
  sim.hold(['b', 'a'], 600);
  sim.run(500);
  sim.hold(['b', 'a'], 1500);
  sim.run(400);
  sim.tap('right', 80, 300);
  assert.equal(sym(sim, '_ZN4menuL8selectedE'), 3, 'out of the pause, in the menu');
  cleanDiagnostics(sim);
});

/* The pause's mark: two full bars on a dark patch. */
const pauseMark = (sim) => {
  const fb = sim.framebuffer();
  for (const x of [4, 5, 7, 8]) for (let y = 3; y <= 8; y++) if (fb[x * 12 + y] !== 7) return false;
  for (const x of [3, 6, 9]) for (let y = 2; y <= 9; y++) if (fb[x * 12 + y] !== 0) return false;
  return true;
};
const pauseByHand = (sim) => { // B, then A; let go of A, then B: as a hand does it
  sim.press('b', true); sim.run(60); sim.press('a', true); sim.run(500);
  sim.press('a', false); sim.run(80); sim.press('b', false);
};

test('a press resumes a pause, long or short, and the round goes on (no goodbye)', () => {
  for (const [game, waitMs] of [[0, 1000], [10, 1000], [2, 20000], [5, 20000]]) {
    const sim = boot();
    wake(sim);
    sim.run(700);
    launch(sim, game);
    sim.run(500);
    pauseByHand(sim);
    sim.run(waitMs);
    assert.ok(pauseMark(sim), `game ${game}: paused`);
    sim.tap('right', 100, 1500);
    assert.equal(sim.chip.state, 'run', `game ${game}, paused ${waitMs} ms: still awake 1.5 s after the resume`);
    assert.ok(!pauseMark(sim), `game ${game}: resumed`);
    sim.hold(['b', 'a'], 1500); // still in the round: B + A leaves it to the menu
    sim.run(400);
    sim.tap('right', 80, 300);
    assert.equal(sym(sim, '_ZN4menuL8selectedE'), game + 1, `game ${game}: it was the round that B + A left`);
    cleanDiagnostics(sim);
  }
});

test('a pause left alone sleeps on a cell, and Left + A wakes it back into the pause with its tune held', () => {
  const sim = boot();
  wake(sim);
  sim.run(700);
  launch(sim, 10); // PINBALL (card 10 since the groups, 2026-11-21): its tune plays through the round
  sim.run(1000);
  assert.equal(sym(sim, '_ZN5soundL3mOnE.lto_priv.0'), 1, 'a tune playing');
  pauseByHand(sim);
  sim.run(1000);
  assert.ok(pauseMark(sim), 'paused');
  /* where the tune stands: its next byte and the ticks left in its note */
  const word = (name) => { const b = sym(sim, name, 4); return (b[0] | b[1] << 8 | b[2] << 16 | b[3] << 24) >>> 0; };
  const ticks = () => `${word('_ZN5soundL2mPE')}:${word('_ZN5soundL5mLeftE')}`;
  const tune = ticks();
  sim.run(61000);
  assert.equal(sim.chip.state, 'sleep', '60 s untouched in the pause: asleep');
  wake(sim);
  assert.equal(sim.chip.state, 'run');
  assert.ok(pauseMark(sim), 'woken: the pause again, not the menu');
  assert.equal(ticks(), tune, "the tune's clock where it stood");
  assert.equal(sym(sim, '_ZN5soundL5mHeldE'), 1, 'and still held');
  sim.tap('right', 100, 1500);
  assert.equal(sim.chip.state, 'run');
  assert.ok(!pauseMark(sim), 'a press resumes it');
  assert.notEqual(ticks(), tune, 'and the tune goes on');
  sim.hold(['b', 'a'], 1500);
  sim.run(400);
  sim.tap('right', 80, 300);
  assert.equal(sym(sim, '_ZN4menuL8selectedE'), 11, 'the same round: B + A leaves it');
  cleanDiagnostics(sim);
});

test('the menu sleeps 15 s after the last touch, even when the round ends by itself first', () => {
  const sim = boot();
  wake(sim);
  sim.run(700);
  launch(sim, 12); // ECHO (card 12 since the groups): untouched, the round ends by itself in a few seconds
  const t0 = sim.nowMs; // the launching A was the last touch (its release, 1 s ago)
  while (sim.chip.state !== 'sleep' && sim.nowMs - t0 < 60000) sim.run(250);
  const after = sim.nowMs - t0 + 1000;
  assert.equal(sim.chip.state, 'sleep');
  assert.ok(after >= 15000 && after < 18000, `asleep ${after} ms after the last touch`);
  cleanDiagnostics(sim);
});

/* The factory self-test: Up alone held as the chip starts (Up + Down before 2026-11-24). */
function powerOn(held, config = {}) {
  const sim = new Simulator(BOARD, config);
  for (const b of held) sim.press(b, true);
  sim.load(ELF, 'kcusb.elf');
  return sim;
}

const allAt = (sim, v) => Array.from(sim.framebuffer()).every((x) => x === v);

/* The scroller's font (firmware/src/font_data.h): each glyph's columns, bit 0 the top row (row 2). */
const FONT = (() => {
  const src = readFileSync(join(here, '../../firmware/src/font_data.h'), 'utf8');
  const arrays = {};
  for (const m of src.matchAll(/static const unsigned char (c_\w+)\[\] PROGMEM =\s*\{([^}]*)\}/g)) {
    const v = m[2].split(',').map((x) => parseInt(x.trim()));
    arrays[m[1]] = v.slice(1, 1 + v[0]);
  }
  const table = /const char_table\[\][^{]*\{([^}]*)\}/.exec(src)[1].split(',').map((x) => x.trim()).filter(Boolean);
  const font = {};
  table.forEach((name, i) => { font[String.fromCharCode(0x20 + i)] = arrays[name]; });
  return font;
})();

/* Read a scroll off the matrix: each time the picture shifts, the column fed in at the right edge;
   then the columns back into text (glyph + one blank column each), over the characters in `chars`. */
function readScroll(sim, ms, chars) {
  const H = 12, W = 12;
  const col = (fb, x) => { let b = 0; for (let r = 0; r < 7; r++) if (fb[x * H + 2 + r]) b |= 1 << r; return b; };
  const cols = [];
  for (let t = 0; t < 2000 && !allAt(sim, 0); t += 10) sim.run(10);  // RAM before the start, then dark
  let prev = Array.from(sim.framebuffer());  // the last whole frame (a sample can land mid-shift)
  for (let t = 0; t < ms; t += 10) {
    sim.run(10);
    const fb = Array.from(sim.framebuffer());
    let shifted = true;
    for (let i = 0; i < (W - 1) * H && shifted; i++) shifted = fb[i] === prev[i + H];
    if (shifted && fb.join() !== prev.join()) { cols.push(col(fb, W - 1)); prev = fb; }
  }
  while (cols.length && cols[0] === 0) cols.shift();
  while (cols.length && cols[cols.length - 1] === 0) cols.pop();
  const decode = (i) => {
    if (i >= cols.length) return '';
    for (const c of chars) {
      const g = FONT[c];
      const n = g.length;
      if (g.every((b, k) => cols[i + k] === b) && (i + n >= cols.length || cols[i + n] === 0)) {
        const rest = decode(i + n + 1);
        if (rest !== null) return c + rest;
      }
    }
    return null;
  };
  return decode(0);
}

test('the self-test first scrolls the firmware ID and the board ID, as INFO gives them; a new press skips it', () => {
  let sim = powerOn(['up']);
  const text = readScroll(sim, 15000, '0123456789ABCDEFWI -');
  assert.match(text ?? '(unreadable)', /^FW ([0-9A-F]{8}|-) ID 5349 4D4B 4355 5342$/, 'image sum, then the chip\'s UID ("SIMKCUSB") in fours');
  assert.ok(allAt(sim, 7), 'then the button test: Up still held, all on');
  sim.press('up', false);
  sim.run(60);
  assert.ok(allAt(sim, 0), 'let go: all off');
  cleanDiagnostics(sim, [/between VIL and VIH/]);

  sim = powerOn(['up']);
  sim.run(1000);
  assert.ok(!allAt(sim, 0) && !allAt(sim, 7), 'scrolling, Up still held');
  sim.press('up', false);
  sim.run(300);
  assert.ok(!allAt(sim, 0), 'letting Up go does not skip it');
  sim.tap('down', 100, 0);
  sim.run(60);
  assert.ok(allAt(sim, 0), 'a press skips it: the button test, dark');
  sim.press('right', true);
  sim.run(40);
  assert.ok(allAt(sim, 7), 'and a button lights all');
  cleanDiagnostics(sim, [/between VIL and VIH/]);
});

/* Past the IDs' scroll: a press skips it (Up held from the start doesn't). */
function skipIds(sim) {
  sim.run(300);
  sim.tap('down', 60, 0);
  sim.run(60);
}

test('Up held at power-on starts the factory self-test: every LED on while any button is down', () => {
  const sim = powerOn(['up']);
  skipIds(sim);
  assert.equal(sim.chip.state, 'run', 'awake, not asleep');
  assert.ok(allAt(sim, 7), 'Up still held: every LED at full level');
  const lit = sim.picture(30);
  assert.equal(lit.filter((mA) => mA > 0.02).length, 144, 'all 144 lit on the board');
  sim.press('up', false);
  sim.run(60);
  assert.ok(allAt(sim, 0), 'let go: all off');
  assert.ok(sim.picture(30).every((mA) => mA < 0.005), 'dark on the board');
  for (const b of ['up', 'down', 'left', 'right', 'b', 'a']) {
    sim.press(b, true);
    sim.run(40);
    assert.ok(allAt(sim, 7), `${b} down: all on`);
    sim.press(b, false);
    sim.run(40);
    assert.ok(allAt(sim, 0), `${b} let go: all off`);
  }
  sim.press('left', true);
  sim.press('a', true);
  sim.run(200);
  assert.ok(allAt(sim, 7), 'two at once: all on');
  sim.press('left', false);
  sim.press('a', false);
  sim.press('b', true);
  sim.press('a', true);
  sim.run(3000);
  assert.ok(allAt(sim, 7), 'B + A held 3 s: still all on, it is not the exit here');
  sim.press('b', false);
  sim.press('a', false);
  sim.run(60);
  assert.ok(allAt(sim, 0), 'and off again');
  assert.equal(sim.chip.state, 'run', 'still in the self-test');
  cleanDiagnostics(sim, [/between VIL and VIH/]);
});

test('the self-test ends a minute after the last press; on a cell the board then sleeps', () => {
  const sim = powerOn(['up']);
  sim.run(300);
  sim.press('up', false);
  sim.run(1000);
  sim.tap('right', 100, 0);
  sim.run(59000);
  assert.equal(sim.chip.state, 'run', 'still in it 59 s after the last press');
  assert.ok(allAt(sim, 0), 'dark meanwhile');
  sim.run(1500);
  assert.equal(sim.chip.state, 'sleep', 'then a normal start on battery: asleep');
  wake(sim);
  assert.equal(sim.chip.state, 'run', 'and Left + A wakes it as ever');
  assert.equal(sym(sim, '_ZN4menuL6screenE'), 0, 'the menu');
  cleanDiagnostics(sim, [/between VIL and VIH/]);
});

test('without Up alone a new cell sleeps as ever: nothing, Down, Right + A, Up + Down', () => {
  for (const held of [[], ['down'], ['right', 'a'], ['up', 'down']]) {
    const sim = powerOn(held);
    sim.run(500);
    assert.equal(sim.chip.state, 'sleep', `held ${held.join('+') || 'nothing'}`);
    cleanDiagnostics(sim);
  }
});

test('a watchdog reset never starts the self-test, even with Up held', () => {
  const sim = boot();
  wake(sim);
  sim.run(800);
  sim.press('up', true);
  const undo = hangAt(sim, '_ZN5input4pollEv');
  sim.run(3500);
  assert.equal(sim.chip.resetFlag, 2, 'reset flag WTR');
  undo(); // or it hangs (and resets) again ~2.1 s after the reset (code in flash)
  sim.run(500);
  assert.equal(sim.chip.state, 'run');
  assert.equal(sym(sim, '_ZN4menuL6screenE'), 0, 'the menu');
  sim.press('up', false);
  sim.run(300);
  const n = Array.from(sim.framebuffer()).filter((v) => v).length;
  assert.ok(n > 8 && n < 144, `let go: the menu's icon, not the self-test's dark matrix (${n} pixels)`);
  cleanDiagnostics(sim);
});

test('the self-test on USB with no cell (Up held: the bootloader keeps the drive shut), and the menu a minute after the last press', () => {
  const sim = new Simulator(BOARD);
  sim.board.setCell(false);
  sim.press('up', true);
  sim.load(ELF, 'kcusb.elf');
  sim.board.setUsb(true);
  skipIds(sim);
  assert.equal(sim.chip.state, 'run');
  assert.ok(allAt(sim, 7), 'all on while Up is held');
  sim.press('up', false);
  sim.run(1000);
  assert.ok(allAt(sim, 0), 'off when let go');
  sim.run(61000);
  assert.equal(sim.chip.state, 'run', 'USB: no sleep after it, the hello and the menu');
  assert.equal(sym(sim, '_ZN4menuL6screenE'), 0);
  const n = Array.from(sim.framebuffer()).filter((v) => v).length;
  assert.ok(n > 8 && n < 144, `a card, not the self-test (${n} pixels)`);
  cleanDiagnostics(sim, [/between VIL and VIH/]);
});

test('B held 1.5 s in the menu switches the board off, on a cell and on USB; a short B does not', () => {
  let sim = boot();
  wake(sim);
  sim.run(300);
  sim.tap('b', 200, 500);
  assert.equal(sim.chip.state, 'run', 'a short B');
  sim.press('b', true);
  sim.run(1300);
  assert.equal(sim.chip.state, 'run', 'B down 1.3 s');
  sim.run(1800);
  sim.press('b', false);
  assert.equal(sim.chip.state, 'sleep', 'B down 3 s: the goodbye and asleep');
  wake(sim);
  assert.equal(sim.chip.state, 'run');
  // on USB
  sim = boot();
  sim.board.setUsb(true);
  sim.run(1500);
  assert.equal(sim.chip.state, 'run');
  sim.press('b', true);
  sim.run(3000);
  sim.press('b', false);
  assert.equal(sim.chip.state, 'sleep', 'on USB too');
  wake(sim);
  assert.equal(sim.chip.state, 'run');
  cleanDiagnostics(sim, [/between VIL and VIH/]);
});

test('a held Right runs through the cards to the last in about 2 s and stops there, and a single press moves one', () => {
  const sim = boot();
  wake(sim);
  sim.run(300);
  const sel = () => sym(sim, '_ZN4menuL8selectedE');
  const n = 21;  // 18 games, TENNIS FOR TWO, TOOLS, the gear
  const start = sel();
  sim.tap('right', 80, 400);
  assert.equal(sel(), (start + 1) % n, 'one press, one card');
  let steps = 0, last = sel(), t0 = null, tEnd = null;
  sim.press('right', true);
  const t = sim.nowMs;
  for (let i = 0; i < 6000; i++) {  // 6 s held: it must not go round (2026-11-15)
    sim.run(1);
    if (sel() !== last) {
      if (t0 === null) t0 = sim.nowMs;
      last = sel();
      steps++;
      tEnd = sim.nowMs;
    }
  }
  sim.press('right', false);
  assert.equal(steps, n - 2 - start, 'every card from the second to the last');
  assert.equal(sel(), n - 1, 'the hold stops on the last card, the gear');
  const took = tEnd - t0;
  assert.ok(took > 1500 && took < 3300, `${steps} cards in ${took.toFixed(0)} ms from the first`);
  cleanDiagnostics(sim);
});

test('the radio is on only inside TENNIS FOR TWO: untouched and its clock stopped before, off again after', () => {
  const sim = boot();
  wake(sim);
  sim.run(300);
  const sel = () => sym(sim, '_ZN4menuL8selectedE');
  const bleClockOff = () => (sim.chip.slpClkOff >> 15) & 1;  // R8_SLP_CLK_OFF1, RB_SLP_CLK_BLE
  const radioState = () => sym(sim, '_ZN12_GLOBAL__N_18phyStateE');  // radio_phy.cpp's: 0 = RPHY_OFF
  /* a game played and left, the menu walked: the radio never touched */
  sim.tap('a', 80, 1500);
  for (const b of ['left', 'right', 'a']) sim.tap(b, 100, 300);
  sim.hold(['b', 'a'], 1500);
  sim.run(600);
  sim.tap('left', 80, 400);  // the gear
  sim.tap('left', 80, 400);  // TOOLS
  sim.tap('left', 80, 400);  // TENNIS FOR TWO, the last game
  const card = sel();
  assert.equal(card, 18, 'the card after the 18 games');
  assert.equal(sim.chip.radioWrites, 0, 'no radio register written before the card is opened');
  assert.equal(bleClockOff(), 1, "the radio's clock is stopped");
  assert.equal(radioState(), 0, 'the radio is off');
  sim.tap('a', 80, 400);
  sim.run(5000);
  assert.equal(sim.chip.state, 'run', 'searching, awake');
  assert.ok(sim.chip.radioWrites > 0 && bleClockOff() === 0 && radioState() !== 0, 'in the card: the radio is on');
  assert.ok(sim.picture(60).filter((v) => v > 0.01).length > 5, 'the searching picture is lit');
  sim.tap('b', 80, 1500);
  assert.equal(sel(), card, 'B: back in the menu on the card');
  assert.equal(sim.chip.state, 'run');
  assert.equal(radioState(), 0, 'out of the card: the radio is off');
  assert.equal(bleClockOff(), 1, 'and its clock stopped again');
  const w = sim.chip.radioWrites;
  sim.tap('right', 80, 400);
  sim.tap('a', 80, 1500);  // another card
  sim.run(2000);
  assert.equal(sim.chip.radioWrites, w, 'and stays untouched afterwards');
  cleanDiagnostics(sim);
});

test('on USB the menu never sleeps: left alone it starts a demo; a press stops it and does nothing else', () => {
  const sim = boot();
  sim.board.setUsb(true);
  sim.run(1500);
  const sel = () => sym(sim, '_ZN4menuL8selectedE');
  const start = sel();
  sim.run(12000, 5);
  assert.equal(sel(), start, 'no demo before the sleep time (15 s)');
  sim.run(20000, 5);
  assert.equal(sim.chip.state, 'run', 'awake');
  const moved = sel();
  assert.notEqual(moved, start, 'the demo turns the carousel');
  // a name is scrolling at some time, and the cards move on one by one
  sim.run(15000, 5);
  assert.equal(sim.chip.state, 'run');
  sim.press('down', true);
  sim.run(100);
  sim.press('down', false);
  sim.run(100);
  const stopped = sel();
  sim.run(10000, 5);
  assert.equal(sel(), stopped, 'the press stopped the demo on the card shown');
  assert.equal(sym(sim, '_ZN4menuL6screenE'), 0, 'Down opened nothing');
  // unplugged: the battery's rules at once, here the demo having restarted after 15 s
  sim.run(25000, 5);
  sim.board.setUsb(false);
  sim.run(2500, 5);
  assert.equal(sim.chip.state, 'sleep', 'USB gone while the demo runs: asleep at once');
  cleanDiagnostics(sim, [/between VIL and VIH/]);
});

test('the cell runs down with what the board draws, and a new one starts full', () => {
  // the curve falls all the way, and the two directions agree
  for (let mah = 0; mah < CELL_MAH; mah += 5) {
    assert.ok(cellVoltageAt(mah + 5) < cellVoltageAt(mah), `the curve falls at ${mah} mAh`);
    assert.ok(Math.abs(cellUsedAt(cellVoltageAt(mah)) - mah) < 1e-6, `there and back at ${mah} mAh`);
  }
  const sim = boot();
  sim.board.replaceCell();
  assert.equal(sim.board.cellUsedMah, 0);
  assert.equal(sim.board.cellV, 3.2, 'a new cell');
  const drawMa = (ms) => {
    const used = sim.board.cellUsedMah, t = sim.nowMs;
    sim.run(ms);
    return (sim.board.cellUsedMah - used) / ((sim.nowMs - t) / 3.6e6);
  };
  const asleep = drawMa(3000) * 1000;
  assert.ok(asleep > 1.7 && asleep < 1.9, `asleep: ${asleep.toFixed(2)} uA`);
  wake(sim);
  // the menu: the chip (1.2 mA waiting, 3.4 running) and a card at full light, no cap (2026-11-15):
  // no more than a full screen's ~34 mA
  const menu = drawMa(2000);
  assert.ok(menu > 3 && menu < 34 * 1.15 + 3.4, `the menu draws ${menu.toFixed(2)} mA`);
  // nothing from the cell on USB
  sim.board.setUsb(true);
  assert.equal(drawMa(1000), 0, 'on USB the cell rests');
  sim.board.setUsb(false);
  // a worn cell: set by its voltage, it stays there (to within what a second draws)
  sim.board.setCellVoltage(2.8);
  const at = sim.board.cellUsedMah;
  assert.ok(Math.abs(at - cellUsedAt(2.8)) < 1e-9 && at > CELL_MAH / 2, `2.8 V is ${at.toFixed(1)} mAh used`);
  sim.run(1000);
  assert.ok(sim.board.cellV <= 2.8 && sim.board.cellV > 2.799, `after a second: ${sim.board.cellV} V`);
  // the last of it: the voltage falls, the firmware stops the board, and a new cell starts it again
  sim.board.setCellUsed(CELL_MAH);
  sim.run(3000);
  assert.notEqual(sim.chip.state, 'run', 'an empty cell: not running');
  assert.ok(sim.log.some(([, m]) => /^brown-out/.test(m)), 'the load pulled VCC under the low-voltage reset');
  sim.board.replaceCell();
  sim.run(200);
  wake(sim);
  assert.equal(sim.chip.state, 'run', 'a new cell: it starts');
  cleanDiagnostics(sim, [/between VIL and VIH/, /^brown-out/]);
});

/* ---- group 4 (2026-11-13): the RTC's timed wake and the clock, on the chip's model ---- */

/* From the menu's first card: Left to the gear, Left to TOOLS (the stock build's last card before
   it), A opens its carousel (CLOCK first), Right i times, A runs the tool. */
function openTool(sim, i) {
  sim.tap('left', 80, 250);
  sim.tap('left', 80, 250);
  sim.tap('a', 80, 400);
  for (let k = 0; k < i; k++) sim.tap('right', 80, 250);
  assert.equal(sym(sim, symbolLike(sim, '_ZN4menuL7toolSelE')), i, `tool ${i} under the cursor`);
  sim.tap('a', 80, 1500); // the launch and the card's intro
}

const TIMER_AT = '_ZN6timersL7timerAtE';

test('asleep, the RTC wakes the board when a timer ends: it rings at 4 kHz on time, a press answers, it sleeps again', () => {
  /* (was the pomodoro's phase until 2026-11-13, when POMODORO was taken out) */
  const sim = boot();
  sim.chip.setLsiHz(30500); // 7 % slow: the firmware counts it against the crystal
  wake(sim);
  openTool(sim, 1); // TIMER, 5:00 the first time
  const armed = () => sym(sim, symbolLike(sim, TIMER_AT), 8).some((x) => x);
  const before = sim.chip.nowNs();
  sim.tap('a', 80, 300); // starts on A's release (the next frame)
  const t0 = before + 90e6;
  assert.ok(armed(), 'running');
  sim.run(150000, 5);
  assert.equal(sim.chip.state, 'sleep', 'the card slept after its idle time (2 min: a patient card)');
  const audioFrom = sim.board.audio.length;
  sim.run(5 * 60e3 - (sim.chip.nowNs() - t0) / 1e6 - 10000, 1000);
  assert.equal(sim.chip.state, 'sleep', 'asleep till the timer ends (but for the 10-minute counts)');
  assert.equal(sim.board.audio.length, audioFrom, 'silent till then');
  sim.run(12000, 5);
  assert.ok(sim.board.audio.length > audioFrom + 40, 'it rings');
  const rangAfterMs = (sim.board.audio[audioFrom] - t0) / 1e6;
  assert.ok(Math.abs(rangAfterMs - 5 * 60e3) < 300, `rang ${(rangAfterMs / 1000).toFixed(2)} s after the start (300 s)`);
  const ring = firstPitch(sim, audioFrom, 20);
  assert.ok(Math.abs(ring.f - 4000) < 4000 * 0.02, `the ring ${ring.f.toFixed(0)} Hz`);
  assert.equal(sim.chip.state, 'run', 'awake while it rings');
  sim.tap('up', 80, 300);
  sim.run(2000, 5);
  assert.equal(sim.chip.state, 'sleep', 'answered: asleep again, no face, no menu');
  assert.ok(!armed(), 'the timer ended');
  cleanDiagnostics(sim);
});

test('the clock set from CLOCK keeps time through two hours asleep on a slow, drifting LSI', () => {
  /* The clock is read from RAM while the board runs (callAndPark leaves the CPU parked, and the
     watchdog would reset it 2 s later: a reset loses the clock), and called only at the end. */
  const sim = boot();
  let hz = 31000;
  sim.chip.setLsiHz(hz);
  wake(sim);
  openTool(sim, 0); // CLOCK
  sim.tap('a', 80, 300); // SET (from the build date, 12:00)
  const clockSet = symbolLike(sim, '_ZN4wallL8clockSetE');
  sim.press('a', true);
  sim.run(80);
  sim.press('a', false); // done, on the release: the seconds start at 0 here
  let tSet = 0;
  for (let i = 0; i < 300 && !tSet; i++) {
    sim.run(1);
    if (sym(sim, clockSet)) tSet = sim.chip.nowNs();
  }
  assert.ok(tSet, 'the clock is set');
  const i64 = (name) => {
    const b = sym(sim, symbolLike(sim, name), 8);
    return b.reduce((v, x, k) => v + BigInt(x) * (1n << BigInt(8 * k)), 0n);
  };
  const s64 = (v) => (v >= 1n << 63n ? v - (1n << 64n) : v);
  const setMs = s64(i64('_ZN4wallL8offsetMsE')) + i64('_ZN4wallL7setAtUsE') / 1000n; // the wall time at the setting
  assert.equal(setMs % 60000n, 0n, 'set to a whole minute');
  sim.run(150000, 5);
  assert.equal(sim.chip.state, 'sleep');
  for (let k = 0; k < 120; k++) { // a minute at a time, the LSI warming up: 0.6 % faster in 2 h
    sim.run(60e3, 1000);
    hz *= 1.00005;
    sim.chip.setLsiHz(hz);
  }
  wake(sim);
  assert.equal(sym(sim, clockSet), 1, 'still set (no reset)');
  callAndPark(sim, '_ZN4wall5nowMsEv');
  const nowMs = BigInt(sim.chip.cpu.x[10] >>> 0) + (BigInt(sim.chip.cpu.x[11] >>> 0) << 32n);
  const trueMs = (sim.chip.nowNs() - tSet) / 1e6;
  const err = Number(nowMs - setMs) - trueMs;
  assert.ok(Math.abs(err) < 500, `after ${(trueMs / 3.6e6).toFixed(2)} h the clock is ${err.toFixed(0)} ms off`);
  cleanDiagnostics(sim);
});

test('a fault: the handler notes it, the watchdog restarts the board to the menu, the reason is saved and the clock is still right', () => {
  const sim = boot();
  sim.chip.setLsiHz(32768);
  wake(sim);
  openTool(sim, 0); // CLOCK
  sim.tap('a', 80, 300); // SET (from the build date, 12:00)
  const clockSet = symbolLike(sim, '_ZN4wallL8clockSetE');
  sim.press('a', true);
  sim.run(80);
  sim.press('a', false);
  let tSet = 0;
  for (let i = 0; i < 300 && !tSet; i++) {
    sim.run(1);
    if (sym(sim, clockSet)) tSet = sim.chip.nowNs();
  }
  assert.ok(tSet, 'the clock is set');
  const i64 = (name) => {
    const b = sym(sim, symbolLike(sim, name), 8);
    return b.reduce((v, x, k) => v + BigInt(x) * (1n << BigInt(8 * k)), 0n);
  };
  const s64 = (v) => (v >= 1n << 63n ? v - (1n << 64n) : v);
  const setMs = s64(i64('_ZN4wallL8offsetMsE')) + i64('_ZN4wallL7setAtUsE') / 1000n;
  sim.run(3000);
  /* hw::idle() runs from RAM: two zero bytes there are an illegal instruction, at the next pass. */
  const idle = sim.chip.symbols.get('_ZN2hw4idleEv').addr & ~1;
  sim.chip.ram[idle - 0x20000000] = 0;
  sim.chip.ram[idle - 0x20000000 + 1] = 0;
  let tReset = 0;
  for (let i = 0; i < 4000 && !tReset; i++) {
    sim.run(1);
    if (sim.chip.resetFlag === 2) tReset = sim.chip.nowNs();
  }
  assert.ok(tReset, 'the watchdog reset the board');
  sim.run(1500);
  assert.equal(sim.chip.state, 'run', 'awake again, in the menu');
  const rec = sym(sim, symbolLike(sim, '_ZN4saveL3curE'), 128);
  assert.equal(rec[108], 1, 'one reset counted');
  const why = rec[121] | (rec[122] << 8) | (rec[123] << 16);
  assert.equal(why >> 20, 2, 'the cause: an illegal instruction (mcause 2)');
  assert.equal((why >> 19) & 1, 1, 'in RAM');
  assert.equal(why & 0x7ffff, idle - 0x20000000, "at hw::idle()'s address");
  assert.equal(sym(sim, clockSet), 1, 'the clock is still set');
  /* the time starts again at 0 when wall::begin() runs, about 0.1 s after the reset */
  const expect = setMs + BigInt(Math.round((tReset - tSet) / 1e6));
  const got = s64(i64('_ZN4wallL8offsetMsE'));
  const d = Number(got - expect);
  assert.ok(d > -50 && d < 300, `the wall time carried through the reset: ${d} ms from the expected`);
  cleanDiagnostics(sim, [/reset: watchdog/, /illegal|trap|exception/i]);
});

/* The piezo's square wave under a lit screen in the games (2026-11-28: the games' sound was a little rough). TMR1's interrupt toggles the pins and waits behind the scan's (no nesting, start.S): on
   the image before the early edge (sound.h edgeMask, the tree's cure since its desk show), a song under a busy
   picture had 13.6 % of its half periods over 20 us off and edges up to 105 us late, the menu's clicks 4 %, every game 2-9 %. Now
   the edge is made where its count ends, by whichever interrupt holds the CPU (tools/piezo_jitter_stock.mjs).
   What stays late is a note's or a segment's first or last edge (the next one read from flash: a start 50 us
   later, not an uneven wave). */
test('the piezo\'s square wave stays even under the lit screen: PINBALL\'s tune and the menu\'s clicks', async () => {
  const { measure } = await import('../tools/piezo_jitter_stock.mjs');
  for (const [scene, ms] of [['pinball', 8000], ['menu', 0]]) {
    const r = await measure(scene, { ms });
    const late = [...r.late].sort((a, b) => a - b), over = (a, th) => a.filter((x) => x > th).length / a.length;
    assert.ok(late.length > (scene === 'pinball' ? 10000 : 300), `${scene}: ${late.length} edges`);
    const p99 = late[Math.floor(0.99 * late.length)];
    assert.ok(p99 < 10, `${scene}: 99 % of edges within 10 us of their count's end (${p99.toFixed(1)} us)`);
    assert.ok(over(r.half, 20) < 0.005, `${scene}: under 0.5 % of half periods over 20 us off (${(100 * over(r.half, 20)).toFixed(2)} %)`);
  }
});
