/*
 * Our bootloader (firmware/boot/) on the simulated chip and
 * board, with the games linked behind it (make, BOOT=1 the default since
 * 2026-11-24: kcusb.bin and kcusb.elf are the whole flash from 0): the start-up's
 * choice, the drive's pictures and sleep, the hand-off from the games
 * (Down + USB), and the bootloader's own flash writes against the flash
 * controller's model. The USB controller is modelled since 2026-11-25
 * (src/usb.mjs), and its computer speaks mass storage since 2026-11-27: the
 * drive enumerates, answers a desktop's commands and takes a .uf2 written
 * onto it (KC_DRIVE_TIME=1 prints how long that took, simulated); the host
 * tests (test/test_boot.cpp) and make BOOT=1 drive-check cover the disk and
 * the writer in more detail.
 *
 * Needs make in firmware/ (build/ and build/bootloader/); the tests skip
 */
import test from 'node:test';
import assert from 'node:assert/strict';
import { existsSync, readFileSync } from 'fs';
import { dirname, join } from 'path';
import { fileURLToPath } from 'url';
import { Simulator } from '../src/sim.mjs';
import { loadFirmware } from '../src/loader.mjs';
import { codeErased } from '../src/ch592.mjs';
import { BOARD, FW_BUILD } from '../tools/fw.mjs';

const here = dirname(fileURLToPath(import.meta.url));
const FW = FW_BUILD;
const FULL = join(FW, 'kcusb.bin'), GAMES_ELF = join(FW, 'kcusb.elf');
const BOOT_ELF = join(FW, 'bootloader', 'kcboot.elf');
const have = existsSync(FULL) && existsSync(GAMES_ELF) && existsSync(BOOT_ELF);
const opts = have ? {} : { skip: 'no build (make in firmware/)' };

const APP = 0x4000, HEADER = 0x4100, COMMIT = HEADER + 20;
const KEEP_DRIVE = 0xd5;
/* What a run may say: resets, the ROM's code write enable, the jump. */
const EXPECTED = [/^reset: /, /^RB_ROM_CODE_WE set/, /^ROM jump/];

function clean(sim) {
  const bad = sim.log.filter(([, m]) => !EXPECTED.some((re) => re.test(m)));
  assert.deepEqual(bad.map(([t, m]) => `${(t / 1e6).toFixed(1)} ms: ${m}`), []);
}

/* The full image (bootloader + games from 0) with the games' symbols. */
function full({ cell = true, usb = false, held = [], patch } = {}) {
  const sim = new Simulator(BOARD);
  sim.board.setCell(cell);
  sim.board.setUsb(usb);
  for (const b of held) sim.press(b, true);
  let image = new Uint8Array(readFileSync(FULL));
  if (patch) image = patch(image) ?? image;  // a patch may cut the image short (the rest reads erased)
  sim.load(image, 'kcusb.bin');
  sim.chip.symbols = loadFirmware(readFileSync(GAMES_ELF), 'kcusb.elf').symbols;
  return sim;
}

/* The bootloader alone, with its symbols: no games behind it. */
function bootOnly({ usb = false } = {}) {
  const sim = new Simulator(BOARD);
  sim.board.setUsb(usb);
  sim.load(readFileSync(BOOT_ELF), 'kcboot.elf');
  return sim;
}

/* The bootloader's pictures, from its own ELF (leds::WAIT ...: 12 rows of
   bits, x = column, y = row from the top). */
const BOOT_SYMS = have ? loadFirmware(readFileSync(BOOT_ELF), 'kcboot.elf') : null;
function picture(name) {
  const s = BOOT_SYMS.symbols.get(`_ZN4leds${name.length}${name}E`);
  assert.ok(s, name);
  const rows = [];
  for (let y = 0; y < 12; y++) rows.push(BOOT_SYMS.image[s.addr + 2 * y] | (BOOT_SYMS.image[s.addr + 2 * y + 1] << 8));
  return rows;
}

/* Does the matrix show that picture? Each lit LED brighter than every dark
   one by a wide margin. */
function shows(sim, rows, ms = 60) {
  const g = sim.board.grid(sim.picture(ms));
  let litMin = Infinity, darkMax = 0;
  for (let y = 0; y < 12; y++)
    for (let x = 0; x < 12; x++) {
      if ((rows[y] >> x) & 1) litMin = Math.min(litMin, g[y][x]);
      else darkMax = Math.max(darkMax, g[y][x]);
    }
  return litMin > 0.05 && darkMax < litMin / 20;
}

const fbLit = (sim) => Array.from(sim.framebuffer()).some((v) => v > 0);

