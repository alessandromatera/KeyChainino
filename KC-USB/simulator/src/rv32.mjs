/*
 * rv32.mjs: the CPU of the CH592, WCH's QingKe V4C, as an interpreter.
 *
 * RV32IMAC + Zicsr + Zifencei, machine mode only, as the datasheet gives it
 * (V1.9, overview and chapter 3). The QingKe parts are the trap model:
 *   - mtvec bit 0 (MODE0): vectored, entry = number * 4; bit 1 (MODE1): the
 *     table holds absolute addresses, not jump instructions;
 *   - interrupts use their vector number (table 3-1) as mcause | 0x80000000;
 *     exceptions go to vector 3 (EXC), ecall to 5 (ECALL-M), ebreak to 9;
 *   - WCH CSRs: 0x800 GINTENR (an alias of mstatus MIE/MPIE), 0x804 INTSYSCR
 *     (HWSTKEN = hardware stacking, INESTEN = nesting), 0xBC0 CORECFGR.
 * Hardware stacking (HPE) saves and restores the caller-saved registers
 * on interrupt entry and mret. Nesting isn't modelled (the KC-USB firmware
 * runs with it off); setting INESTEN is reported.
 *
 * The bus (the chip) provides fetch16, rd8/16/32, wr8/16/32, irq() and
 * wfi(). Bus errors throw a BusFault, which becomes an access-fault trap.
 *
 * Timing: code in RAM takes one cycle per instruction, plus one for loads
 * and taken branches and jumps, and eight for divides. Code in flash
 * (below flashEnd, set by the chip: setFlashTiming) waits for the flash
 * instead, as the CH592 measured on the chip (2026-11-12):
 *   - the flash hands out one aligned 32-bit word of code every `word`
 *     cycles (8.23 at 16 MHz with R8_FLASH_CFG 0x51): a 32-bit instruction
 *     costs a word, two 16-bit ones share one, a 32-bit one across two
 *     words costs two; the core's own cycles (loads, stores, branches) hide
 *     behind the fetch;
 *   - a taken branch, a jump, a trap or an mret into flash costs `branch`
 *     cycles more (26.1), even to the next word;
 *   - a data read from flash costs `data` cycles more (3.4), from any code.
 * Fitted to seven of the chip's figures (straight 32/16-bit code, a loop,
 * the byte and word memset/memcpy loops) within 2 %; divides keep their
 * eight cycles in flash too (not measured). Cycles may be fractional.
 * The QingKe's exact pipeline isn't published.
 */

export class BusFault extends Error {
  constructor(addr, kind) {
    super(`bus fault: ${kind} at 0x${(addr >>> 0).toString(16)}`);
    this.addr = addr >>> 0;
    this.kind = kind; // 'fetch' | 'load' | 'store'
  }
}

/* ---- compressed instructions: expanded once into their 32-bit forms ---- */

const encR = (f7, rs2, rs1, f3, rd, op) => ((f7 << 25) | (rs2 << 20) | (rs1 << 15) | (f3 << 12) | (rd << 7) | op) | 0;
const encI = (imm, rs1, f3, rd, op) => (((imm & 0xfff) << 20) | (rs1 << 15) | (f3 << 12) | (rd << 7) | op) | 0;
const encS = (imm, rs2, rs1, f3, op) =>
  ((((imm >> 5) & 0x7f) << 25) | (rs2 << 20) | (rs1 << 15) | (f3 << 12) | ((imm & 0x1f) << 7) | op) | 0;
const encB = (imm, rs2, rs1, f3) =>
  ((((imm >> 12) & 1) << 31) | (((imm >> 5) & 0x3f) << 25) | (rs2 << 20) | (rs1 << 15) | (f3 << 12) |
    (((imm >> 1) & 0xf) << 8) | (((imm >> 11) & 1) << 7) | 0x63) | 0;
