/*
 * ch592.mjs: the WCH CH592 microcontroller, enough of it to run the KC-USB
 * firmware binary unchanged.
 *
 * Everything here follows the CH592 datasheet V1.9
 * (datasheets/CH592X_datasheet.md); section numbers are given per block.
 * What isn't documented there (the flash controller's command interface)
 * follows the code that drives it on the chip: the firmware's src/flashctl.cpp,
 * and WCH's EVT.
 *
 * Modelled: CPU (rv32.mjs), 512 KB flash with the DataFlash and a stand-in
 * for the ROM bootloader, 26 KB RAM in its two blocks, safe access, the
 * clock tree and Fsys, sleep/halt/idle with the power plan and GPIO wake,
 * GPIO (direction, output, pull-up, pull-down/20 mA, digital-input
 * disable, the debug pins, PB22/PB23 on interrupt bits 8/9), the 4 timers
 * in timing mode, SysTick, PFIC, the watchdog, the flash controller, the
 * ADC (VBAT, temperature and pin channels), the RTC counter, the battery
 * detector, reset causes, the USB controller in device mode with a
 * computer at the other end (usb.mjs, since 2026-11-25). Not modelled:
 * UART, SPI, I2C, PWMx, LCD, touch-key, BLE, timer PWM/capture. Touching
 * them is reported as a diagnostic, not silently ignored.
 *
 * The board (board.mjs) supplies pin input levels and the supply voltage,
 * and gets told when the pins change.
 */
import { RV32, BusFault } from './rv32.mjs';
import { UsbController, UsbHost } from './usb.mjs';

export const FLASH_SIZE = 0x80000;
const RADIO_BASE = 0x4000c000, RADIO_END = 0x4000e000;
export const DATAFLASH = 0x70000, DATAFLASH_END = 0x78000, BOOTLOADER = 0x78000;

/* The CodeFlash reads through a scrambler: each byte reads as its cells XOR
   a key, so an erased byte (cells all ones) reads as codeErased(a), a 4-byte
   pattern, not 0xff, and a byte written as 0xff has bits written. Three
   CH59x write-ups describe it (one shows a9 bd f9 f3 at 0x5000); the first
   boards refused every file while the bootloader read erased flash as 0xff
   (2026-11-24). The real key is unknown; this one turns a byte each 4 KB
   sector. The DataFlash reads through it too, as the word F3F9BDA9 at every
   address (measured: the whole save area after an erase on board
   1706ca506c544dab, 2026-11-25; the USB link's restore had expected 0xff and
   failed there, while this model still read 0xff and passed). */
const CODE_PATTERN = [0xa9, 0xbd, 0xf9, 0xf3];
export function codeErased(a) { return CODE_PATTERN[(a + (a >>> 12)) & 3]; }
export function dataErased(a) { return CODE_PATTERN[a & 3]; }
/* Erased, as the chip reads it at a: CodeFlash or DataFlash. */
const erasedAt = (a) => (a < DATAFLASH ? codeErased(a) : dataErased(a));
/* Where the firmware's B + USB jump (firmware/src/kcrom.h) copies the ROM
   bootloader from (ROM_COPY_FROM), and where it enters the copy in RAM when
   its patches don't fit, as on this stand-in, which holds no code (ROM_MAIN,
   as a RAM offset). */
const ROM_COPY = 0x78094, ROM_MAIN_RAM = 0x4e8a;
export const RAM_BASE = 0x20000000, RAM_SIZE = 0x6800, RAM2K = 0x6000;
const HSE_HZ = 32e6, PLL_HZ = 480e6, LSI_HZ = 32768;
const RTC_WRAP = 0xA8C00000; // 43200 x 65536: R16_RTC_CNT_2S comes round after 43200 (WCH's RTC_MAX_COUNT)

/* GPIO that exist on the CH592X (section 7.1): PA4-PA15; PB0, 4, 6, 7, 10-15, 22, 23 */
export const PA_PINS = 0xfff0, PB_PINS = 0xc0fcd1;

/* IRQ numbers, table 3-1 */
export const IRQ = { SYSTICK: 12, SWI: 14, TMR0: 16, GPIOA: 17, GPIOB: 18, SPI0: 19, USB: 22, TMR1: 24, TMR2: 25,
  UART0: 26, UART1: 27, RTC: 28, ADC: 29, I2C: 30, PWMX: 31, TMR3: 32, UART2: 33, UART3: 34, WDOG_BAT: 35 };

/* Registers written only in safe access mode (RWA/WA, sections 4-6). */
const SAFE_REGS = new Set([0x08, 0x09, 0x0a, 0x0b, 0x0c, 0x0d, 0x0e, 0x0f, 0x14, 0x20, 0x21, 0x22, 0x23, 0x24, 0x25,
  0x2c, 0x2d, 0x2e, 0x2f, 0x31, 0x34, 0x35, 0x36, 0x37, 0x44, 0x46, 0x4a, 0x4b, 0x4e, 0x53]);
const SAFE_NAMES = { 0x08: 'R32_CLK_SYS_CFG', 0x0c: 'R8_SLP_CLK_OFF0', 0x0d: 'R8_SLP_CLK_OFF1', 0x0e: 'R8_SLP_WAKE_CTRL',
  0x0f: 'R8_SLP_POWER_CTRL', 0x14: 'R32_SLEEP_CTRL3', 0x20: 'R16_POWER_PLAN', 0x22: 'R16_AUX_POWER_ADJ',
  0x24: 'R8_BAT_DET_CTRL', 0x25: 'R8_BAT_DET_CFG', 0x2c: 'R16_INT32K_TUNE', 0x2e: 'R8_XT32K_TUNE',
  0x2f: 'R8_CK32K_CONFIG', 0x31: 'R8_RTC_MODE_CTRL', 0x34: 'R32_RTC_TRIG', 0x44: 'R8_GLOB_ROM_CFG',
  0x46: 'R8_RST_WDOG_CTRL', 0x4a: 'R32_MISC_CTRL', 0x4b: 'R8_PLL_CONFIG', 0x4e: 'R8_XT32M_TUNE',
  0x53: 'R8_OSC_CAL_CTRL' };
const SAFE_WINDOW = 112; // Tsys, section 4.2 ("about 112"; 4.3 says "about 16": one step of RB_SAFE_ACC_TIMER)

/* Flash timings, section 20.6 (typical) */
const T_PROGRAM_NS = 2e6, T_ERASE_NS = 16e6;

/* Reading flash, in cycles, by R8_FLASH_CFG's low 3 bits (the register isn't
   documented). Measured on a CH592 at 16 MHz from the crystal, 2026-11-12:
   word = one aligned 32-bit word of code; branch = more
   for a taken branch, jump, trap or mret into flash code; data = more for a
   data read from flash (rv32.mjs, "Timing"). 0x51 is WCH's value for
   our clock (HSE/2, firmware/src/chip.h), 0x52 its PLL one, 0x07 the reset value. Others
   aren't measured: they get the reset value's, with a diagnostic. 0x50 ran
   the chip off the rails. Measured at 16 MHz only; used at any clock. */
const FLASH_TIMING = {
  1: { word: 8.23, branch: 26.1, data: 3.42 },
  2: { word: 12.23, branch: 38.2, data: 7.49 },
  7: { word: 18.0, branch: 56.1, data: 13.36 },
};

/* ---------------------------------------------------------------------- */

class Timer {
  constructor(chip, name, irq) { this.chip = chip; this.name = name; this.irq = irq; this.reset(); }
  reset() { this.ctrl = 0x02; this.ie = 0; this.flag = 0; this.end = 0; this.pwm = 0; this.base = 0; this.held = 0; this.running = false; }
  get clocked() { return this.running && !this.chip.timerGated(this.name); }
  period() { return this.end > 0 ? this.end : 1 << 26; }
  /* Due by the same sum as nextEvent(): cycles are fractional (flash timing), and c - base >= p can
     round false where base + p <= c holds, which left the scheduler waiting on an event no one took
     (time stood still; 2026-11-13). */
  sync(c) {
    if (!this.running) return;
    const p = this.period();
    if (c >= this.base + p) {
      let n = Math.floor((c - this.base) / p);
      if (n < 1) n = 1;
      else if (c >= this.base + (n + 1) * p) n++;
      this.base += n * p;
      this.flag |= 1; // RB_TMR_IF_CYC_END
    }
  }
  count(c) { this.sync(c); return this.running ? c - this.base : this.held; }
  nextEvent() { return this.running ? this.base + this.period() : Infinity; }
  start(c, from) { this.running = true; this.base = c - from; }
  stop(c) { this.held = this.count(c); this.running = false; }
  rd(off, c) {
    this.sync(c);
    switch (off) {
      case 0x00: return this.ctrl;
      case 0x02: return this.ie;
      case 0x04: return this.pwm;
      case 0x06: return this.flag;
      case 0x07: return 0;
      case 0x08: return this.count(c) & 0x3ffffff;
      case 0x0c: return this.end;
      default: return 0;
    }
  }
  wr(off, v, c, size) {
    this.sync(c);
    switch (off) {
      case 0x00: {
        v &= 0xff;
        if (v & 0x01) this.chip.diag(`${this.name}: capture/count mode is not modelled`);
        if (v & 0x08) this.chip.diag(`${this.name}: PWM output is not modelled`);
        this.ctrl = v;
        if (v & 0x02) { this.running = false; this.held = 0; this.flag = 0; } // RB_TMR_ALL_CLEAR
        else if (v & 0x04) { if (!this.running) this.start(c, this.held); } // RB_TMR_COUNT_EN
        else if (this.running) this.stop(c);
        if (size === 4) this.ie = (v >>> 16) & 0x1f;
        break;
      }
      case 0x02: this.ie = v & 0x1f; break;
      case 0x04: this.pwm = v & 1; break;
      case 0x06: this.flag &= ~v; break; // RW1
      case 0x0c: // writing CNT_END clears COUNT (section 8.2)
        this.end = v & 0x3ffffff;
        if (this.running) this.base = c; else this.held = 0;
        break;
      case 0x10: this.chip.diag(`${this.name}: FIFO/PWM data is not modelled`); break;
      default: break;
    }
    this.chip.reschedule();
  }
  get line() { return (this.flag & this.ie) !== 0; }
}