/* Before the CPU is sent somewhere else (a park, a call): out of every interrupt, or the one it leaves
   never returns, stays active in the PFIC and is never taken again (the scan's TMR0 stops). A run of
   any length may end inside one; found 2026-11-26, about one stop in a hundred. */
function outOfInterrupts(sim) {
  const f = sim.chip.pfic;
  for (let i = 0; i < 200 && (f.iact[0] | f.iact[1]); i++) sim.run(0.01, 0.01);
  assert.equal(f.iact[0] | f.iact[1], 0, 'out of the interrupts');
}

/* The rescue light (firmware/src/kcrom.h): after the jump the breathing bar's first frame, row 6's two middle
   LEDs (cathode L6, anodes L5 and L7), at the 5 mA drive class (~10 mA through the cathode, shared: the matrix
   has no resistors). The bar's steps run in WCH's main loop, which the simulator doesn't run. */
function rescueLight(sim) {
  const f = sim.picture(50);
  const lit = sim.board.leds.map((l, i) => (l.row === 6 && (l.col === 5 || l.col === 6) ? i : -1)).filter((i) => i >= 0);
  const ok = lit.length === 2 && lit.every((i) => sim.board.leds[i].cathode === 6);
  return { ok, mA: Math.min(...lit.map((i) => f[i])), others: Math.max(...Array.from(f).filter((_, k) => !lit.includes(k))) };
}

test('the full image: the bootloader starts the games, which sleep on the cell as before', opts, () => {
  const sim = full();
  sim.run(200);
  assert.equal(sim.chip.state, 'sleep', 'the games booted and went to sleep');
  assert.ok(sim.chip.cpu.pc >= APP || sim.chip.cpu.pc >= 0x20000000, `in the games: pc ${sim.chip.cpu.pc.toString(16)}`);
  sim.hold(['left', 'a'], 400);
  sim.run(1100);
  assert.equal(sim.chip.state, 'run');
  assert.ok(fbLit(sim), 'the games draw after the wake');
  clean(sim);
});

/* The library goes behind the system's image, and the bootloader frozen at
   ship must still start the system whatever is there. Its start-up reads the header (at 0x4100) and the
   end word (base + length - 4) only, never past the length: every other byte of the CodeFlash after
   the image as random as can be, and the games start as before. */
test('whatever lies in the flash past the image\'s length, the bootloader starts the games', opts, () => {
  let length = 0;
  const sim = full({
    patch: (image) => {
      const h = new DataView(image.buffer, image.byteOffset);
      length = h.getUint32(HEADER + 12, true);
      const end = APP + length;
      assert.ok(image.length > end, 'kcusb.bin holds the stock game files past the system');
      const big = new Uint8Array(0x70000);
      big.set(image);
      let x = 0x2545f491;
      /* from the system's end to the library's start, and past the library's games: the library itself is read by the menu */
      for (let i = end; i < 0x20000; i++) { x ^= x << 13; x ^= x >>> 17; x ^= x << 5; big[i] = x & 0xff; }
      return big;
    },
  });
  sim.run(200);
  assert.ok(length > 0x10000, `the games' length from the header: ${length}`);
  assert.equal(sim.chip.state, 'sleep', 'the games booted and went to sleep');
  sim.hold(['left', 'a'], 400);
  sim.run(1100);
  assert.ok(fbLit(sim), 'the games draw after the wake');
  clean(sim);
});

test('Down + USB at power-on opens the drive; unplugging restarts into the games', opts, () => {
  const sim = full({ usb: true, held: ['down'] });
  sim.run(300);
  sim.press('down', false);
  assert.equal(sim.chip.state, 'run');
  assert.ok(sim.chip.cpu.pc < APP || (sim.chip.cpu.pc >= 0x20000000 && sim.chip.cpu.pc < 0x20006800),
    `in the bootloader (its drive runs from RAM): pc ${sim.chip.cpu.pc.toString(16)}`);
  assert.ok(shows(sim, picture('WAIT')), 'the arrow to the plug');
  assert.ok(sim.chip.usb.attached(), 'the drive is on the bus (the USB pins, its D+ pull-up)');
  sim.board.setUsb(false);
  sim.run(300);
  assert.ok(sim.log.some(([, m]) => /software reset/.test(m)), 'a software reset once USB went away');
  assert.equal(sim.chip.state, 'sleep', 'then the games, asleep on the cell');
  clean(sim);
});

/* The drive on a computer (src/usb.mjs speaks mass storage since 2026-11-27): enumerated, the
   commands a desktop sends a USB stick, its files read through the FAT, then a .uf2 written onto it as a copy
   would (sectors anywhere on the disk), which the drive puts into the flash and starts. The system's .uf2 (no
   stock games in it: a quarter of the stock file) keeps the run short. */
