/*
 * The stock firmware's USB link to the page (firmware/src/usblink.h, 2026-11-25) on the simulated
 * chip and board, with a computer at the other end of the cable (src/usb.mjs): the firmware's own
 * USB serial port (firmware/src/usbcdc.cpp) enumerated and opened as a browser's Web Serial would,
 * then the link's commands over it, the connected picture, a backup and a restore of the saves, and
 * what the USB interrupt costs the matrix's scan.
 *
 * The last test here: the factory test's port, the same USB core and class (firmware/src/usbdev.cpp)
 * under the build's own name; the core's other class, the bootloader's drive, goes through the same
 * model in boot.test.mjs.
 *
 * Needs make in firmware/ (build/kcusb.elf).
 */
import test from 'node:test';
import assert from 'node:assert/strict';
import { existsSync, readFileSync } from 'fs';
import { dirname, join } from 'path';
import { fileURLToPath } from 'url';
import { Simulator } from '../src/sim.mjs';
import { VERSION_BCD, VERSION_RE } from './version.mjs';
import { BOARD, FW_BUILD } from '../tools/fw.mjs';

const here = dirname(fileURLToPath(import.meta.url));
const FW = FW_BUILD;
const ELF = readFileSync(join(FW, 'kcusb.elf'));

/* Plugged into a computer that opens the port, as a page's Connect does. */
function plugged({ open = true } = {}) {
  const sim = new Simulator(BOARD);
  sim.load(ELF, 'kcusb.elf');
  sim.board.setUsb(true);
  sim.chip.usbHost.connect();
  if (open) sim.chip.usbHost.open();
  sim.run(1500); // the start-up, the hello on USB (the port starts after it, from the main loop), the enumeration
  return sim;
}

/* A command, and its reply once it is whole (the line starting ok or err). */
function ask(sim, line, ms = 2000) {
  const h = sim.chip.usbHost;
  h.take();
  h.write(line + '\n');
  let got = '';
  for (let t = 0; t < ms; t += 5) {
    sim.run(5);
    got += h.take();
    if (/^(ok|err)[^\n]*\n/m.test(got)) return got;
  }
  return got;
}

const px = (fb, x, y) => fb[x * 12 + y];
function connectedPicture(fb) {
  for (let x = 1; x <= 10; x++) if (px(fb, x, 1) !== 5 || px(fb, x, 7) !== 5) return false;
  for (let y = 1; y <= 7; y++) if (px(fb, 1, y) !== 5 || px(fb, 10, y) !== 5) return false;
  return px(fb, 5, 8) === 5 && px(fb, 3, 9) === 5 && px(fb, 8, 9) === 5;
}

test('plugged into a computer: the board enumerates as KC-USB, its UID the serial number', () => {
  const sim = plugged();
  const h = sim.chip.usbHost;
  assert.deepEqual(h.errors, []);
  assert.equal(h.state, 'configured');
  assert.equal(h.strings[1], 'KeyChainino');
  assert.equal(h.strings[2], 'KC-USB');
  assert.equal(h.strings[3], '53494d4b43555342', 'the chip\'s UID in hex');
  assert.equal(h.device[4], 0x02, 'a communications device');
  assert.equal(h.device[7], 8, 'endpoint 0 takes 8-byte packets (RAM: firmware/src/usbcdc.cpp)');
  assert.equal((h.device[12] | h.device[13] << 8), VERSION_BCD, 'the release: the firmware\'s version');
  assert.ok(h.portOpen);
  assert.equal(h.repeats, 0, 'no packet with the wrong toggle');
  const t = h.log.find(([, m]) => /configured/.test(m))[0] - h.log.find(([, m]) => /attached/.test(m))[0];
  assert.ok(t < 20e6, `enumerated in ${(t / 1e6).toFixed(1)} ms`);
});