/* ---------------------------------------------------------------------- */

export class CH592 {
  constructor(board, config = {}) {
    this.board = board;
    this.config = {
      debugEn: false,   // CFG_DEBUG_EN: true is the factory default (PB14/PB15 are TIO/TCK)
      resetEn: false,   // CFG_RESET_EN: PB23 = RST#
      bootEn: true,     // CFG_BOOT_EN: ROM bootloader checks the download pin at power-on
      downloadPin: 'PB22', // DOWNLOAD_CFG: PB22 (default) or PB11
      romBoot: 'fits', // the ROM bootloader: 'fits' = the build the firmware's jump is written for (2.30), 'other' = another
      flashTiming: true, // code in flash waits for the flash as on the chip (FLASH_TIMING); false: one cycle, as RAM
      uid: [0x53, 0x49, 0x4d, 0x4b, 0x43, 0x55, 0x53, 0x42], // the chip's unique ID ("SIMKCUSB"), at 0x7F018
      ...config,
    };
    this.flash = new Uint8Array(FLASH_SIZE).fill(0xff);
    this.eraseCode(0, DATAFLASH_END);
    this.ram = new Uint8Array(RAM_SIZE);
    this.cpu = new RV32(this);
    this.diagnostics = new Map(); // message -> count
    this.onDiag = null;
    this.onFlashWrite = null; // (addr, len) after program/erase
    this.onState = null;      // (state) when it changes
    this.symbols = new Map();
    this.state = 'off';
    this.t0Ns = 0;
    this.t0Cycles = 0;
    this.fsys = 6.4e6;
    /* The radio (BB, LL, RF: 0x4000C000-0x4000DFFF), in the standard image since 2026-11-15. Not a
       model of it: every register reads 0 and writes go nowhere (no interrupt, no packet sent or
       heard, no current drawn), which to the firmware is a board with no other board in range.
       TENNIS FOR TWO's card opens, searches and is left with B. (Registers that kept what was
       written made the firmware wait for the radio for ever: a watchdog reset.) Two boards
       playing are for the host tests (firmware/test/air.cpp) and the real boards. */
    this.radioWrites = 0;
    this.idleNs = 0;          // time spent waiting in WFI with the clocks on, in all
    this.resetFlag = 1;
    this.globResetKeep = 0;
    this.irqPending = false;
    this.deadline = Infinity;
    this.romTouched = false;
    this.usb = new UsbController(this);
    this.usbHost = new UsbHost(this); // a computer at the end of the cable: usbHost.connect()
    this.resetPeripherals();
  }

  diag(msg) {
    const n = (this.diagnostics.get(msg) || 0) + 1;
    this.diagnostics.set(msg, n);
    if (n === 1 && this.onDiag) this.onDiag(msg, this.nowNs());
  }

  setState(s) {
    if (this.state === s) return;
    this.state = s;
    this.board.pinsChanged?.(this); // the supply: a running chip draws 3.4 mA through the cell
    if (this.onState) this.onState(s);
  }

  /* ----------------------------- time ------------------------------- */

  nowNs() { return this.t0Ns + (this.cpu.cycles - this.t0Cycles) * 1e9 / this.fsys; }
  rebase() { this.t0Ns = this.nowNs(); this.t0Cycles = this.cpu.cycles; }
  cyclesAt(ns) { return this.t0Cycles + (ns - this.t0Ns) * this.fsys / 1e9; }
  computeFsys() {
    const cfg = this.clkSysCfg;
    const mode = (cfg >> 6) & 3, div = (cfg & 0x1f) || 32;
    if (mode === 3) return LSI_HZ;
    if (div === 1) { this.diag('R32_CLK_SYS_CFG: divider 1 turns HCLK off'); return LSI_HZ; }
    return (mode === 1 ? PLL_HZ : HSE_HZ) / div;
  }
  setClock(cfg) {
    this.rebase();
    this.clkSysCfg = cfg;
    const f = this.computeFsys();
    if (f > 80e6) this.diag(`Fsys ${f / 1e6} MHz is above the CH592's 80 MHz`);
    this.fsys = f;
  }

  /* ---------------------------- reset ------------------------------- */

  resetPeripherals() {
    if (this.cpu) this.rebase();
    this.safeOpenUntil = -1; this.safeStep = 0; this.safeOpenedAt = 0;
    this.clkSysCfg = 0x00140005;
    this.fsys = 6.4e6;
    this.slpClkOff = 0; this.slpWakeCtrl = 0x20; this.slpPowerCtrl = 0; this.sleepCtrl3 = 0;
    this.powerPlan = 0x31df; this.auxPowerAdj = 0; this.batDetCtrl = 0; this.batDetCfg = 0x02;
    this.int32kTune = 0x1011; this.xt32kTune = 0xc3; this.ck32kConfig = 0x02; this.xt32mTune = 0x32;
    this.pllConfig = 0x02; this.miscCtrl2 = 0; this.oscCalCtrl = 0x09;
    this.rtcFlagCtrl = 0x30; this.rtcModeCtrl = 0xc2; this.rtcTrig = 0; this.rtcOffset = 0;
    this.rtcMatchNs = Infinity; // the trigger's next match (RB_RTC_TRIG_EN)
    if (this.lsiHz === undefined) { this.lsiHz = LSI_HZ; this.rtcBaseNs = 0; this.rtcBaseCount = 0; } // the RTC runs through resets
    this.romCfg = 0; this.rstWdogCtrl = 0;
    this.wdBase = this.cpu.cycles; this.wdCount = 0;
    this.pinAlternate = 0; this.pinAnalogIe = 0; this.pinConfig2 = 0;
    this.pa = { dir: 0, out: 0, pu: 0, pd: 0, en: 0, mode: 0, edge: 0, iflag: 0, prev: 0 };
    this.pb = { dir: 0, out: 0, pu: 0, pd: 0, en: 0, mode: 0, edge: 0, iflag: 0, prev: 0 };
    this.tmr = [new Timer(this, 'TMR0', IRQ.TMR0), new Timer(this, 'TMR1', IRQ.TMR1),
      new Timer(this, 'TMR2', IRQ.TMR2), new Timer(this, 'TMR3', IRQ.TMR3)];
    this.stk = { ctlr: 0, sr: 0, cnt: 0, base: this.cpu.cycles, cmp: 0 };
    this.pfic = { ien: [0, 0], ipr: [0, 0], iact: [0, 0], prio: new Uint8Array(256), thresh: 0, idcfg: 0,
      fiaddr: [0, 0, 0, 0], sctlr: 0 };
    this.fl = { ctrl: 0, cfg: 0x07, data32: 0, rx: 0, cs: false, cmd: [], wel: false, busyUntil: 0, busyCycles: 0, sleep: false };
    this.setFlashCfg(0x07);
    this.adc = { channel: 0x0f, cfg: 0xa0, convert: 0, tem: 0, data: 0, doneAt: Infinity, intFlag: 0 };
    if (this.usb) { this.usb.reset(); this.usbHost.kick(); } // a reset takes the device off the bus
  }

  /* RPOR, or a wake from shutdown. */
  powerOn() {
    for (let i = 0; i < RAM_SIZE; i++) this.ram[i] = (Math.random() * 256) | 0; // SRAM powers up random
    this.globResetKeep = 0;
    this.rebase();
    this.t0Ns += 15e6; // Trpor, section 20.5: 11-20 ms before the code runs
    this.resetPeripherals();
    this.resetFlag = 1;
    this.romTouched = false;
    this.cpu.reset();
    this.board.pinsChanged?.(this);
    if (this.config.bootEn && this.downloadPinAsserted()) {
      this.setState('bootloader');
      this.diag('power-on with the download pin held: the ROM bootloader is waiting for a flasher');
      return;
    }
    this.setState('run');
    this.reschedule();
  }

  powerOff() {
    this.setState('off');
    this.cpu.waiting = false;
    this.board.pinsChanged?.(this);
  }

  /* Software (SR), watchdog (WTR) or manual (MR) reset: RAM is kept. */
  systemReset(flag, why, midInstruction = false) {
    this.diag(`reset: ${why}`);
    this.resetPeripherals();
    this.resetFlag = flag;
    this.cpu.reset(midInstruction);
    this.board.pinsChanged?.(this);
    this.setState('run');
    this.reschedule();
  }

  downloadPinAsserted() {
    // The ROM reads the pin with its pull-up on: held low = download mode.
    const [port, bit] = this.config.downloadPin === 'PB11' ? ['b', 11] : ['b', 22];
    return this.board.inputLevel(port, bit, { pu: true, pd: false }) === 0;
  }

  /* ---------------------------- memory ------------------------------ */

  /* Instruction fetches and reads hit this on every access, so it's two
     plain comparisons: the controller is in command mode (CTRL != 0), or
     a program/erase is still running (until busyCycles). */
  flashBusy() { return this.fl.ctrl !== 0 || this.cpu.cycles < this.fl.busyCycles; }

