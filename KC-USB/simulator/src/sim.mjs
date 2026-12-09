/*
 * sim.mjs: a KC-USB in software: the CH592 (ch592.mjs) on the KC-USB
 * board (board.mjs), running a firmware image. Used by the page (ui.mjs)
 * and the tests (test/).
 */
import { CH592, DATAFLASH, DATAFLASH_END } from './ch592.mjs';
import { KCUSBBoard } from './board.mjs';
import { loadFirmware } from './loader.mjs';

export class Simulator {
  constructor(boardDef, config = {}) {
    this.board = new KCUSBBoard(boardDef);
    this.chip = new CH592(this.board, config);
    this.board.attach(this.chip);
    this.log = []; // [timeNs, message]
    this.chip.onDiag = (msg, t) => { this.log.push([t, msg]); this.onDiag?.(msg, t); };
    this.chip.irqCount = new Uint32Array(64);
    const irq = this.chip.irq.bind(this.chip);
    this.chip.irq = (mie) => { const n = irq(mie); if (n >= 0) this.chip.irqCount[n]++; return n; };
  }

  /* opts.bootloader: for a .uf2 (the games alone), the image whose bootloader goes in front (loader.mjs) */
  load(bytes, name = '', opts = {}) {
    const fw = loadFirmware(bytes, name, opts);
    this.chip.loadFlash(fw.image);
    this.chip.symbols = fw.symbols;
    this.firmware = { name, size: fw.image.length, kind: fw.kind };
    return this.firmware;
  }

  dataFlash() { return this.chip.flash.slice(DATAFLASH, DATAFLASH_END); }
  setDataFlash(bytes) { this.chip.flash.set(bytes.subarray(0, DATAFLASH_END - DATAFLASH), DATAFLASH); }

  get nowMs() { return this.chip.nowNs() / 1e6; }

  /* Advance simulated time, in steps of `step` ms (the supply model). */
  run(ms, step = 1) {
    let left = ms;
    while (left > 1e-9) {
      const dt = Math.min(step, left);
      this.board.step(dt * 1e6);
      this.chip.run(dt * 1e6);
      left -= dt;
    }
  }

  press(name, down) { this.board.press(name, down); }

  hold(names, ms) {
    for (const n of names) this.press(n, true);
    this.run(ms);
    for (const n of names) this.press(n, false);
  }

  tap(names, ms = 80, after = 120) {
    this.hold([].concat(names), ms);
    this.run(after);
  }

  /* The firmware's own framebuffer, through its ELF symbol (tests). */
  framebuffer() { return this.chip.peek('_ZN7display2fbE', 144); }

  /* The stack's high-water mark (firmware/src/stack.h): the firmware paints the RAM between
     its variables (_ebss) and the stack with 0xA5 at power-on; the first word above _ebss
     that isn't 0xA5A5A5A5 is as deep as the stack has gone. Bytes: { used, room, size };
     null for a firmware without the paint (no _ebss, or nothing painted yet). */
  stack() {
    const lo = this.chip.symbols?.get('_ebss'), hi = this.chip.symbols?.get('_eusrstack');
    if (!lo || !hi) return null;
    const ram = this.chip.ram, base = 0x20000000;
    let a = lo.addr - base;
    const end = hi.addr - base;
    while (a + 4 <= end && ram[a] === 0xa5 && ram[a + 1] === 0xa5 && ram[a + 2] === 0xa5 && ram[a + 3] === 0xa5) a += 4;
    const size = end - (lo.addr - base), room = a - (lo.addr - base);
    return room ? { used: size - room, room, size } : null;
  }

  /* Average LED current (mA) per LED over the next ms. */
  picture(ms) {
    this.board.takeFrame(this.chip.nowNs());
    this.run(ms);
    return this.board.takeFrame(this.chip.nowNs());
  }
}
