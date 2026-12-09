/*
 * Run riscv-tests ELF files on the simulator's core with a flat memory
 * (code at 0, data at 0x20000000). Each test ends with ecall: gp = 1 is a
 * pass, otherwise gp >> 1 is the failing test case.
 *   node run-riscv-tests.mjs build/*.elf
 */
import { readFileSync } from 'fs';
import { basename } from 'path';
import { RV32, BusFault } from '../src/rv32.mjs';
import { parseElf } from '../src/loader.mjs';

class FlatBus {
  constructor() {
    this.rom = new Uint8Array(0x10000);
    this.ram = new Uint8Array(0x10000);
    this.irqPending = false;
  }
  mem(a) {
    if (a < 0x10000) return [this.rom, a];
    if (a >= 0x20000000 && a < 0x20010000) return [this.ram, a - 0x20000000];
    return null;
  }
  rd8(a) { const m = this.mem(a >>> 0); if (!m) throw new BusFault(a, 'load'); return m[0][m[1]]; }
  rd16(a) { return this.rd8(a) | (this.rd8(a + 1) << 8); }
  rd32(a) { return (this.rd16(a) | (this.rd16(a + 2) << 16)) >>> 0; }
  wr8(a, v) { const m = this.mem(a >>> 0); if (!m) throw new BusFault(a, 'store'); m[0][m[1]] = v; }
  wr16(a, v) { this.wr8(a, v & 0xff); this.wr8(a + 1, (v >> 8) & 0xff); }
  wr32(a, v) { this.wr16(a, v & 0xffff); this.wr16(a + 2, (v >>> 16) & 0xffff); }
  fetch16(a) { const m = this.mem(a >>> 0); if (!m) throw new BusFault(a, 'fetch'); return m[0][m[1]] | (m[0][m[1] + 1] << 8); }
  irq() { return -1; }
  wfi() { return false; }
}

let pass = 0, fail = 0;
for (const file of process.argv.slice(2)) {
  const elf = parseElf(readFileSync(file));
  const bus = new FlatBus();
  for (const s of elf.segments) {
    const m = bus.mem(s.vaddr);
    m[0].set(s.data, m[1]);
  }
  const cpu = new RV32(bus);
  cpu.pc = elf.entry;
  let result = null;
  cpu.trapHook = (cause, isIrq, c) => {
    if (!isIrq && cause === 11) { result = c.x[3]; return true; }
    result = `trap ${cause} at 0x${c.pc.toString(16)}`;
    return true;
  };
  cpu.run(5e6);
  const name = basename(file, '.elf');
  if (result === 1) pass++;
  else {
    fail++;
    console.log(`FAIL ${name}: ${typeof result === 'number' ? `test ${result >> 1}` : result ?? 'timeout'}`);
  }
}
console.log(`riscv-tests: ${pass} passed, ${fail} failed`);
process.exit(fail ? 1 : 0);