  fetch16(a) {
    if (a < FLASH_SIZE) {
      if (this.flashBusy()) {
        this.diag(`instruction fetch from flash at 0x${a.toString(16)} while the flash controller is busy`);
        throw new BusFault(a, 'fetch');
      }
      if (a >= BOOTLOADER) { this.romTouched = true; return 0; }
      return this.flash[a] | (this.flash[a + 1] << 8);
    }
    const r = a - RAM_BASE;
    if (r >= 0 && r < RAM_SIZE - 1) {
      if (r === ROM_MAIN_RAM && this.romTouched) { this.enterRomBootloader(); return 0x0001; } // c.nop, then stop
      return this.ram[r] | (this.ram[r + 1] << 8);
    }
    throw new BusFault(a, 'fetch');
  }

  /* The bootloader area as the firmware reads it: WCH's bytes aren't ours to
     ship, so a stand-in, zero but for its first copied word, which is the
     fingerprint the firmware expects (kc_rom_boot_sum, hw::romBootloaderSum():
     words times 2i + 1, the first one's weight 1). config.romBoot 'other'
     makes it another bootloader's. */
  romRead(a, n) {
    const uid = this.config.uid; // 8 bytes at 0x7F018 (hw::uid)
    const w = (at) => (at === ROM_COPY ? this.romBootSum()
      : at === 0x7f018 ? (uid[0] | uid[1] << 8 | uid[2] << 16 | uid[3] << 24) >>> 0
      : at === 0x7f01c ? (uid[4] | uid[5] << 8 | uid[6] << 16 | uid[7] << 24) >>> 0 : 0);
    let v = 0;
    for (let i = n - 1; i >= 0; i--) {
      const at = a + i;
      v = (v << 8) | ((w(at & ~3) >>> ((at & 3) * 8)) & 0xff);
    }
    return v >>> 0;
  }
  romBootSum() {
    const s = this.symbols?.get('kc_rom_boot_sum');
    let sum = 0;
    if (s && s.addr + 4 <= FLASH_SIZE) sum = (this.flash[s.addr] | (this.flash[s.addr + 1] << 8) | (this.flash[s.addr + 2] << 16) | (this.flash[s.addr + 3] << 24)) >>> 0;
    return this.config.romBoot === 'other' ? (sum ^ 0x5a5a5a5a) >>> 0 : sum;
  }

  enterRomBootloader() {
    this.setState('bootloader');
    this.diag('ROM jump: the firmware handed over to the ROM bootloader (wch_flash.py would see the chip now)');
    this.cpu.stopped = true;
  }

  rd8(a) {
    const r = a - RAM_BASE;
    if (r >= 0 && r < RAM_SIZE) return this.ram[r];
    if (a < FLASH_SIZE) return this.flashRead(a, 1);
    return this.mmioRead(a, 1) & 0xff;
  }
  rd16(a) {
    const r = a - RAM_BASE;
    if (r >= 0 && r < RAM_SIZE - 1) {
      if (r & 1) this.diag('misaligned 16-bit load');
      return this.ram[r] | (this.ram[r + 1] << 8);
    }
    if (a < FLASH_SIZE) return this.flashRead(a, 2);
    return this.mmioRead(a, 2) & 0xffff;
  }
  rd32(a) {
    const r = a - RAM_BASE;
    if (r >= 0 && r < RAM_SIZE - 3) {
      if (r & 3) this.diag('misaligned 32-bit load');
      return (this.ram[r] | (this.ram[r + 1] << 8) | (this.ram[r + 2] << 16) | (this.ram[r + 3] << 24)) >>> 0;
    }
    if (a < FLASH_SIZE) return this.flashRead(a, 4);
    return this.mmioRead(a, 4) >>> 0;
  }
  flashRead(a, n) {
    if (this.flashBusy()) {
      this.diag(`read from flash at 0x${a.toString(16)} while the flash controller is busy`);
      return n === 4 ? 0xffffffff : n === 2 ? 0xffff : 0xff;
    }
    if (a >= BOOTLOADER) { this.romTouched = true; return this.romRead(a, n); }
    let v = 0;
    for (let i = n - 1; i >= 0; i--) v = (v << 8) | this.flash[a + i];
    return v >>> 0;
  }
  wr8(a, v) {
    const r = a - RAM_BASE;
    if (r >= 0 && r < RAM_SIZE) { this.ram[r] = v; return; }
    this.mmioWrite(a, v & 0xff, 1);
  }
  wr16(a, v) {
    const r = a - RAM_BASE;
    if (r >= 0 && r < RAM_SIZE - 1) { this.ram[r] = v; this.ram[r + 1] = v >> 8; return; }
    this.mmioWrite(a, v & 0xffff, 2);
  }
  wr32(a, v) {
    const r = a - RAM_BASE;
    if (r >= 0 && r < RAM_SIZE - 3) {
      this.ram[r] = v; this.ram[r + 1] = v >> 8; this.ram[r + 2] = v >> 16; this.ram[r + 3] = v >> 24; return;
    }
    this.mmioWrite(a, v >>> 0, 4);
  }

  /* MMIO is handled per byte lane, so 8/16/32-bit accesses all work. */
  mmioRead(a, size) {
    if (a < FLASH_SIZE || (a >= 0x00080000 && a < 0x20000000)) throw new BusFault(a, 'load');
    if (a >= 0x40001000 && a < 0x40001100) return this.sysRead(a & 0xff, size);
    if (a >= 0x40001800 && a < 0x40001808) return this.flashCtlRead(a & 0xf, size);
    if (a >= 0x40002000 && a < 0x40003000) {
      const t = this.tmr[(a >> 10) & 3];
      return t.rd(a & 0x3ff, this.cpu.cycles);
    }
    if (a >= 0x40008000 && a < 0x40008400) {
      let v = 0;
      for (let i = size - 1; i >= 0; i--) v = (v << 8) | this.usb.read8((a & 0x3ff) + i);
      return v >>> 0;
    }
    if (a >= 0xe000e000 && a < 0xe000f000) return this.pficRead(a & 0xfff);
    if (a >= 0xe000f000 && a < 0xe000f020) return this.stkRead(a & 0x1f);
    if (a >= RADIO_BASE && a < RADIO_END) return 0; // the radio: dead air (see the constructor)
    if (a >= 0x40000000 && a < 0x40010000) { this.diag(`read of unmodelled register 0x${a.toString(16)}`); return 0; }
    if (a >= 0xe0000000 && a < 0xe0010000) return 0; // debug module
    throw new BusFault(a, 'load');
  }
  mmioWrite(a, v, size) {
    if (a < FLASH_SIZE) {
      this.diag(`store to flash address 0x${a.toString(16)} (flash is written through the controller)`);
      throw new BusFault(a, 'store');
    }
    if (a >= 0x40001000 && a < 0x40001100) return this.sysWrite(a & 0xff, v, size);
    if (a >= 0x40001800 && a < 0x40001808) return this.flashCtlWrite(a & 0xf, v, size);
    if (a >= 0x40002000 && a < 0x40003000) {
      const t = this.tmr[(a >> 10) & 3];
      t.wr(a & 0x3ff, v, this.cpu.cycles, size);
      this.irqCheck();
      return;
    }
    if (a >= 0x40008000 && a < 0x40008400) {
      for (let i = 0; i < size; i++) this.usb.write8((a & 0x3ff) + i, (v >>> (8 * i)) & 0xff);
      this.irqCheck();
      return;
    }
    if (a >= 0xe000e000 && a < 0xe000f000) return this.pficWrite(a & 0xfff, v, size);
    if (a >= 0xe000f000 && a < 0xe000f020) return this.stkWrite(a & 0x1f, v);
    if (a >= RADIO_BASE && a < RADIO_END) { this.radioWrites++; return; } // counted: the tests see when the firmware touches the radio
    if (a >= 0x40000000 && a < 0x40010000) { this.diag(`write to unmodelled register 0x${a.toString(16)}`); return; }
    if (a >= 0xe0000000 && a < 0xe0010000) return;
    throw new BusFault(a, 'store');
  }

  /* ------------------------- SYS block 0x40001000 -------------------- */

  safeOpen() { return this.cpu.cycles <= this.safeOpenUntil; }

  sysRead(off, size) {
    if (size > 1) {
      let v = 0;
      for (let i = size - 1; i >= 0; i--) v = (v << 8) | (this.sysRead8(off + i) & 0xff);
      return v >>> 0;
    }
    return this.sysRead8(off);
  }

  sysWrite(off, v, size) {
    if (size > 1 && off >= 0x90 && off < 0xe0) return this.gpioWrite(off, v, size);
    // Wider accesses split into byte lanes; registers keep their own width.
    if (size === 1) return this.sysWrite8(off, v, v, 1);
    for (let i = 0; i < size; i++) this.sysWrite8(off + i, (v >>> (8 * i)) & 0xff, v, size, i);
  }