const SYS_UF2 = join(FW, 'system', 'kcusb.uf2');
const driveOpts = have && existsSync(SYS_UF2) ? {} : { skip: 'no system/kcusb.uf2 (make in firmware/)' };

test('the drive on a computer: a disk with its files, and a .uf2 written onto it goes into the flash', driveOpts, () => {
  const sim = full({ usb: true, held: ['down'] });
  const h = sim.chip.usbHost;
  h.connect();
  sim.run(300);
  sim.press('down', false);
  for (let i = 0; i < 100 && h.state !== 'configured' && !h.errors.length; i++) sim.run(10);
  assert.deepEqual(h.errors, []);
  assert.equal(h.state, 'configured', 'enumerated');
  assert.equal(h.kind, 'drive');
  assert.equal(h.maxLun, 0, 'one unit');
  assert.equal(h.strings[1], 'KeyChainino');
  assert.equal(h.strings[2], 'KC-USB drive');
  assert.match(h.strings[3], /^[0-9A-F]{12,}$/, 'a serial number of 12 or more hex digits (Bulk-Only Transport 4.1.1)');

  const run = (cb, o) => {
    const c = h.scsi(cb, o);
    for (let i = 0; i < 2000 && !c.done && !h.errors.length; i++) sim.run(2);
    assert.deepEqual(h.errors, []);
    assert.ok(c.done, `command ${cb[0].toString(16)} done`);
    return c;
  };
  const be32 = (d, o) => ((d[o] << 24) | (d[o + 1] << 16) | (d[o + 2] << 8) | d[o + 3]) >>> 0;
  const le16 = (d, o) => d[o] | (d[o + 1] << 8);
  const read10 = (lba, n) => [0x28, 0, lba >>> 24, (lba >> 16) & 255, (lba >> 8) & 255, lba & 255, 0, n >> 8, n & 255, 0];
  const text = (d, a, b) => String.fromCharCode(...d.subarray(a, b));

  assert.equal(run([0x00, 0, 0, 0, 0, 0]).status, 0, 'TEST UNIT READY');
  /* the class's two requests (the core stalls the rest), a halt on each endpoint set and cleared: DATA0 again */
  const req = (...a) => { const r = h.request(...a); for (let i = 0; i < 100 && !r.done; i++) sim.run(1); assert.ok(r.done); return r; };
  assert.equal(req(0x21, 0xfe, 0, 0, 1, [0]).r, 'stall', 'GET_MAX_LUN the wrong way');
  assert.equal(req(0x21, 0xff, 0, 0, 0).r, 'ok', 'Bulk-Only Mass Storage Reset');
  assert.equal(req(0x21, 0xfc, 0, 0, 0).r, 'stall', 'a class request it hasn\'t');
  for (const ep of [0x81, 0x02]) {
    assert.equal(req(0x02, 3, 0, ep, 0).r, 'ok', `endpoint ${ep.toString(16)} halted`);
    assert.deepEqual(Array.from(req(0x82, 0, 0, ep, 2).data), [1, 0]);
    assert.equal(req(0x02, 1, 0, ep, 0).r, 'ok', 'and cleared');
    assert.deepEqual(Array.from(req(0x82, 0, 0, ep, 2).data), [0, 0]);
  }
  assert.equal(req(0x02, 3, 0, 0x83, 0).r, 'stall', 'no endpoint 3');
  assert.equal(run([0x00, 0, 0, 0, 0, 0]).status, 0, 'TEST UNIT READY again, both toggles at DATA0');
  const inq = run([0x12, 0, 0, 0, 36, 0], { in: 36 });
  assert.equal(inq.status, 0);
  assert.equal(text(inq.data, 16, 32).trim(), 'KC-USB UF2', 'INQUIRY: the product');
  const cap = run([0x25, 0, 0, 0, 0, 0, 0, 0, 0, 0], { in: 8 });
  assert.deepEqual([be32(cap.data, 0) + 1, be32(cap.data, 4)], [8000, 512], 'READ CAPACITY: 8000 sectors of 512');

  const boot = run(read10(0, 1), { in: 512 }).data;
  assert.deepEqual([boot[510], boot[511]], [0x55, 0xaa], 'the boot sector');
  assert.equal(text(boot, 54, 59), 'FAT16');
  const rootLba = le16(boot, 14) + boot[16] * le16(boot, 22);
  const dataLba = rootLba + (le16(boot, 17) * 32) / 512;
  const root = run(read10(rootLba, 1), { in: 512 }).data;
  let info = -1;
  for (let e = 0; e < 512; e += 32) if (text(root, e, e + 11) === 'INFO_UF2TXT') info = e;
  assert.ok(info >= 0, 'INFO_UF2.TXT in the root directory');
  const infoLba = dataLba + (le16(root, info + 26) - 2) * boot[13];
  const infoText = text(run(read10(infoLba, 1), { in: 512 }).data, 0, 512);
  assert.match(infoText, /^UF2 Bootloader/, 'and its text');

  /* The copy: the file's sectors from LBA 1000, 32 at a time (16 KB a command). */
  const uf2 = new Uint8Array(readFileSync(SYS_UF2));
  const blocks = uf2.length / 512;
  for (let b = 0; b < blocks; b += 32) {
    const n = Math.min(32, blocks - b), lba = 1000 + b;
    const w = run([0x2a, 0, lba >>> 24, (lba >> 16) & 255, (lba >> 8) & 255, lba & 255, 0, n >> 8, n & 255, 0],
      { out: uf2.subarray(512 * b, 512 * (b + n)) });
    assert.equal(w.status, 0, `WRITE at ${lba}`);
  }
  for (let i = 0; i < 300 && !sim.log.some(([, m]) => /software reset/.test(m)); i++) sim.run(10);
  assert.ok(sim.log.some(([, m]) => /software reset/.test(m)), 'the drive restarts once the file is in');
  if (process.env.KC_DRIVE_TIME) console.log(`simulated ${(sim.chip.nowNs() / 1e6).toFixed(0)} ms, cycles ${sim.chip.cpu.cycles.toFixed(0)}`);
  const f = sim.chip.flash;
  assert.notDeepEqual(Array.from(f.subarray(COMMIT, COMMIT + 4)), [255, 255, 255, 255], 'the commit written');
  for (let b = 0; b < blocks; b++) {
    const blk = uf2.slice(512 * b, 512 * b + 512);
    const v = new DataView(blk.buffer, blk.byteOffset, 512);
    const addr = v.getUint32(12, true), n = v.getUint32(16, true);
    if (addr <= COMMIT && COMMIT < addr + n) blk.set(f.subarray(COMMIT, COMMIT + 4), 32 + COMMIT - addr); // the drive's own word
    assert.deepEqual(f.subarray(addr, addr + n), blk.subarray(32, 32 + n), `block ${b} at ${addr.toString(16)} in the flash`);
  }
  clean(sim);
});