const encJ = (imm, rd) =>
  ((((imm >> 20) & 1) << 31) | (((imm >> 1) & 0x3ff) << 21) | (((imm >> 11) & 1) << 20) |
    (((imm >> 12) & 0xff) << 12) | (rd << 7) | 0x6f) | 0;
const encU = (imm, rd, op) => ((imm & 0xfffff000) | (rd << 7) | op) | 0;
const sext = (v, bits) => (v << (32 - bits)) >> (32 - bits);

function expandC(c) {
  const op = c & 3, f3 = (c >> 13) & 7;
  const rdp = ((c >> 2) & 7) + 8, rs1p = ((c >> 7) & 7) + 8;
  const rd = (c >> 7) & 31, rs2 = (c >> 2) & 31;
  if (op === 0) {
    if (f3 === 0) { // c.addi4spn
      const imm = ((c >> 7) & 0x30) | ((c >> 1) & 0x3c0) | ((c >> 4) & 0x4) | ((c >> 2) & 0x8);
      return imm ? encI(imm, 2, 0, rdp, 0x13) : 0;
    }
    const uimm = ((c >> 7) & 0x38) | ((c >> 4) & 4) | ((c << 1) & 0x40);
    if (f3 === 2) return encI(uimm, rs1p, 2, rdp, 0x03); // c.lw
    if (f3 === 6) return encS(uimm, rdp, rs1p, 2, 0x23); // c.sw
    return 0;
  }
  if (op === 1) {
    const imm6 = sext(((c >> 7) & 0x20) | ((c >> 2) & 0x1f), 6);
    switch (f3) {
      case 0: return encI(imm6, rd, 0, rd, 0x13); // c.addi / c.nop
      case 1: case 5: { // c.jal / c.j
        const off = sext(((c >> 1) & 0x800) | ((c >> 7) & 0x10) | ((c >> 1) & 0x300) | ((c << 2) & 0x400) |
          ((c >> 1) & 0x40) | ((c << 1) & 0x80) | ((c >> 2) & 0xe) | ((c << 3) & 0x20), 12);
        return encJ(off, f3 === 1 ? 1 : 0);
      }
      case 2: return encI(imm6, 0, 0, rd, 0x13); // c.li
      case 3:
        if (rd === 2) { // c.addi16sp
          const imm = sext(((c >> 3) & 0x200) | ((c >> 2) & 0x10) | ((c << 1) & 0x40) | ((c << 4) & 0x180) |
            ((c << 3) & 0x20), 10);
          return imm ? encI(imm, 2, 0, 2, 0x13) : 0;
        }
        return imm6 && rd ? encU(imm6 << 12, rd, 0x37) : 0; // c.lui
      case 4: {
        const f2 = (c >> 10) & 3;
        if (f2 === 0 || f2 === 1) { // c.srli / c.srai
          if (c & 0x1000) return 0;
          return encR(f2 ? 0x20 : 0, (c >> 2) & 31, rs1p, 5, rs1p, 0x13);
        }
        if (f2 === 2) return encI(imm6, rs1p, 7, rs1p, 0x13); // c.andi
        if (c & 0x1000) return 0;
        const rs2p = ((c >> 2) & 7) + 8;
        switch ((c >> 5) & 3) {
          case 0: return encR(0x20, rs2p, rs1p, 0, rs1p, 0x33); // c.sub
          case 1: return encR(0, rs2p, rs1p, 4, rs1p, 0x33); // c.xor
          case 2: return encR(0, rs2p, rs1p, 6, rs1p, 0x33); // c.or
          default: return encR(0, rs2p, rs1p, 7, rs1p, 0x33); // c.and
        }
      }
      default: { // c.beqz / c.bnez
        const off = sext(((c >> 4) & 0x100) | ((c >> 7) & 0x18) | ((c << 1) & 0xc0) | ((c >> 2) & 6) |
          ((c << 3) & 0x20), 9);
        return encB(off, 0, rs1p, f3 === 6 ? 0 : 1);
      }
    }
  }
  if (op === 2) {
    switch (f3) {
      case 0: return c & 0x1000 ? 0 : encR(0, (c >> 2) & 31, rd, 1, rd, 0x13); // c.slli
      case 2: { // c.lwsp
        const uimm = ((c >> 7) & 0x20) | ((c >> 2) & 0x1c) | ((c << 4) & 0xc0);
        return rd ? encI(uimm, 2, 2, rd, 0x03) : 0;
      }
      case 4:
        if (!(c & 0x1000)) {
          if (!rs2) return rd ? encI(0, rd, 0, 0, 0x67) : 0; // c.jr
          return encR(0, rs2, 0, 0, rd, 0x33); // c.mv
        }
        if (!rs2) return rd ? encI(0, rd, 0, 1, 0x67) : 0x00100073; // c.jalr / c.ebreak
        return encR(0, rs2, rd, 0, rd, 0x33); // c.add
      case 6: { // c.swsp
        const uimm = ((c >> 7) & 0x3c) | ((c >> 1) & 0xc0);
        return encS(uimm, rs2, 2, 2, 0x23);
      }
      default: return 0;
    }
  }
  return 0;
}