  sysRead8(off) {
    if (off >= 0x90 && off < 0xe0) return this.gpioRead8(off);
    const c = this.cpu.cycles;
    switch (off) {
      case 0x08: return this.clkSysCfg & 0xff;
      case 0x09: return (this.clkSysCfg >> 8) & 0xff;
      case 0x0a: return (this.clkSysCfg >> 16) & 0xff;
      case 0x0b: return 0;
      case 0x0c: return this.slpClkOff & 0xff;
      case 0x0d: return (this.slpClkOff >> 8) & 0xff;
      case 0x0e: return this.slpWakeCtrl;
      case 0x0f: return this.slpPowerCtrl;
      case 0x14: return this.sleepCtrl3 & 0xff;
      case 0x18: return this.pinAlternate & 0xff;
      case 0x19: return this.pinAlternate >> 8;
      case 0x1a: return this.pinAnalogIe & 0xff;
      case 0x1b: return this.pinAnalogIe >> 8;
      case 0x1c: case 0x1d: case 0x1e: case 0x1f: return (this.pinConfig2 >>> (8 * (off - 0x1c))) & 0xff;
      case 0x20: return this.powerPlan & 0xff;
      case 0x21: return this.powerPlan >> 8;
      case 0x22: return this.auxPowerAdj & 0xff;
      case 0x23: return this.auxPowerAdj >> 8;
      case 0x24: return this.batDetCtrl;
      case 0x25: return this.batDetCfg;
      case 0x26: return this.batStatus();
      case 0x2c: return this.int32kTune & 0xff;
      case 0x2d: return this.int32kTune >> 8;
      case 0x2e: return this.xt32kTune;
      case 0x2f: return this.ck32kConfig;
      case 0x30: this.rtcSync(); return this.rtcFlagCtrl;
      case 0x31: return this.rtcModeCtrl;
      case 0x34: case 0x35: case 0x36: case 0x37: return (this.rtcTrig >>> (8 * (off - 0x34))) & 0xff;
      case 0x38: case 0x39: case 0x3a: case 0x3b: case 0x3c: case 0x3d: case 0x3e: case 0x3f: {
        const t = this.rtcTicks(); // the LSI (this.lsiHz), runs in sleep
        const wr = ((t % RTC_WRAP) + RTC_WRAP) % RTC_WRAP;
        const cnt32k = wr % 65536, cnt2s = Math.floor(wr / 65536), day = Math.floor(t / RTC_WRAP) & 0x3fff;
        const words = [cnt32k, cnt2s, day & 0xffff, 0];
        const w = words[(off - 0x38) >> 1];
        return (off & 1) ? w >> 8 : w & 0xff;
      }
      case 0x40: { // R8_SAFE_ACCESS_SIG status
        if (!this.safeOpen()) return 0;
        return 0x0b | ((Math.min(7, ((c - this.safeOpenedAt) / 16) | 0)) << 4);
      }
      case 0x41: return 0x92; // R8_CHIP_ID
      case 0x42: return 0x0c; // R8_SAFE_ACCESS_ID
      case 0x43: return this.wdogCount();
      case 0x44: return this.romCfg | this.resetFlag; // R8_RESET_STATUS / R8_GLOB_ROM_CFG
      case 0x45: return 0xc8 | (this.config.debugEn ? 0x10 : 0) | (this.config.resetEn ? 0x04 : 0) |
        (this.config.bootEn ? 0x08 : 0) | 0x01; // R8_GLOB_CFG_INFO
      case 0x46: this.wdogSync(); return this.rstWdogCtrl;
      case 0x47: return this.globResetKeep;
      case 0x4a: return this.miscCtrl2; // byte 2 of R32_MISC_CTRL (WCH's CH592SFR.h; the PLL's power is R32_CLK_SYS_CFG, 0x0a)
      case 0x4b: return this.pllConfig;
      case 0x4e: return this.xt32mTune;
      case 0x50: return 0; case 0x51: return 0; case 0x52: return 0;
      case 0x53: return this.oscCalCtrl;
      case 0x58: return this.adc.channel;
      case 0x59: return this.adc.cfg;
      case 0x5a: this.adcSync(); return this.adc.convert;
      case 0x5b: return this.adc.tem;
      case 0x5c: this.adcSync(); return this.adc.data & 0xff;
      case 0x5d: this.adcSync(); return this.adc.data >> 8;
      case 0x5e: this.adcSync(); return this.adc.intFlag;
      default:
        this.diag(`read of unmodelled SYS register 0x400010${off.toString(16).padStart(2, '0')}`);
        return 0;
    }
  }

  sysWrite8(off, b, whole, size, lane = 0) {
    if (off >= 0x90 && off < 0xe0) return this.gpioWrite(off, b, 1);
    if (SAFE_REGS.has(off)) {
      if (!this.safeOpen()) {
        const name = SAFE_NAMES[off] || SAFE_NAMES[off & ~1] || SAFE_NAMES[off & ~3] || `0x400010${off.toString(16)}`;
        this.diag(`write to ${name} outside safe access: ignored, as on the chip (pc 0x${this.cpu.pc.toString(16)})`);
        return;
      }
      // No check against 4.3's "about 16 Tsys": with flash's real timing (2026-11-13) the firmware's
      // own writes from flash land 33-108 cycles after unlocking and work on the chip (SystemInit's
      // clock switch). 4.2's "about 112" holds; 16 is likely one step of RB_SAFE_ACC_TIMER (3 bits).
    }
    switch (off) {
      case 0x08: case 0x09: case 0x0a: case 0x0b: {
        const sh = 8 * (off - 0x08);
        this.setClock(((this.clkSysCfg & ~(0xff << sh)) | (b << sh)) >>> 0);
        this.reschedule();
        return;
      }
      case 0x0c: this.slpClkOff = (this.slpClkOff & 0xff00) | b; return;
      case 0x0d: this.slpClkOff = (this.slpClkOff & 0xff) | (b << 8); return;
      case 0x0e: this.slpWakeCtrl = b; return;
      case 0x0f: this.slpPowerCtrl = b & 0x73; return;
      case 0x14: this.sleepCtrl3 = b & 1; return;
      case 0x18: case 0x19: {
        const sh = 8 * (off - 0x18);
        this.pinAlternate = (this.pinAlternate & ~(0xff << sh)) | (b << sh);
        if (this.pinAlternate & 0x0477) this.diag('R16_PIN_ALTERNATE: peripheral pin remapping (no such peripherals are modelled)');
        this.pinsChanged();
        return;
      }
      case 0x1a: case 0x1b: {
        const sh = 8 * (off - 0x1a);
        this.pinAnalogIe = (this.pinAnalogIe & ~(0xff << sh)) | (b << sh);
        this.pinsChanged();
        this.usbHost.kick(); // the USB pins and the D+ pull-up: on the bus or off
        return;
      }
      case 0x1c: case 0x1d: case 0x1e: case 0x1f: {
        const sh = 8 * (off - 0x1c);
        this.pinConfig2 = ((this.pinConfig2 & ~(0xff << sh)) | (b << sh)) >>> 0;
        this.gpioEval();
        return;
      }
      case 0x20: case 0x21: {
        const sh = 8 * (off - 0x20);
        this.powerPlan = (this.powerPlan & ~(0xff << sh)) | (b << sh);
        if (this.powerPlan & 0x0200) this.diag('RB_PWR_DCDC_EN set: the DC-DC switches VSW, which the KC-USB ties to VDCID');
        return;
      }
      case 0x22: case 0x23: return;
      case 0x24: this.batDetCtrl = b & 0x0f; return;
      case 0x25: this.batDetCfg = b & 3; return;
      case 0x2c: this.int32kTune = (this.int32kTune & 0xff00) | b; return;
      case 0x2d: this.int32kTune = (this.int32kTune & 0xff) | ((b & 0x1f) << 8); return;
      case 0x2e: this.xt32kTune = b; return;
      case 0x2f:
        this.ck32kConfig = b & 0x0f;
        if (b & 0x05) this.diag('the 32 kHz crystal (LSE) is on: PA10/PA11 become X32KI/X32KO, not GPIO');
        this.pinsChanged();
        return;
      case 0x30: // RB_RTC_TRIG_CLR / RB_RTC_TMR_CLR clear their flags
        this.rtcSync();
        if (b & 0x20) this.rtcFlagCtrl &= ~0x80;
        if (b & 0x10) this.rtcFlagCtrl &= ~0x40;
        this.irqCheck();
        return;
      case 0x31:
        this.rtcModeCtrl = b & 0x3f;
        if (b & 0x10) this.diag('RTC timing mode: not modelled');
        if (b & 0x40) this.rtcOffset = (this.rtcTrig & 0xffff) + 65536 * (this.rtcTrig >>> 16) - this.rtcTicksRaw();
        this.rtcSchedule(); this.reschedule();
        return;
      case 0x34: case 0x35: case 0x36: case 0x37: {
        const sh = 8 * (off - 0x34);
        this.rtcTrig = ((this.rtcTrig & ~(0xff << sh)) | (b << sh)) >>> 0;
        this.rtcSchedule(); this.reschedule();
        return;
      }
      case 0x40:
        if (b === 0x57) this.safeStep = 1;
        else if (b === 0xa8 && this.safeStep === 1) {
          this.safeOpenUntil = this.cpu.cycles + SAFE_WINDOW;
          this.safeOpenedAt = this.cpu.cycles;
          this.safeStep = 0;
        } else { this.safeOpenUntil = -1; this.safeStep = 0; }
        return;
      case 0x43: // R8_WDOG_COUNT: reload, clears the flag
        this.wdBase = this.cpu.cycles; this.wdCount = b; this.rstWdogCtrl &= ~0x10;
        this.reschedule(); this.irqCheck();
        return;
      case 0x44: {
        const was = this.romCfg;
        this.romCfg = b & 0xf0;
        if ((b & 0x80) && !(was & 0x80)) this.diag('RB_ROM_CODE_WE set: the code area is open for erase/program');
        return;
      }
      case 0x46: {
        this.wdogSync();
        if (b & 0x10) this.rstWdogCtrl &= ~0x10; // RW1
        this.rstWdogCtrl = (this.rstWdogCtrl & 0x10) | (b & 0x06);
        if (b & 0x01) { // RB_SOFTWARE_RESET
          this.systemReset((this.rstWdogCtrl & 0x02) ? this.resetFlag : 0, 'software reset (RB_SOFTWARE_RESET)', true);
          this.cpu.stopped = true;
        }
        this.reschedule(); this.irqCheck();
        return;
      }
      case 0x47: this.globResetKeep = b; return;
      case 0x4a: this.miscCtrl2 = b; return;
      case 0x4b: this.pllConfig = b & 0x7f; return;
      case 0x4e: this.xt32mTune = b & 0x73; return;
      case 0x53: this.oscCalCtrl = b; return;
      case 0x58: this.adc.channel = b & 0x0f; return;
      case 0x59: this.adc.cfg = b; return;
      case 0x5a: this.adcStart(b); return;
      case 0x5b: this.adc.tem = b; return;
      case 0x5e: return;
      default:
        this.diag(`write to unmodelled SYS register 0x400010${off.toString(16).padStart(2, '0')}`);
    }
  }