test('INFO brings up the connected picture; BYE gives the menu back', () => {
  const sim = plugged();
  const r = ask(sim, 'INFO');
  assert.match(r, new RegExp(`^ok fw=kcusb proto=3 ver=${VERSION_RE} family=EA6C72DB uid=53494d4b43555342 image=[0-9A-F]{8} boot=C493D19A saves=28672 items=16 item_max=116 clock=0 api=1\\n$`));
  sim.run(300);
  assert.ok(connectedPicture(sim.framebuffer()), 'the screen on its stand');
  assert.equal(ask(sim, 'BYE'), 'ok\n');
  sim.run(400);
  assert.ok(!connectedPicture(sim.framebuffer()), 'the menu again');
});

test('the browser closing the port (DTR down) ends the session', () => {
  const sim = plugged();
  ask(sim, 'INFO');
  sim.run(200);
  assert.ok(connectedPicture(sim.framebuffer()));
  sim.chip.usbHost.close();
  sim.run(400);
  assert.ok(!connectedPicture(sim.framebuffer()), 'back to the menu');
});

test('B on the board ends the session; the page\'s next command brings it back', () => {
  const sim = plugged();
  ask(sim, 'INFO');
  sim.run(200);
  sim.tap('b', 80, 400);
  assert.ok(!connectedPicture(sim.framebuffer()), 'B: the menu');
  assert.match(ask(sim, 'INFO'), /^ok fw=kcusb/);
  sim.run(200);
  assert.ok(connectedPicture(sim.framebuffer()), 'connected again');
});

test('a stray line gets "err command" and no session', () => {
  const sim = plugged();
  assert.equal(ask(sim, 'AT'), 'err command\n');
  sim.run(300);
  assert.ok(!connectedPicture(sim.framebuffer()));
});

test('in a game every command is "err busy", and the game goes on', () => {
  const sim = plugged();
  sim.run(1500); // the hello and the menu's fade-in: a press before it is swallowed
  sim.tap('a', 80, 1200); // the first card
  /* usblink.cpp's flags, one byte: bit 0 up, bit 1 playing (GCC fills a bit-field from the low bit) */
  assert.equal((sim.chip.peek('_ZN7usblinkL1fE')?.[0] >> 1) & 1, 1, 'a round is running');
  const before = Array.from(sim.framebuffer());
  assert.equal(ask(sim, 'INFO'), 'err busy\n');
  assert.equal(ask(sim, 'GAMES'), 'err busy\n');
  assert.ok(!connectedPicture(sim.framebuffer()), 'still the game');
  sim.hold(['b', 'a'], 1500); // leave it
  sim.run(600);
  assert.match(ask(sim, 'INFO'), /^ok fw=kcusb/, 'served from the menu');
  assert.notDeepEqual(before, []);
});

test('SAVES: the save area byte for byte, in full packets, quickly', () => {
  const sim = plugged();
  const df = sim.dataFlash();
  const t0 = sim.nowMs;
  const r = ask(sim, 'SAVES', 5000);
  const ms = sim.nowMs - t0;
  const lines = r.trim().split('\n');
  assert.equal(lines.length, 449); // 64 bytes a packet; the stock 16 KB and the library's 24 logs (the KC API, in the stock image since 2026-11-25)
  assert.equal(lines[448], 'ok n=28672');
  const got = [];
  for (const l of lines.slice(0, 448)) for (let k = 7; k < l.length; k += 2) got.push(parseInt(l.slice(k, k + 2), 16));
  assert.deepEqual(Uint8Array.from(got), df.subarray(0, 28672));
  assert.ok(ms < 1500, `SAVES took ${ms.toFixed(0)} ms`);
  console.log(`  SAVES: ${(r.length / 1024).toFixed(1)} KB of text in ${ms.toFixed(0)} ms`);
});