test('the games hand over to the drive: Down held as USB comes, asleep or awake', opts, () => {
  for (const awake of [false, true]) {
    const sim = full();
    sim.run(200);
    if (awake) {
      sim.hold(['left', 'a'], 400);
      sim.run(1500);
      assert.equal(sim.chip.state, 'run');
    }
    sim.press('down', true);
    sim.run(50);
    sim.board.setUsb(true);
    sim.run(300);
    sim.press('down', false);
    assert.ok(sim.log.some(([, m]) => /software reset/.test(m)), `${awake ? 'awake' : 'asleep'}: the games reset the chip`);
    assert.equal(sim.chip.globResetKeep, 0, 'the bootloader read the hand-off and cleared it');
    assert.ok(shows(sim, picture('WAIT')), `${awake ? 'awake' : 'asleep'}: the drive's arrow`);
    /* B: back to the games (no file coming in, the games complete). */
    sim.hold(['b'], 120);
    sim.run(1500);
    assert.ok(!shows(sim, picture('WAIT')), 'B left the drive');
    assert.ok(fbLit(sim), 'the games run again');
    clean(sim);
  }
});

test('Down + USB without the hand-off value still needs Down: a plain plug-in only wakes the games', opts, () => {
  const sim = full();
  sim.run(200);
  sim.board.setUsb(true);
  sim.run(1500);
  assert.ok(!sim.log.some(([, m]) => /software reset/.test(m)), 'no reset');
  assert.ok(fbLit(sim), 'the games woke');
  clean(sim);
});

const gamesLength = (img) => new DataView(img.buffer, img.byteOffset).getUint32(HEADER + 12, true);

test('an image that is not complete and committed never starts: the drive opens instead', opts, () => {
  const cases = {
    'commit erased (an upload cut short)': (img) => img.fill(0xff, COMMIT, COMMIT + 4),
    'header page erased (cut short earlier)': (img) => img.fill(0xff, HEADER & ~0xff, (HEADER & ~0xff) + 256),
    'another board\'s family': (img) => { img[HEADER + 4] ^= 0x01; },
    /* B + USB writes the image in order from 0 with the commit in: cut after the header, no end word */
    'a ROM-path upload cut short (the commit in, no end word)': (img) => img.subarray(0, APP + 0x8000),
    'a ROM-path upload one word short': (img) => img.subarray(0, APP + gamesLength(img) - 4),
  };
  for (const [what, patch] of Object.entries(cases)) {
    const sim = full({ usb: true, patch });
    sim.run(300);
    assert.ok(shows(sim, picture('WAIT')), `${what}: the drive`);
    clean(sim);
  }
});