  timerGated(name) {
    const bit = { TMR0: 0, TMR1: 1, TMR2: 2, TMR3: 3 }[name];
    return (this.slpClkOff >> bit) & 1;
  }

  /* -------------------------------- RTC ------------------------------ */

  /* The count since power-on at the LSI's rate (this.lsiHz: 32768 unless a
     test or the page sets another, as the chip's is 20-48 kHz before
     calibration, datasheet 20.4); rtcTicks() with a LOAD's offset. The
     registers wrap it at RTC_WRAP. */
  rtcTicksRaw() { return this.rtcBaseCount + Math.floor((this.nowNs() - this.rtcBaseNs) * this.lsiHz / 1e9); }
  rtcTicks() { return this.rtcTicksRaw() + this.rtcOffset; }
  setLsiHz(hz) {
    const c = this.rtcTicksRaw();
    this.rtcBaseNs = this.nowNs(); this.rtcBaseCount = c; this.lsiHz = hz;
    this.rtcSchedule(); this.reschedule();
  }

  /* The trigger (6.4.4): RB_RTC_TRIG_FLAG when the wrapped count reaches
     R32_RTC_TRIG, then again a wrap later; the flag is the RTC interrupt's
     line and wakes a sleep with RB_SLP_RTC_WAKE. */
  rtcSchedule() {
    if (!(this.rtcModeCtrl & 0x20)) { this.rtcMatchNs = Infinity; return; }
    const t = this.rtcTicks(), w = ((t % RTC_WRAP) + RTC_WRAP) % RTC_WRAP;
    let d = ((this.rtcTrig - w) % RTC_WRAP + RTC_WRAP) % RTC_WRAP;
    if (d === 0) d = RTC_WRAP;
    const raw = t + d - this.rtcOffset; // the raw count at the match
    this.rtcMatchNs = this.rtcBaseNs + (raw - this.rtcBaseCount) * 1e9 / this.lsiHz;
  }
  rtcSync() {
    if (this.rtcMatchNs === Infinity || this.nowNs() < this.rtcMatchNs) return;
    this.rtcFlagCtrl |= 0x80;
    this.rtcSchedule(); // a wrap later
  }

  /* ----------------------------- watchdog --------------------------- */

  wdogCount() { this.wdogSync(); return (this.wdCount + Math.floor((this.cpu.cycles - this.wdBase) / 131072)) & 0xff; }
  wdogNext() { return this.wdBase + (256 - this.wdCount) * 131072; }
  wdogSync() {
    const c = this.cpu.cycles;
    let total = this.wdCount + Math.floor((c - this.wdBase) / 131072);
    if (total < 256 && c >= this.wdogNext()) total = 256; // due by wdogNext()'s sum (Timer.sync)
    if (total >= 256) { // overflowed 0xFF -> 0x00
      this.rstWdogCtrl |= 0x10;
      const steps = total - this.wdCount;
      this.wdBase += steps * 131072;
      this.wdCount = total & 0xff;
      if (this.rstWdogCtrl & 0x02) {
        this.systemReset(2, 'watchdog timeout (WTR)');
        this.cpu.stopped = true;
        return true;
      }
    }
    return false;
  }

  /* ------------------------------- ADC ------------------------------ */

  adcStart(b) {
    this.adc.intFlag = 0; // writing R8_ADC_CONVERT clears RB_ADC_IF_EOC
    this.adc.convert = (this.adc.convert & 0x80) | (b & 0x03);
    if (b & 1) {
      if (!(this.adc.cfg & 1)) this.diag('ADC started with RB_ADC_POWER_ON off');
      const div = [10, 4, 6, 8][(this.adc.cfg >> 6) & 3];
      this.adc.doneAt = this.nowNs() + 17 * div / HSE_HZ * 1e9; // 17 Tadc, section 15.3.1
      this.adc.convert &= 0x7f;
      this.reschedule();
    }
  }
  adcSync() {
    if (this.nowNs() < this.adc.doneAt) return;
    this.adc.doneAt = Infinity;
    const gain = ((this.adc.convert & 2) << 1) | ((this.adc.cfg >> 4) & 3);
    const ch = this.adc.channel, vref = 1.05;
    let vin;
    if (ch === 0x0e) vin = this.board.vcc(); // VBAT: the chip's own supply
    else if (ch === 0x0f) vin = 0.85; // temperature sensor, about 25 C (not calibrated)
    else vin = this.board.analogIn?.(ch, this) ?? 0;
    let code;
    if (this.adc.cfg & 4) code = 2048; // differential: not modelled
    else {
      // Table 15-2: V = (ADC / (2048 * A) + 1 - 1 / A) * Vref  ->  ADC = 2048 * A * (V / Vref - 1 + 1 / A)
      const A = [0.25, 0.5, 1, 2, 2, 4, 8, 16][gain];
      code = Math.round(2048 * A * (vin / vref - 1 + 1 / A));
    }
    code = Math.max(0, Math.min(4095, code + Math.round((Math.random() - 0.5) * 4)));
    this.adc.data = code;
    this.adc.convert = (this.adc.convert & ~1) | 0x80;
    this.adc.intFlag = 0x80;
    this.irqCheck();
  }

  batStatus() {
    const v = this.board.vcc();
    if (this.batDetCtrl & 0x02) { // low-power monitor, threshold 1.7-2.4 V
      const th = 1.7 + 0.1 * (((this.batDetCtrl & 1) << 2) | (this.batDetCfg & 3));
      return v < th ? 2 : 0;
    }
    if (this.batDetCtrl & 0x01) {
      const [lower, low] = [[1.7, 1.95], [1.9, 2.15], [2.1, 2.35], [2.3, 2.55]][this.batDetCfg & 3];
      return (v < low ? 2 : 0) | (v < lower ? 1 : 0);
    }
    return 0;
  }

  /* ------------------------------- GPIO ----------------------------- */

  debugActive() { return this.config.debugEn && !(this.pinAlternate & 0x2000); }

  /* Effective pin configuration seen by the board: 'out' with a level and
     drive, or 'in' with pulls. */
  pinCfg(port, bit) {
    if (this.state === 'off') return { mode: 'off' };
    const p = port === 'a' ? this.pa : this.pb;
    const m = 1 << bit;
    if (port === 'b' && (bit === 14 || bit === 15) && this.debugActive()) {
      return { mode: 'in', pu: bit === 14, pd: false, fn: bit === 14 ? 'TIO' : 'TCK' };
    }
    if (port === 'b' && bit === 23 && this.config.resetEn) return { mode: 'in', pu: true, pd: false, fn: 'RST' };
    if (port === 'a' && (bit === 10 || bit === 11) && (this.ck32kConfig & 0x01)) return { mode: 'analog', fn: 'LSE' };
    if (port === 'b' && (bit === 10 || bit === 11) && (this.pinAnalogIe & 0x80)) return { mode: 'in', pu: false, pd: false, fn: 'USB' };
    /* In the ROM bootloader the pins keep what they were left with: their reset values after a power-up
       (all floating), what kcrom::jump() set after a jump (the rescue light, LED (6,6)). WCH's code touches
       no matrix line (firmware/src/kcrom.h); until 2026-11-24 every pin read as floating here. */
    if (p.dir & m) return { mode: 'out', level: (p.out >> bit) & 1, drive20: ((p.pd >> bit) & 1) === 1 };
    return { mode: 'in', pu: ((p.pu >> bit) & 1) === 1, pd: ((p.pd >> bit) & 1) === 1 };
  }

  pinLevel(port, bit) {
    const cfg = this.pinCfg(port, bit);
    if (cfg.mode === 'out') return cfg.level;
    if (cfg.mode !== 'in') return 0;
    if (this.inputDisabled(port, bit)) return 0;
    return this.board.inputLevel(port, bit, cfg, this);
  }

  inputDisabled(port, bit) {
    const c = this.pinConfig2;
    if (port === 'a') return bit >= 4 && ((c >> bit) & 1) === 1;
    const map = { 0: 16, 4: 20, 6: 22, 7: 23, 22: 24, 23: 25, 10: 26, 11: 27, 12: 28, 13: 29, 14: 30, 15: 31 };
    return map[bit] !== undefined && ((c >>> map[bit]) & 1) === 1;
  }

  portPins(port) {
    const valid = port === 'a' ? PA_PINS : PB_PINS;
    let v = 0;
    for (let b = 0; b < 24; b++) if ((valid >> b) & 1 && this.pinLevel(port, b)) v |= 1 << b;
    return v >>> 0;
  }

  /* The PB interrupt registers are 16 bits; PB22/PB23 use bits 8/9. */
  static intBits(port, pins) { return port === 'a' ? pins & 0xffff : (pins & 0xfcd1) | ((pins >> 14) & 0x300); }
  static intPin(port, b) { return port === 'b' && (b === 8 || b === 9) ? b + 14 : b; }