test('ERASE, WRITE, RESTART: the saves restored, the board starts again with them', () => {
  const sim = plugged();
  ask(sim, 'ITEM 8 4B432D555342'); // BADGE: KC-USB
  const backup = ask(sim, 'SAVES', 5000).trim().split('\n').slice(0, 448);
  ask(sim, 'ITEM 8 4E4557'); // NEW
  assert.equal(ask(sim, 'ITEM 8'), 'ok 4E4557\n');
  const t0 = sim.nowMs;
  assert.equal(ask(sim, 'ERASE', 3000), 'ok\n');
  let writes = 0;
  for (const l of backup) {
    const off = l.slice(2, 6), data = l.slice(7);
    if (/^(A9BDF9F3)+$/.test(data)) continue; // erased words, as the chip reads them (firmware/src/hw.h)
    assert.equal(ask(sim, `WRITE ${off} ${data}`), 'ok\n', `WRITE ${off}`);
    writes++;
  }
  assert.ok(writes > 0);
  console.log(`  restore: ERASE and ${writes} WRITEs in ${(sim.nowMs - t0).toFixed(0)} ms`);
  assert.equal(ask(sim, 'RESTART'), 'ok\n');
  sim.run(1500); // off the bus, the reset, the bootloader, the games, the enumeration again
  const h = sim.chip.usbHost;
  assert.equal(h.state, 'configured', 'the port is back');
  h.open();
  sim.run(100);
  assert.equal(ask(sim, 'ITEM 8'), 'ok 4B432D555342\n', 'the badge from the backup');
});

test('DRIVE: the port goes and the bootloader\'s drive opens', () => {
  const sim = plugged();
  assert.equal(ask(sim, 'DRIVE'), 'ok\n');
  sim.run(1200);
  const h = sim.chip.usbHost;
  assert.equal(h.strings[2], 'KC-USB drive', 'the drive on the bus now');
});

test('the USB interrupt stays short: what it holds the matrix\'s scan off for', () => {
  const sim = plugged();
  const chip = sim.chip;
  const irq = chip.irq.bind(chip), ret = chip.irqReturn.bind(chip);
  let at = -1, worst = 0, n = 0;
  const hist = new Map();
  chip.irq = (mie) => { const k = irq(mie); if (k === 22) at = chip.cpu.cycles; return k; };
  chip.irqReturn = (mc) => {
    if ((mc & 0xff) === 22 && at >= 0) {
      const d = chip.cpu.cycles - at, b = Math.ceil(d / 16 / 5) * 5;
      worst = Math.max(worst, d); n++; at = -1;
      hist.set(b, (hist.get(b) || 0) + 1);
    }
    return ret(mc);
  };
  ask(sim, 'SAVES', 5000);
  for (let i = 0; i < 20; i++) ask(sim, 'WRITE 3FC0 ' + 'FF'.repeat(64));
  const us = worst / 16; // 16 MHz
  console.log(`  USB interrupt: ${n} taken, the longest ${us.toFixed(1)} us; up to (us): ${[...hist].sort((a, b) => a[0] - b[0]).map(([k, v]) => `${k}: ${v}`).join(', ')}`);
  assert.ok(n > 300);
  assert.ok(us < 60, `the longest USB interrupt: ${us.toFixed(1)} us`);
});

/* Our USB core's control requests (firmware/src/usbdev.cpp): what it answers and what it stalls,
   endpoint halts set, read and cleared on the endpoint named, and the serial class's requests in their direction
   only. A stall ends that request alone: the next one is answered. */
function req(sim, ...args) {
  const r = sim.chip.usbHost.request(...args);
  for (let i = 0; i < 100 && !r.done; i++) sim.run(1);
  assert.ok(r.done, `request ${args[1]} done`);
  return r;
}