test('no games and no USB: the arrow for 3 s, then asleep until USB or a button', opts, () => {
  const sim = bootOnly();
  sim.run(1000);
  assert.equal(sim.chip.state, 'run');
  assert.ok(shows(sim, picture('WAIT')), 'the arrow: plug me in');
  sim.run(2500);
  assert.equal(sim.chip.state, 'sleep', 'asleep after the hint');
  const asleep = sim.board.chipCurrent();
  sim.run(5000);
  assert.equal(sim.chip.state, 'sleep', 'and stays asleep');
  sim.tap('right');
  sim.run(500);
  assert.ok(sim.log.filter(([, m]) => /software reset/.test(m)).length >= 1, 'a button woke it: a reset');
  assert.ok(shows(sim, picture('WAIT')), 'the hint again');
  sim.run(3500);
  assert.equal(sim.chip.state, 'sleep');
  sim.board.setUsb(true);
  sim.run(500);
  assert.equal(sim.chip.state, 'run', 'plugged in: awake');
  sim.run(5000);
  assert.equal(sim.chip.state, 'run', 'and stays in the drive on USB');
  assert.ok(shows(sim, picture('WAIT')));
  assert.ok(asleep < 0.01, `asleep it draws little: ${(asleep * 1000).toFixed(1)} uA`);
  clean(sim);
});

/* The bootloader's flash writes, called on the chip model while its drive
   loop runs (it takes no interrupts, so the call can start anywhere). */
function call(sim, name, ...args) {
  const fn = sim.chip.symbols.get(name);
  assert.ok(fn, name);
  const park = 0x20005800;
  sim.chip.ram[park - 0x20000000] = 0x01;
  sim.chip.ram[park - 0x20000000 + 1] = 0xa0; // c.j 0
  const cpu = sim.chip.cpu;
  cpu.x[1] = park;
  cpu.x[2] = 0x20006000;
  args.forEach((v, i) => { cpu.x[10 + i] = v >>> 0; });
  cpu.pc = fn.addr;
  for (let i = 0; i < 4000 && cpu.pc !== park; i++) sim.run(0.05);
  assert.equal(cpu.pc, park, `${name} returned`);
  return cpu.x[10];
}

test('the bootloader erases and programs the games\' area, and nothing else', opts, () => {
  const sim = bootOnly({ usb: true });
  sim.run(300); // in the drive, polling USB
  const f = sim.chip.flash;
  f.fill(0x00, 0x7000, 0xa000); // something to erase, around the sector at 0x8000
  const erase = '_ZN9bootflash12_GLOBAL__N_15eraseEm', program = '_ZN9bootflash12_GLOBAL__N_17programEmPKhm';
  assert.equal(call(sim, erase, 0x8000), 1, 'erase at 0x8000');
  assert.ok(f.subarray(0x8000, 0x9000).every((b, i) => b === codeErased(0x8000 + i)),
    'the sector erased: it reads as the scrambler\'s pattern, not 0xff');
  const st = sim.chip.peek('_ZN9bootflash9lastEraseE', 16);
  const i32 = (o) => st[o] | (st[o + 1] << 8) | (st[o + 2] << 16) | (st[o + 3] << 24);
  assert.ok(i32(4) > 0 && st[8] === 0, `the 4 KB erase read busy (${i32(4)} polls), so no page erases followed (${st[8]})`);
  assert.equal(st[0] & 0x02, 0x02, 'the write-enable latch set when the erase went out');
  assert.ok(f[0x7fff] === 0 && f[0x9000] === 0, 'its neighbours untouched');
  const src = 0x20005000, data = Array.from({ length: 256 }, (_, i) => (i * 37 + 5) & 0xff);
  sim.chip.ram.set(data, src - 0x20000000);
  assert.equal(call(sim, program, 0x8100, src, 256), 1, 'a page programmed');
  assert.deepEqual(Array.from(f.subarray(0x8100, 0x8200)), data, 'with its bytes');
  assert.equal(call(sim, program, 0x8214, src, 4), 1, 'one word (the commit)');
  assert.deepEqual(Array.from(f.subarray(0x8214, 0x8218)), data.slice(0, 4));

  const boot0 = f.slice(0, 0x4000), data0 = f.slice(0x70000, 0x70100);
  assert.equal(call(sim, erase, 0x0000), 0, 'never its own 16 KB');
  assert.equal(call(sim, erase, 0x3000), 0);
  assert.equal(call(sim, program, 0x3f00, src, 256), 0);
  assert.equal(call(sim, erase, 0x70000), 0, 'nor the saves');
  assert.equal(call(sim, program, 0x6ff00 + 0x100, src, 256), 0, 'nor past the games\' area');
  assert.equal(call(sim, program, 0x8180, src, 256), 0, 'nor across a page');
  assert.deepEqual(f.slice(0, 0x4000), boot0, 'the bootloader unchanged');
  assert.deepEqual(f.slice(0x70000, 0x70100), data0, 'the saves unchanged');
  clean(sim);
});