const CEXP = new Int32Array(65536);
for (let c = 0; c < 65536; c++) if ((c & 3) !== 3) CEXP[c] = expandC(c);

function mulhu(a, b) {
  a >>>= 0; b >>>= 0;
  const aL = a & 0xffff, aH = a >>> 16, bL = b & 0xffff, bH = b >>> 16;
  const ll = aL * bL, lh = aL * bH, hl = aH * bL, hh = aH * bH;
  const mid = (ll >>> 16) + (lh & 0xffff) + (hl & 0xffff);
  return (hh + (lh >>> 16) + (hl >>> 16) + Math.floor(mid / 65536)) | 0;
}

/* exception causes */
const EXC_FETCH_MISALIGNED = 0, EXC_FETCH_FAULT = 1, EXC_ILLEGAL = 2, EXC_BREAK = 3,
  EXC_LOAD_FAULT = 5, EXC_STORE_FAULT = 7, EXC_ECALL_M = 11;
const CAUSE_VECTOR = { [EXC_BREAK]: 9, [EXC_ECALL_M]: 5 }; // others: 3 (EXC)
const HPE_REGS = [1, 5, 6, 7, 10, 11, 12, 13, 14, 15, 16, 17, 28, 29, 30, 31];

export class RV32 {
  constructor(bus) {
    this.bus = bus;
    this.x = new Int32Array(32);
    this.setFlashTiming(0);
    this.reset();
  }

  /* midInstruction: the reset comes from the instruction running now (a store to a reset register):
     the chip resets at that store, so the instruction mustn't then move pc on from where it was. */
  reset(midInstruction = false) {
    this.resetMid = midInstruction;
    this.x.fill(0);
    this.pc = 0;
    this.cycles = this.cycles || 0; // keeps counting across resets: the chip's time base
    this.instret = 0;
    this.mstatus = 0;
    this.mtvec = 0;
    this.mepc = 0;
    this.mcause = 0;
    this.mtval = 0;
    this.mscratch = 0;
    this.intsyscr = 0;
    this.corecfgr = 0;
    this.csrOther = new Map();
    this.reservation = -1;
    this.hpeStack = [];
    this.fWord = -1; // the flash word of code last fetched
    this.redirect = true; // the next fetch is a new address (a taken branch, jump, trap, mret, WFI)
    this.waiting = false; // inside WFI
    this.trapHook = null; // optional (cause, isIrq) => true to stop (tests)
    this.lastTrap = null;
  }

  /* Flash timing (see the top): code below `end` waits for the flash;
     end 0 times all code as RAM. */
  setFlashTiming(end, word = 0, branch = 0, data = 0) {
    this.flashEnd = end >>> 0;
    this.flashWord = word;
    this.flashBranch = branch;
    this.flashData = data;
  }