  gpioEval() {
    for (const port of ['a', 'b']) {
      const p = port === 'a' ? this.pa : this.pb;
      if (!p.en) { p.prev = -1; continue; } // nothing armed: skip the pin reads (the scan writes ports constantly)
      const level = CH592.intBits(port, this.portPins(port));
      if (p.prev < 0) p.prev = level;
      const pol = CH592.intBits(port, p.out);
      const inputs = CH592.intBits(port, ~p.dir >>> 0);
      const en = p.en & inputs;
      const lvl = en & ~p.mode & ~(level ^ pol) & 0xffff;
      const changed = level ^ p.prev;
      const edgeAny = en & p.mode & p.edge & changed;
      const edgePol = en & p.mode & ~p.edge & changed & ~(level ^ pol);
      p.iflag |= (lvl | edgeAny | edgePol) & 0xffff;
      p.prev = level;
    }
    this.irqCheck();
  }

  gpioRead8(off) {
    const word = off & ~3, lane = off & 3;
    let v;
    if (off < 0xa0) { // interrupt registers, 16-bit
      const r = off & ~1, hi = off & 1;
      const val = { 0x90: this.pa.en, 0x92: this.pb.en, 0x94: this.pa.mode, 0x96: this.pb.mode, 0x98: this.pa.edge,
        0x9a: this.pb.edge, 0x9c: this.pa.iflag, 0x9e: this.pb.iflag }[r] ?? 0;
      return hi ? (val >> 8) & 0xff : val & 0xff;
    }
    const port = word < 0xc0 ? 'a' : 'b';
    const p = port === 'a' ? this.pa : this.pb;
    switch (word & 0x1f) {
      case 0x00: v = p.dir; break;
      case 0x04: v = this.portPins(port); break;
      case 0x08: v = p.out; break;
      case 0x10: v = p.pu; break;
      case 0x14: v = p.pd; break;
      default: v = 0;
    }
    return (v >>> (8 * lane)) & 0xff;
  }

  gpioWrite(off, v, size) {
    if (off < 0xa0) {
      const r = off & ~1;
      const lanes = size === 1 ? (off & 1 ? 0xff00 : 0x00ff) : 0xffff;
      const val = size === 1 ? (off & 1 ? v << 8 : v) : v & 0xffff;
      const regs = { 0x90: ['pa', 'en'], 0x92: ['pb', 'en'], 0x94: ['pa', 'mode'], 0x96: ['pb', 'mode'],
        0x98: ['pa', 'edge'], 0x9a: ['pb', 'edge'], 0x9c: ['pa', 'iflag'], 0x9e: ['pb', 'iflag'] };
      const apply = (reg, value, mask) => {
        const [port, field] = regs[reg];
        const p = this[port];
        if (field === 'iflag') p.iflag &= ~(value & mask);
        else p[field] = (p[field] & ~mask) | (value & mask);
      };
      apply(r, val, lanes);
      if (size === 4) apply(r + 2, v >>> 16, 0xffff);
      this.gpioEval();
      return;
    }
    const word = off & ~3, lane = off & 3;
    const port = word < 0xc0 ? 'a' : 'b';
    const p = port === 'a' ? this.pa : this.pb;
    const valid = port === 'a' ? PA_PINS : PB_PINS;
    const mask = (size === 4 ? 0xffffffff : size === 2 ? 0xffff << (8 * lane) : 0xff << (8 * lane)) >>> 0;
    const val = ((v << (8 * lane)) & mask) >>> 0;
    const merge = (old) => ((old & ~mask) | val) & 0xffffff;
    switch (word & 0x1f) {
      case 0x00: p.dir = merge(p.dir); break;
      case 0x04: return; // PIN is read only
      case 0x08: p.out = merge(p.out); break;
      case 0x0c: p.out &= ~val; break; // CLR
      case 0x10: p.pu = merge(p.pu); break;
      case 0x14: p.pd = merge(p.pd); break;
      case 0x18: p.out |= val & 0xffffff; break; // SET
      default: return;
    }
    if (val & ~valid & 0xffffff && (word & 0x1f) !== 0x0c) {
      // writes to bits with no pin: harmless, but worth knowing about once
      this.diag(`GPIO write touches port ${port.toUpperCase()} bits with no pin on the CH592X (0x${(val & ~valid & 0xffffff).toString(16)})`);
    }
    this.pinsChanged();
  }

  pinsChanged() {
    this.board.pinsChanged?.(this);
    this.gpioEval();
  }

  /* The board calls this when a button, VBUS or the supply changes. */
  inputsChanged() {
    this.usbHost?.kick(); // VBUS: a computer may see the device come or go
    if (this.state === 'off' || this.state === 'bootloader') return;
    this.gpioEval();
    if (this.state === 'sleep') this.checkWake();
  }

  /* ------------------------------- PFIC ----------------------------- */

  levelLines() {
    let lo = 0, hi = 0;
    if (this.tmr[0].line) lo |= 1 << IRQ.TMR0;
    if (this.tmr[1].line) lo |= 1 << IRQ.TMR1;
    if (this.tmr[2].line) lo |= 1 << IRQ.TMR2;
    if (this.tmr[3].line) hi |= 1 << (IRQ.TMR3 - 32);
    if (this.pa.iflag & this.pa.en) lo |= 1 << IRQ.GPIOA;
    if (this.pb.iflag & this.pb.en) lo |= 1 << IRQ.GPIOB;
    if ((this.stk.sr & 1) && (this.stk.ctlr & 2)) lo |= 1 << IRQ.SYSTICK;
    if (this.usb.line) lo |= 1 << IRQ.USB;
    if (this.stk.ctlr & 0x80000000) lo |= 1 << IRQ.SWI;
    if ((this.rstWdogCtrl & 0x14) === 0x14) hi |= 1 << (IRQ.WDOG_BAT - 32);
    if ((this.adc.intFlag & 0x80) && (this.adcIe ?? 0)) lo |= 1 << IRQ.ADC;
    if (this.rtcFlagCtrl & 0x80) lo |= 1 << IRQ.RTC;
    return [lo >>> 0, hi >>> 0];
  }

  irqCheck() {
    const [lo, hi] = this.levelLines();
    const f = this.pfic;
    this.irqPending = (((f.ipr[0] | lo) & f.ien[0]) | ((f.ipr[1] | hi) & f.ien[1])) !== 0;
  }

  /* Called by the CPU while irqPending: the interrupt to take, or -1. */
  irq(mie) {
    if (!mie) return -1;
    if (this.cpu.waiting && this.state !== 'run') return -1;
    const [lo, hi] = this.levelLines();
    const f = this.pfic;
    const pend = [((f.ipr[0] | lo) & f.ien[0]) >>> 0, ((f.ipr[1] | hi) & f.ien[1]) >>> 0];
    let best = -1, bestPrio = 256;
    for (let w = 0; w < 2; w++) {
      let bits = pend[w];
      while (bits) {
        const b = 31 - Math.clz32(bits);
        bits &= ~(1 << b);
        const n = w * 32 + b;
        if ((f.iact[w] >> b) & 1) continue;
        const pr = f.prio[n] & 0xe0;
        if (f.thresh && pr >= (f.thresh & 0xf0)) continue;
        if (pr < bestPrio || (pr === bestPrio && n < best)) { bestPrio = pr; best = n; }
      }
    }
    if (best < 0) return -1;
    const w = best >> 5, m = 1 << (best & 31);
    f.ipr[w] &= ~m;
    f.iact[w] |= m;
    this.irqCheck();
    return best;
  }

  irqReturn(mcause) {
    if (!(mcause & 0x80000000)) return;
    const n = mcause & 0xff, w = n >> 5;
    this.pfic.iact[w] &= ~(1 << (n & 31));
    this.irqCheck();
  }

  vtfAddress(num, isIrq) {
    if (!isIrq) return null;
    const f = this.pfic;
    for (let k = 0; k < 4; k++) {
      if (((f.idcfg >>> (8 * k)) & 0xff) === num && (f.fiaddr[k] & 1)) return (f.fiaddr[k] & ~1) >>> 0;
    }
    return null;
  }

  pficRead(off) {
    const f = this.pfic;
    const [lo, hi] = this.levelLines();
    switch (off) {
      case 0x00: return (f.ien[0] | 0x0c) >>> 0;
      case 0x04: return f.ien[1];
      case 0x20: return ((f.ipr[0] | lo) & 0xfffff000) >>> 0;
      case 0x24: return (f.ipr[1] | hi) & 0xf;
      case 0x40: return f.thresh;
      case 0x48: return 0;
      case 0x4c: return ((f.iact[0] | f.iact[1]) ? 0x101 : 0) | (this.irqPending ? 0x200 : 0);
      case 0x50: return f.idcfg;
      case 0x60: case 0x64: case 0x68: case 0x6c: return f.fiaddr[(off - 0x60) >> 2];
      case 0x300: return f.iact[0];
      case 0x304: return f.iact[1];
      case 0xd10: return f.sctlr;
      default:
        if (off >= 0x400 && off < 0x500) {
          const n = off - 0x400;
          return (f.prio[n] | (f.prio[n + 1] << 8) | (f.prio[n + 2] << 16) | (f.prio[n + 3] << 24)) >>> 0;
        }
        return 0;
    }
  }