/* The chain under every caller (firmware/src/flashctl.cpp, the same code in the games, the bootloader and the
   updater): called here directly, past the bootloader's own window, as a caller with a wrong window would.
   erase()'s third argument, the status pointer, is 0 (C++ callers leave it out: nullptr). Built with LTO (the
   games always, the bootloader since Q18 step 7c), the chain is compiled for its callers: program() is inlined
   into its one caller here, bootflash::program (the drive's window in front of the chain's checks), so its
   refusals are tried through that, and its RAM part, programAt() (kept whole: `used`), writes the DataFlash
   below; and a command other than the two erases isn't tried: every caller passes one of them, so the
   compiler leaves that refusal out (the addresses' checks stay: they are the callers' values; a caller with
   another command would have it back). */
test('the flash chain refuses our bootloader and anything past the DataFlash, opens one area, puts interrupts back', opts, () => {
  const sim = bootOnly({ usb: true });
  sim.run(300); // in the drive: its RAM code (the scan the chain's waits call) is in place
  const f = sim.chip.flash, cpu = sim.chip.cpu;
  const erase = '_ZN8flashctl5eraseEmhPh';
  const program = '_ZN9bootflash12_GLOBAL__N_17programEmPKhm', programAt = '_ZN8flashctl12_GLOBAL__N_19programAtEmPKmm';
  const src = 0x20005000;
  sim.chip.ram.set([1, 2, 3, 4, 5, 6, 7, 8], src - 0x20000000);
  const opened = [];
  sim.chip.onFlashWrite = (a) => opened.push([a, sim.chip.romCfg]);
  const boot0 = f.slice(0, 0x4000), top0 = f.slice(0x78000, 0x80000);
  for (const [a, cmd, why] of [[0x0000, 0x20, 'our bootloader\'s first sector'], [0x3f00, 0x81, 'its last page'],
    [0x78000, 0x81, 'past the DataFlash'], [0x8010, 0x81, 'a page erase off its page'], [0x8800, 0x20, 'a sector erase off its sector']]) {
    assert.equal(call(sim, erase, a, cmd, 0) | 0, -1, `erase 0x${cmd.toString(16)} at 0x${a.toString(16)} refused: ${why}`);
  }
  assert.equal(call(sim, program, 0x3ffc, src, 4), 0, 'no word into our bootloader');
  assert.equal(call(sim, program, 0x6fffc, src, 8), 0, 'no program across the CodeFlash\'s end into the DataFlash');
  assert.equal(call(sim, program, 0x77ffc, src, 8), 0, 'nor past the DataFlash');
  assert.equal(call(sim, program, 0x8002, src, 4), 0, 'nor off a word');
  assert.deepEqual(opened, [], 'nothing reached the flash');
  assert.deepEqual(f.slice(0, 0x4000), boot0, 'our bootloader unchanged');
  assert.deepEqual(f.slice(0x78000, 0x80000), top0, 'nor anything past the DataFlash');

  for (const mie of [0, 8]) {
    cpu.mstatus = (cpu.mstatus & ~0x88) | mie;
    assert.ok(call(sim, erase, 0x70100, 0x81, 0) > 0, 'a DataFlash page erase, through the chain');
    assert.equal(cpu.mstatus & 8, mie, `interrupts ${mie ? 'on' : 'off'} before, ${mie ? 'on' : 'off'} after`);
  }
  assert.equal(call(sim, programAt, 0x70100, src, 2), 1, 'two words into it');
  assert.equal(call(sim, erase, 0x9000, 0x20, 0) > 0, true, 'a CodeFlash sector');
  assert.deepEqual(opened.map(([a, c]) => [a.toString(16), c.toString(16)]),
    [['70100', '60'], ['70100', '60'], ['70100', '60'], ['9000', 'e0']], 'the DataFlash alone open for its writes, the code area for the CodeFlash\'s');
  assert.deepEqual(Array.from(f.subarray(0x70100, 0x70108)), [1, 2, 3, 4, 5, 6, 7, 8]);
  assert.equal(sim.chip.romCfg, 0x20, 'closed again after each');
  clean(sim);
});