  /* ------------------------------ traps ------------------------------ */

  trap(cause, tval, epc) {
    const isIrq = cause < 0;
    const num = isIrq ? -cause : cause;
    this.lastTrap = { cause: num, irq: isIrq, epc: epc >>> 0, tval: tval >>> 0 };
    if (this.trapHook && this.trapHook(num, isIrq, this)) {
      this.stopped = true;
      return;
    }
    this.mepc = epc >>> 0;
    this.mcause = isIrq ? (0x80000000 | num) >>> 0 : num;
    this.mtval = tval >>> 0;
    const mie = (this.mstatus >> 3) & 1;
    this.mstatus = (this.mstatus & ~0x1888) | (mie << 7) | 0x1800; // MPIE = MIE, MIE = 0, MPP = M
    if (isIrq && (this.intsyscr & 1)) {
      this.hpeStack.push(HPE_REGS.map((r) => this.x[r]));
      if (this.hpeStack.length > 3) this.bus.diag?.('HPE stack deeper than the QingKe V4C keeps (3 levels)');
    }
    const vec = isIrq ? num : (CAUSE_VECTOR[num] ?? 3);
    const base = this.mtvec & ~3;
    if (!(this.mtvec & 1)) this.pc = base >>> 0;
    else if (this.mtvec & 2) {
      const vaddr = this.bus.vtfAddress?.(num, isIrq) ?? null;
      if (vaddr !== null) this.pc = vaddr;
      else {
        this.pc = (this.bus.rd32(base + vec * 4) & ~1) >>> 0;
        if (base < this.flashEnd) this.cycles += this.flashData; // the table read from flash
      }
    } else this.pc = (base + vec * 4) >>> 0;
    this.cycles += 3;
    this.redirect = true;
  }

  mret() {
    const mpie = (this.mstatus >> 7) & 1;
    this.mstatus = (this.mstatus & ~0x88) | (mpie << 3) | 0x80;
    if ((this.intsyscr & 1) && (this.mcause & 0x80000000)) {
      if (this.intsyscr & 0x20) this.intsyscr &= ~0x20; // HW_POP_OFF: skip one restore
      else {
        const saved = this.hpeStack.pop();
        if (saved) HPE_REGS.forEach((r, i) => { this.x[r] = saved[i]; });
      }
    }
    this.bus.irqReturn?.(this.mcause);
    this.pc = this.mepc;
    this.redirect = true;
  }

  /* ------------------------------- CSRs ------------------------------- */

  csrRead(n) {
    switch (n) {
      case 0x300: return this.mstatus | 0;
      case 0x301: return 0x40001105; // RV32IMAC
      case 0x305: return this.mtvec | 0;
      case 0x340: return this.mscratch | 0;
      case 0x341: return this.mepc | 0;
      case 0x342: return this.mcause | 0;
      case 0x343: return this.mtval | 0;
      case 0x800: return this.mstatus & 0x88;
      case 0x804: return this.intsyscr;
      case 0xbc0: return this.corecfgr | 0;
      case 0xb00: case 0xc00: case 0xc01: return this.cycles % 4294967296 | 0;
      case 0xb80: case 0xc80: case 0xc81: return Math.floor(this.cycles / 4294967296) | 0;
      case 0xb02: case 0xc02: return this.instret % 4294967296 | 0;
      case 0xb82: case 0xc82: return Math.floor(this.instret / 4294967296) | 0;
      case 0xf11: return 0x00000612; // mvendorid: WCH ("WCH" in JEDEC terms is not published)
      case 0xf12: return 0;
      case 0xf13: return 0;
      case 0xf14: return 0;
      default: return this.csrOther.get(n) ?? 0;
    }
  }