  pficWrite(off, v, size) {
    const f = this.pfic;
    v >>>= 0;
    switch (off) {
      case 0x40: f.thresh = v & 0xf0; break;
      case 0x48:
        if ((v >>> 16) === 0xbeef && (v & 0x80)) { this.systemReset(0, 'PFIC_CFGR system reset', true); this.cpu.stopped = true; }
        break;
      case 0x50: f.idcfg = v; break;
      case 0x60: case 0x64: case 0x68: case 0x6c: f.fiaddr[(off - 0x60) >> 2] = v; break;
      case 0x100: f.ien[0] |= v & 0xfffff000; break;
      case 0x104: f.ien[1] |= v & 0xf; break;
      case 0x180: f.ien[0] &= ~v; break;
      case 0x184: f.ien[1] &= ~v; break;
      case 0x200: f.ipr[0] |= v & 0xfffff00c; break;
      case 0x204: f.ipr[1] |= v & 0xf; break;
      case 0x280: f.ipr[0] &= ~v; break;
      case 0x284: f.ipr[1] &= ~v; break;
      case 0x300: f.iact[0] &= ~v; break;
      case 0x304: f.iact[1] &= ~v; break;
      case 0xd10:
        if (v & 0x80000000) { this.systemReset(0, 'PFIC_SCTLR SYSRESET', true); this.cpu.stopped = true; return; }
        f.sctlr = v & 0x5e;
        break;
      default:
        if (off >= 0x400 && off < 0x500) {
          const n = off - 0x400;
          for (let i = 0; i < size; i++) f.prio[n + i] = (v >>> (8 * i)) & 0xe0;
        }
    }
    this.irqCheck();
  }

  /* ------------------------------ SysTick --------------------------- */

  stkDiv() { return this.stk.ctlr & 4 ? 1 : 8; }
  stkCount() {
    const s = this.stk;
    if (!(s.ctlr & 1)) return s.cnt;
    return s.cnt + Math.floor((this.cpu.cycles - s.base) / this.stkDiv());
  }
  stkRebase() {
    const s = this.stk, c = this.cpu.cycles;
    if (s.ctlr & 1) {
      const d = this.stkDiv(), n = Math.floor((c - s.base) / d);
      s.cnt += n; s.base += n * d;
    } else s.base = c;
  }
  stkSync() {
    const s = this.stk;
    if (!(s.ctlr & 1) || !s.cmp) return;
    const cnt = this.stkCount();
    // due by stkNext()'s sum too (fractional cycles: Timer.sync)
    if (!s.passed && (cnt >= s.cmp || this.cpu.cycles >= this.stkNext())) {
      s.sr |= 1;
      s.passed = true;
      if (s.ctlr & 8) { // STRE: count from 0 again
        this.stkRebase();
        if (s.cnt < s.cmp) s.cnt = s.cmp; // the rebase's floor came out a count short
        s.cnt -= s.cmp; s.passed = s.cnt >= s.cmp;
      }
      this.irqCheck();
    }
  }
  stkNext() {
    const s = this.stk;
    if (!(s.ctlr & 1) || !s.cmp || s.passed) return Infinity;
    return s.base + (s.cmp - s.cnt) * this.stkDiv();
  }
  stkRead(off) {
    this.stkSync();
    const cnt = this.stkCount();
    switch (off) {
      case 0x00: return this.stk.ctlr;
      case 0x04: return this.stk.sr;
      case 0x08: return cnt % 4294967296;
      case 0x0c: return Math.floor(cnt / 4294967296) >>> 0;
      case 0x10: return this.stk.cmp % 4294967296;
      case 0x14: return Math.floor(this.stk.cmp / 4294967296) >>> 0;
      default: return 0;
    }
  }
  stkWrite(off, v) {
    const s = this.stk;
    v >>>= 0;
    this.stkRebase();
    switch (off) {
      case 0x00:
        if (v & 0x10) this.diag('SysTick down-count mode: not modelled (counts up)');
        if (v & 0x20) { s.cnt = 0; s.passed = false; v &= ~0x20; } // INIT
        s.ctlr = v;
        break;
      case 0x04: s.sr &= v & 1; break; // RW0
      case 0x08: s.cnt = Math.floor(s.cnt / 4294967296) * 4294967296 + v; s.passed = s.cnt >= s.cmp; break;
      case 0x0c: s.cnt = (s.cnt % 4294967296) + v * 4294967296; s.passed = s.cnt >= s.cmp; break;
      case 0x10: s.cmp = Math.floor(s.cmp / 4294967296) * 4294967296 + v; s.passed = this.stkCount() >= s.cmp; break;
      case 0x14: s.cmp = (s.cmp % 4294967296) + v * 4294967296; s.passed = this.stkCount() >= s.cmp; break;
      default: break;
    }
    this.reschedule();
    this.irqCheck();
  }

  /* -------------------------- flash controller ----------------------- */
  /* Command interface as the firmware drives it (firmware/src/flashctl.cpp): R8_FLASH_CTRL
     bit 0 selects the flash (CS), bit 4 shifts a byte out of R32_FLASH_DATA;
     R8_FLASH_DATA writes shift a byte out, reads return the byte that came
     back and clock the next one in. The flash itself answers like a SPI
     NOR: 06 write enable, 05 status (bit 0 busy), 02 page program,
     81 page erase (256 B), 20 sector erase (4 KB), D8 block erase (64 KB). */

  flashCtlRead(off, size) {
    if (size === 4 && off === 0) return this.fl.data32;
    if (size === 4 && off === 4) return this.flashCtlRead(4, 1) | (this.flashCtlRead(6, 1) << 16) | (this.fl.cfg << 24);
    switch (off) {
      case 0x00: case 0x01: case 0x02: case 0x03: return (this.fl.data32 >>> (8 * off)) & 0xff;
      case 0x04: { // R8_FLASH_DATA
        const r = this.fl.rx;
        if (this.fl.cs) this.flashShift(0xff);
        return r;
      }
      case 0x06: return this.fl.ctrl & 0x3f | 0x40; // bit 7 (busy) never set: transfers finish at once
      case 0x07: return this.fl.cfg;
      default: return 0;
    }
  }

  flashCtlWrite(off, v, size) {
    const fl = this.fl;
    if (size === 4 && off === 0) { fl.data32 = v >>> 0; return; }
    if (off < 4) { const sh = 8 * off; fl.data32 = ((fl.data32 & ~(0xff << sh)) | ((v & 0xff) << sh)) >>> 0; return; }
    if ((off === 4 || off === 6) && !(this.romCfg & 0x20)) { this.diag('flash controller used without RB_ROM_CTRL_EN'); return; }
    if (off === 4) { if (fl.cs) this.flashShift(v & 0xff); return; }
    if (off === 6) {
      v &= 0xff;
      const cs = (v & 1) === 1;
      if (fl.cs && !cs) this.flashCommandEnd();
      if (!fl.cs && cs) fl.cmd = [];
      fl.cs = cs;
      fl.ctrl = v & ~0x10;
      if (v & 0x10) { // shift one byte out of R32_FLASH_DATA
        const b = fl.data32 & 0xff;
        fl.data32 >>>= 8;
        this.flashShift(b);
        fl.data32 = (fl.data32 | (fl.rx << 24)) >>> 0;
      }
      return;
    }
    if (off === 7) {
      if (!this.safeOpen()) { this.diag('write to R8_FLASH_CFG outside safe access: ignored'); return; }
      this.setFlashCfg(v & 0xff);
    }
  }

  /* R8_FLASH_CFG, and the CPU's flash timing with it (FLASH_TIMING; the
     config's flashTiming: false times flash code like RAM, as before
     2026-11-13). */
  setFlashCfg(v) {
    this.fl.cfg = v;
    if (this.config.flashTiming === false) { this.cpu.setFlashTiming(0); return; }
    let t = FLASH_TIMING[v & 7];
    if (!t) {
      this.diag((v & 7) === 0
        ? `R8_FLASH_CFG 0x${v.toString(16)}: on the chip 0x50 read wrong code and restarted (2026-11-12)`
        : `R8_FLASH_CFG 0x${v.toString(16)}: flash timing not measured, timed as the reset value 0x07`);
      t = FLASH_TIMING[7];
    }
    this.cpu.setFlashTiming(FLASH_SIZE, t.word, t.branch, t.data);
  }

  flashShift(b) {
    const fl = this.fl;
    fl.cmd.push(b);
    const cmd = fl.cmd[0], n = fl.cmd.length;
    let rx = 0xff;
    const busy = this.nowNs() < fl.busyUntil;
    if (cmd === 0x05 && n > 1) rx = (busy ? 1 : 0) | (fl.wel ? 2 : 0);
    else if ((cmd === 0x03 && n > 4) || (cmd === 0x0b && n > 5)) {
      const addr = ((fl.cmd[1] << 16) | (fl.cmd[2] << 8) | fl.cmd[3]) + n - (cmd === 0x03 ? 5 : 6);
      rx = addr < FLASH_SIZE ? this.flash[addr] : 0xff;
    } else if (cmd === 0x9f && n > 1) rx = [0x00, 0x00, 0x00][n - 2] ?? 0xff;
    fl.rx = rx;
    if (n === 1) {
      if (cmd === 0x06) fl.wel = true;
      else if (cmd === 0x04) fl.wel = false;
      else if (cmd === 0xb9) fl.sleep = true;
      else if (cmd === 0xab) fl.sleep = false;
      else if (![0x05, 0x02, 0x81, 0x20, 0xd8, 0x03, 0x0b, 0xff, 0x66, 0x99, 0x01, 0x9f].includes(cmd)) {
        this.diag(`flash controller: command 0x${cmd.toString(16)} not modelled`);
      }
    }
  }