test('B + USB at a start-up: WCH\'s ROM bootloader, even with no games to make the jump', opts, () => {
  const sim = bootOnly();
  sim.run(3500); // the hint, then asleep (the cell in)
  assert.equal(sim.chip.state, 'sleep');
  sim.press('b', true);
  sim.run(50);
  sim.board.setUsb(true);
  sim.run(300); // B woke it first (no USB yet): a start-up again once USB is there, then the jump (~150 ms)
  assert.equal(sim.chip.state, 'bootloader', 'plugged in with B held: the ROM bootloader');
  assert.ok(sim.log.some(([, m]) => /^ROM jump/.test(m)), 'by the jump');
  const light = rescueLight(sim);
  assert.ok(light.ok && light.mA > 3 && light.mA < 8, `the rescue light: ${light.mA.toFixed(2)} mA each`);
  assert.ok(light.others < 0.01, `every other LED dark (${light.others.toFixed(4)} mA at most)`);
  clean(sim);
});

test('B + USB from the games: the same rescue light, whatever the scan left lit', opts, () => {
  const sim = full();
  sim.run(3500); // the games, then asleep on the cell
  sim.press('b', true);
  sim.run(50);
  sim.board.setUsb(true);
  sim.run(400);
  assert.equal(sim.chip.state, 'bootloader');
  const light = rescueLight(sim);
  assert.ok(light.ok && light.mA > 3 && light.mA < 8, `the rescue light: ${light.mA.toFixed(2)} mA each`);
  assert.ok(light.others < 0.01, `every other LED dark (${light.others.toFixed(4)} mA at most)`);
  clean(sim);
});

test('B in the drive, pressed and let go: back to the games, not to the ROM bootloader', opts, () => {
  const sim = full({ usb: true, held: ['down'] });
  sim.run(300);
  sim.press('down', false);
  sim.run(100);
  assert.ok(shows(sim, picture('WAIT')), 'in the drive');
  sim.press('b', true);
  sim.run(200);
  assert.ok(shows(sim, picture('WAIT')), 'B held: still the drive');
  sim.press('b', false);
  sim.run(400);
  assert.notEqual(sim.chip.state, 'bootloader', 'not the ROM bootloader');
  assert.ok(sim.log.some(([, m]) => /software reset/.test(m)), 'let go: a reset');
  assert.ok(sim.chip.cpu.pc >= APP && sim.chip.cpu.pc < 0x70000 || sim.chip.cpu.pc >= 0x20000000,
    `the games run: pc ${sim.chip.cpu.pc.toString(16)}`);
  assert.ok(!shows(sim, picture('WAIT')), 'the drive\'s arrow is gone');
  clean(sim);
});

test('the matrix keeps its picture while the flash erases (the waits drive the scan)', opts, () => {
  const sim = bootOnly({ usb: true });
  sim.run(300);
  assert.ok(shows(sim, picture('WAIT')), 'the arrow, from the timer');
  /* An erase started from inside the drive (as uf2.cpp would), then the
     matrix looked at while it runs: 16 ms busy, interrupts off. */
  const fn = sim.chip.symbols.get('_ZN9bootflash12_GLOBAL__N_15eraseEm');
  const park = 0x20005800, cpu = sim.chip.cpu;
  outOfInterrupts(sim);
  sim.chip.ram[park - 0x20000000] = 0x01;
  sim.chip.ram[park - 0x20000000 + 1] = 0xa0; // c.j 0
  cpu.x[1] = park;
  cpu.x[2] = 0x20006000;
  cpu.x[10] = 0x8000;
  cpu.pc = fn.addr;
  assert.ok(shows(sim, picture('WAIT'), 14), 'the whole arrow during the erase, not one line stuck on');
  sim.run(20);
  /* parked, seen outside the scan's interrupt: an instant's pc may be inside it (the KC-USB's timing, 2026-11-26) */
  for (let i = 0; i < 200 && cpu.pc !== park; i++) sim.run(0.01, 0.01);
  assert.equal(cpu.pc, park, 'the erase returned');
  assert.equal(cpu.x[10], 1, 'and worked');
  clean(sim);
});

/* The drive's own scan (leds.cpp: LINE_PINS and LED_MAP) on this board's wiring
   (board.json): each LED alone where it should be, then the drive's
   other pictures, which no test above sees on the matrix (the tick and the cross follow a file, which
   the simulator's USB can't send). leds::show() is called as the erase above is, from a park. Added
   2026-11-26: the arrow lights only 42 of the 144 LEDs. */