  csrWrite(n, v) {
    v |= 0;
    switch (n) {
      case 0x300: this.mstatus = v & 0x1888 | 0x1800; this.bus.irqCheck?.(); return;
      case 0x305: this.mtvec = v >>> 0; return;
      case 0x340: this.mscratch = v; return;
      case 0x341: this.mepc = (v & ~1) >>> 0; return;
      case 0x342: this.mcause = v >>> 0; return;
      case 0x343: this.mtval = v >>> 0; return;
      case 0x800: this.mstatus = (this.mstatus & ~0x88) | (v & 0x88); this.bus.irqCheck?.(); return;
      case 0x804:
        this.intsyscr = v & 0x23;
        if (v & 2) this.bus.diag?.('INESTEN (interrupt nesting) set: the simulator does not nest interrupts');
        return;
      case 0xbc0: this.corecfgr = v; return;
      default:
        if ((n >> 10) === 3) return; // read-only range
        this.csrOther.set(n, v);
    }
  }

  /* ------------------------------ execution --------------------------- */

  illegal(inst, pc) {
    this.bus.diag?.(`illegal instruction 0x${(inst >>> 0).toString(16)} at 0x${pc.toString(16)}`);
    this.trap(EXC_ILLEGAL, inst, pc);
  }

  /* Run until cycles >= limit or the core sleeps. The bus may lower
     this.limit while running (a peripheral event got closer). */
  run(limit) {
    const x = this.x, bus = this.bus;
    this.stopped = false;
    this.limit = limit;
    while (this.cycles < this.limit && !this.stopped) {
      if (bus.irqPending) {
        const n = bus.irq(this.mstatus & 8);
        if (n >= 0) { this.waiting = false; this.trap(-n, 0, this.pc); continue; }
      }
      if (this.waiting) { // WFI: the chip decides how long to sleep
        if (!bus.wfi()) return;
        continue;
      }
      const pc = this.pc;
      let inst, npc;
      try {
        if (pc & 1) { this.trap(EXC_FETCH_MISALIGNED, pc, pc); continue; }
        inst = bus.fetch16(pc);
        if ((inst & 3) === 3) { inst |= bus.fetch16(pc + 2) << 16; npc = pc + 4; }
        else { const c = inst; inst = CEXP[c]; npc = pc + 2; if (!inst) { this.illegal(c, pc); continue; } }
      } catch (e) {
        if (e instanceof BusFault) { bus.diag?.(e.message); this.trap(EXC_FETCH_FAULT, pc, pc); continue; }
        throw e;
      }
      // ex: the core's extra cycles (loads, taken branches, jumps), hidden behind a fetch from flash
      let ex = 1;
      if (pc < this.flashEnd) {
        const w = pc & ~3;
        let c = 0;
        if (this.redirect) { c = this.flashBranch + this.flashWord; this.fWord = w; }
        else if (w !== this.fWord) { c = this.flashWord; this.fWord = w; }
        if ((pc & 2) && npc - pc === 4) { c += this.flashWord; this.fWord = w + 4; } // across two words
        this.cycles += c;
        ex = 0;
      } else this.cycles += 1;
      this.redirect = false;
      this.instret++;
      const op = inst & 0x7f, rd = (inst >> 7) & 31, f3 = (inst >> 12) & 7, rs1 = (inst >> 15) & 31,
        rs2 = (inst >> 20) & 31;
      try {
        switch (op) {
          case 0x37: if (rd) x[rd] = inst & 0xfffff000; break; // lui
          case 0x17: if (rd) x[rd] = (pc + (inst & 0xfffff000)) | 0; break; // auipc
          case 0x6f: { // jal
            const imm = ((inst >> 11) & 0xfff00000) | (inst & 0xff000) | ((inst >> 9) & 0x800) | ((inst >> 20) & 0x7fe);
            if (rd) x[rd] = npc;
            npc = (pc + imm) >>> 0;
            this.cycles += ex;
            this.redirect = true;
            break;
          }
          case 0x67: { // jalr
            const t = ((x[rs1] + (inst >> 20)) & ~1) >>> 0;
            if (rd) x[rd] = npc;
            npc = t;
            this.cycles += ex;
            this.redirect = true;
            break;
          }
          case 0x63: { // branches
            const a = x[rs1], b = x[rs2];
            let take;
            switch (f3) {
              case 0: take = a === b; break;
              case 1: take = a !== b; break;
              case 4: take = a < b; break;
              case 5: take = a >= b; break;
              case 6: take = (a >>> 0) < (b >>> 0); break;
              case 7: take = (a >>> 0) >= (b >>> 0); break;
              default: this.illegal(inst, pc); continue;
            }
            if (take) {
              const imm = ((inst >> 19) & 0xfffff000) | ((inst << 4) & 0x800) | ((inst >> 20) & 0x7e0) | ((inst >> 7) & 0x1e);
              npc = (pc + imm) >>> 0;
              this.cycles += ex;
              this.redirect = true;
            }
            break;
          }
          case 0x03: { // loads
            const a = (x[rs1] + (inst >> 20)) >>> 0;
            let v;
            switch (f3) {
              case 0: v = (bus.rd8(a) << 24) >> 24; break;
              case 1: v = (bus.rd16(a) << 16) >> 16; break;
              case 2: v = bus.rd32(a) | 0; break;
              case 4: v = bus.rd8(a) & 0xff; break;
              case 5: v = bus.rd16(a) & 0xffff; break;
              default: this.illegal(inst, pc); continue;
            }
            if (rd) x[rd] = v;
            this.cycles += a < this.flashEnd ? ex + this.flashData : ex;
            break;
          }
          case 0x23: { // stores
            const a = (x[rs1] + (((inst >> 20) & ~31) | ((inst >> 7) & 31))) >>> 0;
            switch (f3) {
              case 0: bus.wr8(a, x[rs2] & 0xff); break;
              case 1: bus.wr16(a, x[rs2] & 0xffff); break;
              case 2: bus.wr32(a, x[rs2]); break;
              default: this.illegal(inst, pc); continue;
            }
            break;
          }
          case 0x13: { // op-imm
            const a = x[rs1], imm = inst >> 20;
            let v;
            switch (f3) {
              case 0: v = (a + imm) | 0; break;
              case 1: if (inst >>> 25) { this.illegal(inst, pc); continue; } v = a << rs2; break;
              case 2: v = a < imm ? 1 : 0; break;
              case 3: v = (a >>> 0) < (imm >>> 0) ? 1 : 0; break;
              case 4: v = a ^ imm; break;
              case 5:
                if ((inst >>> 25) === 0x20) v = a >> rs2;
                else if ((inst >>> 25) === 0) v = a >>> rs2 | 0;
                else { this.illegal(inst, pc); continue; }
                break;
              case 6: v = a | imm; break;
              default: v = a & imm;
            }
            if (rd) x[rd] = v;
            break;
          }
          case 0x33: { // op
            const a = x[rs1], b = x[rs2], f7 = inst >>> 25;
            let v;
            if (f7 === 1) { // M
              switch (f3) {
                case 0: v = Math.imul(a, b); break;
                case 1: v = (mulhu(a, b) - (a < 0 ? b : 0) - (b < 0 ? a : 0)) | 0; break;
                case 2: v = (mulhu(a, b) - (a < 0 ? b : 0)) | 0; break;
                case 3: v = mulhu(a, b); break;
                case 4: v = b === 0 ? -1 : (a === -0x80000000 && b === -1) ? a : (a / b) | 0; this.cycles += 8; break;
                case 5: v = b === 0 ? -1 : ((a >>> 0) / (b >>> 0)) | 0; this.cycles += 8; break;
                case 6: v = b === 0 ? a : (a === -0x80000000 && b === -1) ? 0 : (a % b) | 0; this.cycles += 8; break;
                default: v = b === 0 ? a : ((a >>> 0) % (b >>> 0)) | 0; this.cycles += 8;
              }
            } else if (f7 === 0) {
              switch (f3) {
                case 0: v = (a + b) | 0; break;
                case 1: v = a << (b & 31); break;
                case 2: v = a < b ? 1 : 0; break;
                case 3: v = (a >>> 0) < (b >>> 0) ? 1 : 0; break;
                case 4: v = a ^ b; break;
                case 5: v = (a >>> (b & 31)) | 0; break;
                case 6: v = a | b; break;
                default: v = a & b;
              }
            } else if (f7 === 0x20 && f3 === 0) v = (a - b) | 0;
            else if (f7 === 0x20 && f3 === 5) v = a >> (b & 31);
            else { this.illegal(inst, pc); continue; }
            if (rd) x[rd] = v;
            break;
          }
          case 0x0f: break; // fence, fence.i: nothing is cached here
          case 0x2f: { // A
            if (f3 !== 2) { this.illegal(inst, pc); continue; }
            const a = x[rs1] >>> 0, f5 = inst >>> 27;
            if (a & 3) { bus.diag?.(`misaligned atomic at 0x${a.toString(16)}`); this.trap(EXC_STORE_FAULT, a, pc); continue; }
            if (f5 === 2) { x[rd] = bus.rd32(a) | 0; this.reservation = a; if (!rd) x[0] = 0; break; } // lr.w
            if (f5 === 3) { // sc.w
              const ok = this.reservation === a;
              if (ok) bus.wr32(a, x[rs2]);
              if (rd) x[rd] = ok ? 0 : 1;
              this.reservation = -1;
              break;
            }
            const old = bus.rd32(a) | 0, b = x[rs2];
            let v;
            switch (f5) {
              case 1: v = b; break; // amoswap
              case 0: v = (old + b) | 0; break;
              case 4: v = old ^ b; break;
              case 12: v = old & b; break;
              case 8: v = old | b; break;
              case 16: v = old < b ? old : b; break;
              case 20: v = old > b ? old : b; break;
              case 24: v = (old >>> 0) < (b >>> 0) ? old : b; break;
              case 28: v = (old >>> 0) > (b >>> 0) ? old : b; break;
              default: this.illegal(inst, pc); continue;
            }
            bus.wr32(a, v);
            if (rd) x[rd] = old;
            this.cycles += ex;
            break;
          }
          case 0x73: { // system
            if (f3 === 0) {
              if (inst === 0x00000073) { this.trap(EXC_ECALL_M, 0, pc); continue; }
              if (inst === 0x00100073) { this.trap(EXC_BREAK, pc, pc); continue; }
              if (inst === 0x30200073) { this.mret(); continue; }
              if (inst === 0x10500073) { this.pc = npc; this.waiting = true; this.redirect = true; continue; } // wfi
              this.illegal(inst, pc); continue;
            }
            const csr = inst >>> 20;
            const src = f3 & 4 ? rs1 : x[rs1];
            const old = this.csrRead(csr);
            switch (f3 & 3) {
              case 1: this.csrWrite(csr, src); break;
              case 2: if (rs1) this.csrWrite(csr, old | src); break;
              case 3: if (rs1) this.csrWrite(csr, old & ~src); break;
              default: this.illegal(inst, pc); continue;
            }
            if (rd) x[rd] = old;
            break;
          }
          default: this.illegal(inst, pc); continue;
        }
      } catch (e) {
        if (e instanceof BusFault) {
          bus.diag?.(`${e.message} (pc 0x${pc.toString(16)})`);
          this.trap(e.kind === 'store' ? EXC_STORE_FAULT : EXC_LOAD_FAULT, e.addr, pc);
          continue;
        }
        throw e;
      }
      if (this.resetMid) { this.resetMid = false; continue; } // reset by this instruction: pc stays 0
      this.pc = npc >>> 0;
    }
  }
}