test('the USB core: the standard requests, endpoint halts, the serial class\'s requests; stalls what it hasn\'t', () => {
  const sim = plugged();
  const h = sim.chip.usbHost;
  assert.equal(h.state, 'configured');
  const bytes = (r) => Array.from(r.data ?? []);
  assert.deepEqual(bytes(req(sim, 0x80, 0, 0, 0, 2)), [0, 0], 'GET_STATUS (device): bus powered, no remote wake');
  assert.deepEqual(bytes(req(sim, 0x80, 8, 0, 0, 1)), [1], 'GET_CONFIGURATION: 1');
  assert.deepEqual(bytes(req(sim, 0x81, 10, 0, 0, 1)), [0], 'GET_INTERFACE: setting 0');
  assert.deepEqual(bytes(req(sim, 0x80, 6, 0x0300, 0, 255)), [4, 3, 0x09, 0x04], 'the languages: English (US)');
  const s1 = req(sim, 0x80, 6, 0x0301, 0x0409, 4);
  assert.deepEqual(bytes(s1), [24, 3, 0x4b, 0], 'a string cut to what was asked');
  assert.equal(req(sim, 0x80, 6, 0x0304, 0x0409, 255).r, 'stall', 'no string 4');
  assert.equal(req(sim, 0x80, 6, 0x0600, 0, 10).r, 'stall', 'no device qualifier: full speed only');
  assert.equal(req(sim, 0x82, 12, 0, 0x83, 2).r, 'stall', 'SYNCH_FRAME: not ours');
  assert.equal(req(sim, 0x00, 3, 1, 0, 0).r, 'stall', 'SET_FEATURE(DEVICE_REMOTE_WAKEUP): no remote wake');
  assert.deepEqual(bytes(req(sim, 0x80, 6, 0x0100, 0, 18)).slice(0, 8), [18, 1, 0, 2, 2, 0, 0, 8], 'and after the stalls, answered');

  assert.deepEqual(bytes(req(sim, 0x82, 0, 0, 0x81, 2)), [0, 0], 'endpoint 1 IN: not halted');
  assert.equal(req(sim, 0x02, 3, 0, 0x81, 0).r, 'ok', 'SET_FEATURE(ENDPOINT_HALT) on endpoint 1 IN');
  assert.deepEqual(bytes(req(sim, 0x82, 0, 0, 0x81, 2)), [1, 0], 'halted');
  assert.equal(req(sim, 0x02, 1, 0, 0x81, 0).r, 'ok', 'CLEAR_FEATURE(ENDPOINT_HALT)');
  assert.deepEqual(bytes(req(sim, 0x82, 0, 0, 0x81, 2)), [0, 0], 'not halted again');
  assert.equal(req(sim, 0x02, 3, 0, 0x84, 0).r, 'stall', 'no endpoint 4');
  assert.equal(req(sim, 0x02, 3, 0, 0x01, 0).r, 'stall', 'no endpoint 1 OUT');
  assert.equal(req(sim, 0x02, 1, 0, 0x00, 0).r, 'ok', 'endpoint 0: nothing to clear');
  assert.equal(req(sim, 0x02, 1, 0, 0x83, 0).r, 'ok', 'CLEAR_FEATURE on endpoint 3 IN (the replies): DATA0 both sides');
  assert.equal(req(sim, 0x02, 1, 0, 0x02, 0).r, 'ok', 'and on endpoint 2 OUT');
  assert.match(ask(sim, 'INFO'), /^ok fw=kcusb /m, 'the link still answers, its toggles back at DATA0');

  assert.deepEqual(bytes(req(sim, 0xa1, 0x21, 0, 0, 7)), [0x00, 0xc2, 0x01, 0x00, 0, 0, 8], 'GET_LINE_CODING');
  assert.equal(req(sim, 0x21, 0x21, 0, 0, 7, [0, 0, 0, 0, 0, 0, 0]).r, 'stall', 'GET_LINE_CODING the wrong way');
  assert.equal(req(sim, 0x21, 0x20, 0, 0, 7, [0x80, 0x25, 0, 0, 0, 0, 8]).r, 'ok', 'SET_LINE_CODING: its data taken');
  assert.equal(req(sim, 0x21, 0x22, 3, 0, 1, [0]).r, 'stall', 'SET_CONTROL_LINE_STATE with data');
  assert.equal(req(sim, 0x21, 0x23, 0, 0, 0).r, 'ok', 'SEND_BREAK');
  assert.equal(req(sim, 0x21, 0x99, 0, 0, 0).r, 'stall', 'a class request it hasn\'t');
  assert.equal(req(sim, 0xc0, 0x01, 0, 0, 4).r, 'stall', 'a vendor request');
  assert.deepEqual(h.errors, []);
  assert.match(ask(sim, 'INFO'), /^ok fw=kcusb /m, 'and still the link');
});