  flashCommandEnd() {
    const fl = this.fl, c = fl.cmd;
    if (!c.length) return;
    const cmd = c[0];
    const program = cmd === 0x02, erase = cmd === 0x81 || cmd === 0x20 || cmd === 0xd8;
    if (cmd === 0x01) this.diag('flash write-status (lock bits) command: not modelled');
    if (!program && !erase) return;
    if (c.length < 4) { this.diag(`flash command 0x${cmd.toString(16)} ended before its address`); return; }
    const addr = (c[1] << 16) | (c[2] << 8) | c[3];
    if (this.nowNs() < fl.busyUntil) { this.diag('flash command sent while the previous one was still running'); return; }
    if (!fl.wel) { this.diag(`flash ${program ? 'program' : 'erase'} at 0x${addr.toString(16)} without write enable: ignored`); return; }
    fl.wel = false;
    const inData = addr >= DATAFLASH && addr < DATAFLASH_END;
    const inCode = addr < DATAFLASH;
    const allowed = inData ? (this.romCfg & 0x40) : inCode ? (this.romCfg & 0xc0) === 0xc0 : false;
    if (!allowed) {
      this.diag(`flash ${program ? 'program' : 'erase'} at 0x${addr.toString(16)} refused: ${inData ? 'RB_ROM_DATA_WE' : inCode ? 'RB_ROM_CODE_WE' : 'the BootLoader/InfoFlash area'} not open`);
      return;
    }
    if (program) {
      const data = c.slice(4);
      if (data.length > 256) this.diag('flash page program longer than 256 bytes (wraps in the page)');
      let twice = -1;
      for (let i = 0; i < data.length; i++) {
        const a = (addr & ~0xff) | ((addr + i) & 0xff); // wraps within the 256-byte page
        /* through the scrambler: cells = read ^ key, key = ~erased; programming only clears cells' bits */
        const key = ~erasedAt(a) & 0xff, cells = this.flash[a] ^ key;
        if (cells !== 0xff && twice < 0) twice = a & ~3;
        this.flash[a] = (cells & (data[i] ^ key)) ^ key;
      }
      if (twice >= 0) this.diag(`${twice < DATAFLASH ? 'CodeFlash' : 'DataFlash'} word at 0x${twice.toString(16)} written again since its erase: undefined on the chip`);
      fl.busyUntil = this.nowNs() + T_PROGRAM_NS;
      fl.busyCycles = this.cyclesAt(fl.busyUntil);
      this.onFlashWrite?.(addr, data.length);
    } else {
      const size = cmd === 0x81 ? 256 : cmd === 0x20 ? 4096 : 65536;
      const start = addr & ~(size - 1);
      if (start < DATAFLASH && start + size > DATAFLASH && inData === false) this.diag('erase crosses into the DataFlash');
      const end = Math.min(start + size, BOOTLOADER);
      this.eraseCode(start, end);
      fl.busyUntil = this.nowNs() + T_ERASE_NS * (size === 65536 ? 4 : 1);
      fl.busyCycles = this.cyclesAt(fl.busyUntil);
      this.onFlashWrite?.(start, size);
    }
  }

  /* ---------------------------- scheduling --------------------------- */

  reschedule() {
    let d = Infinity;
    for (const t of this.tmr) if (t.running) d = Math.min(d, t.nextEvent());
    d = Math.min(d, this.stkNext(), this.wdogNext());
    if (this.adc.doneAt !== Infinity) d = Math.min(d, this.cyclesAt(this.adc.doneAt));
    if (this.rtcMatchNs !== Infinity) d = Math.min(d, Math.ceil(this.cyclesAt(this.rtcMatchNs)));
    if (this.usbHost) d = Math.min(d, Math.ceil(this.usbHost.nextEvent()));
    this.deadline = d;
    if (this.cpu.limit > d) this.cpu.limit = d; // stop the current run at the new event
  }

  service() {
    const c = this.cpu.cycles;
    for (const t of this.tmr) t.sync(c);
    this.stkSync();
    if (this.wdogSync()) return;
    this.adcSync();
    this.rtcSync();
    this.usbHost.sync();
    this.irqCheck();
    this.reschedule();
  }

  /* --------------------------- WFI and sleep -------------------------- */

  pendingEnabled() {
    const [lo, hi] = this.levelLines();
    const f = this.pfic;
    return (((f.ipr[0] | lo) & f.ien[0]) | ((f.ipr[1] | hi) & f.ien[1])) !== 0;
  }

  /* CPU is in WFI. true: keep running; false: stop (the chip sleeps). */
  wfi() {
    if (this.pendingEnabled()) { this.cpu.waiting = false; return true; }
    if (!(this.pfic.sctlr & 4)) { // idle: clocks keep running until something happens
      const target = Math.min(this.deadline, this.runLimit);
      if (target > this.cpu.cycles) {
        this.idleNs += (Math.ceil(target) - this.cpu.cycles) * 1e9 / this.fsys; // for the board's current
        this.cpu.cycles = Math.ceil(target);
      }
      this.service();
      if (this.pendingEnabled()) this.cpu.waiting = false;
      return this.cpu.cycles < this.runLimit;
    }
    this.sleepKind = (this.powerPlan & 0x8000) ? 'sleep' : 'halt';
    this.sleepSince = this.nowNs();
    this.setState('sleep');
    this.checkWake();
    return this.state === 'run';
  }

  checkWake() {
    if (this.state !== 'sleep') return false;
    const gpio = (this.pa.iflag & this.pa.en) || (this.pb.iflag & this.pb.en);
    const wakeGpio = this.sleepKind === 'halt' || (this.slpWakeCtrl & 0x10);
    const rtc = (this.rtcFlagCtrl & 0x80) !== 0;
    const wakeRtc = this.sleepKind === 'halt' || (this.slpWakeCtrl & 0x08);
    if (!((gpio && wakeGpio) || (rtc && wakeRtc))) {
      if (gpio && !wakeGpio && this.sleepKind === 'sleep') this.diag('GPIO interrupt during sleep without RB_SLP_GPIO_WAKE: no wake-up');
      if (rtc && !wakeRtc && this.sleepKind === 'sleep') this.diag('RTC trigger during sleep without RB_SLP_RTC_WAKE: no wake-up');
      return false;
    }
    this.wake();
    return true;
  }

  wake() {
    const plan = this.powerPlan;
    if (this.sleepKind === 'sleep') {
      if (!(plan & 0x10)) { this.scramble(0, RAM2K); this.diag('woke from sleep without RB_PWR_RAM24K: the 24 KB RAM is lost'); }
      if (!(plan & 0x02)) { this.scramble(RAM2K, RAM_SIZE); this.diag('woke from sleep without RB_PWR_RAM2K: the 2 KB RAM is lost'); }
      this.powerPlan &= ~0x8000; // RB_PWR_PLAN_EN clears itself after the sleep
      if (!(plan & 0x04)) { this.systemReset(4, 'woke from sleep without RB_PWR_CORE (local reset)'); return; }
    }
    // Wake-up time, section 20.5: TSUHSE + the RB_WAKE_DLY_MOD delay
    const dly = [3590, 520, 70, 8][this.slpPowerCtrl & 3];
    this.t0Ns += 200e3 + dly / HSE_HZ * 1e9;
    this.cpu.waiting = false;
    this.setState('run');
    this.reschedule();
  }

  scramble(from, to) { for (let i = from; i < to; i++) this.ram[i] = (Math.random() * 256) | 0; }

  /* ------------------------------ running ---------------------------- */

  /* Advance the chip by ns of simulated time. */
  run(ns) {
    const end = this.nowNs() + ns;
    let guard = 0, still = 0, lastCycles = -1;
    while (this.nowNs() < end && guard++ < 1e7) {
      if (this.cpu.cycles === lastCycles && this.state === 'run' && ++still > 1000) {
        this.diag('scheduler: an event is due that no peripheral takes; time stood still');
        return;
      }
      if (this.cpu.cycles !== lastCycles) { still = 0; lastCycles = this.cpu.cycles; }
      if (this.state === 'off' || this.state === 'bootloader') { this.t0Ns += end - this.nowNs(); return; }
      if (this.state === 'sleep') {
        if (this.rtcMatchNs <= end) { // the RTC runs on: its trigger may end the sleep
          if (this.rtcMatchNs > this.nowNs()) this.t0Ns += this.rtcMatchNs - this.nowNs();
          this.rtcSync();
          this.irqCheck();
          if (this.checkWake()) continue;
          if (this.rtcMatchNs <= end) continue; // (a wrap later: never within one run)
        }
        this.t0Ns += end - this.nowNs(); // clocks stopped: time passes, cycles don't
        return;
      }
      const limit = this.cyclesAt(end);
      this.runLimit = limit;
      const stop = Math.min(limit, this.deadline);
      if (this.cpu.cycles >= this.deadline) { this.service(); continue; }
      // at the end to within rounding: nowNs() can come out an ulp short of end, which used to spin
      // here (up to the guard) once the cycles had reached the limit
      if (this.cpu.cycles >= limit) return;
      this.cpu.run(stop);
      if (this.cpu.cycles >= this.deadline) this.service();
    }
  }

  /* ------------------------------ firmware ---------------------------- */

  /* Flash from a to b erased, as it then reads (CodeFlash or DataFlash). */
  eraseCode(a, b) {
    for (let i = a; i < b; i++) this.flash[i] = erasedAt(i);
  }

  loadFlash(image, offset = 0) {
    this.eraseCode(0, DATAFLASH);
    this.flash.set(image.subarray(0, Math.min(image.length, DATAFLASH - offset)), offset);
  }

  /* Read a variable by its ELF symbol (tests and the debug panel). */
  peek(name, size = 1) {
    const s = this.symbols.get(name) || this.symbols.get(name + '.lto_priv.0'); // LTO renames a file's statics
    if (!s) return null;
    const r = s.addr - RAM_BASE;
    return this.ram.subarray(r, r + (size || s.size));
  }
}