test('the drive\'s scan: every LED alone in its place, the tick, the cross and the full pile', opts, () => {
  const sim = bootOnly({ usb: true });
  sim.run(300);
  assert.ok(shows(sim, picture('WAIT')), 'the arrow first');
  const show = sim.chip.symbols.get('_ZN4leds4showEPKt');
  assert.ok(show, 'leds::show');
  const park = 0x20005800, pic = 0x20005700, cpu = sim.chip.cpu, ram = sim.chip.ram;
  ram[park - 0x20000000] = 0x01;
  ram[park - 0x20000000 + 1] = 0xa0; // c.j 0
  const put = (rows) => {
    for (let y = 0; y < 12; y++) {
      ram[pic - 0x20000000 + 2 * y] = rows[y] & 0xff;
      ram[pic - 0x20000000 + 2 * y + 1] = rows[y] >> 8;
    }
    outOfInterrupts(sim);
    cpu.x[1] = park;
    cpu.x[2] = 0x20006000;
    cpu.x[10] = pic;
    cpu.mstatus |= 0x8; // interrupts on, as the drive's main loop has them: the scan is TMR0's
    cpu.pc = show.addr;
    sim.run(1);
    for (let i = 0; i < 200 && cpu.pc !== park; i++) sim.run(0.01, 0.01); // seen outside the scan's interrupt
    assert.equal(cpu.pc, park, 'leds::show returned');
  };
  const wrong = [];
  for (let x = 0; x < 12; x++)
    for (let y = 0; y < 12; y++) {
      const rows = Array(12).fill(0);
      rows[y] = 1 << x;
      put(rows);
      if (!shows(sim, rows, 8)) wrong.push(`(${x}, ${y})`);
    }
  assert.deepEqual(wrong, [], 'each LED alone, at its column and row');
  for (const name of ['TICK', 'CROSS']) {
    put(picture(name));
    assert.ok(shows(sim, picture(name)), name);
  }
  put(Array(12).fill(0xfff)); // the pile's last picture: all 144 (leds::pile(out, 144))
  const g = sim.board.grid(sim.picture(20));
  assert.ok(g.flat().every((v) => v > 0.05), 'the full pile: every LED lit');
  clean(sim);
});

/* The KC-USB drive's .uf2 loaded on the simulator (loader.mjs): behind the
   bootloader of the image handed over, as the drive writes it. */
const UF2 = join(FW, 'kcusb.uf2');
const uf2Opts = have && existsSync(UF2) ? {} : { skip: 'no kcusb.uf2 (make in firmware/)' };

test('a .uf2 goes in behind the bootloader as the drive writes it: the same flash as the full image', uf2Opts, () => {
  const fullBytes = new Uint8Array(readFileSync(FULL));
  const fw = loadFirmware(new Uint8Array(readFileSync(UF2)), 'kcusb.uf2', { bootloader: fullBytes });
  assert.equal(fw.kind, 'uf2');
  assert.deepEqual(fw.image, fullBytes, 'byte for byte the full image, the commit written');
  const sim = new Simulator(BOARD);
  sim.board.setCell(true);
  sim.load(new Uint8Array(readFileSync(UF2)), 'kcusb.uf2', { bootloader: fullBytes });
  sim.chip.symbols = loadFirmware(readFileSync(GAMES_ELF), 'kcusb.elf').symbols;
  sim.run(400);
  assert.equal(sim.chip.state, 'sleep', 'the games start and go to sleep on the cell, as the full image');
  clean(sim);
});

test('a .uf2 the drive would refuse is refused: another board\'s, a missing block, a bad sum, no bootloader', uf2Opts, () => {
  const fullBytes = new Uint8Array(readFileSync(FULL));
  const u = new Uint8Array(readFileSync(UF2));
  /* another board's: the family in every block changed */
  const other = u.slice(), odv = new DataView(other.buffer);
  for (let b = 0; b < other.length; b += 512) odv.setUint32(b + 28, 0x12345678, true);
  assert.throws(() => loadFirmware(other, 'other.uf2', { bootloader: fullBytes }), /not a KC-USB file/);
  const missing = new Uint8Array(u.length - 512);
  missing.set(u.subarray(0, 512 * 5));
  missing.set(u.subarray(512 * 6), 512 * 5);
  assert.throws(() => loadFirmware(missing, 'cut.uf2', { bootloader: fullBytes }), /missing/);
  const bad = u.slice();
  bad[512 * 40 + 32 + 7] ^= 1;
  assert.throws(() => loadFirmware(bad, 'bad.uf2', { bootloader: fullBytes }), /sum does not match/);
  assert.throws(() => loadFirmware(u, 'kcusb.uf2'), /no bootloader/);
});
