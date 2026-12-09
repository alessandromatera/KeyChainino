/*
 * board.mjs: the KC-USB board around the CH592, wired from board.json
 * (exported from kicad/KC-USB.kicad_pcb by tools/export_board.py).
 *
 * What the board does to the chip's pins:
 *   - buttons: a switch to GND; released, only the chip's pull-up holds
 *     the pin up;
 *   - VBUS sense: R4 10k from VBUS and R3 100k to GND divide VBUS, so
 *     unplugged it is 0 V through 100k (a pull-up on the pin would win);
 *   - USB D-/D+: the host's 15k pull-downs while plugged in;
 *   - the matrix: 144 LEDs between the 13 lines (anode, cathode as routed);
 *   - the piezo between PB14 and PB15.
 * And the supply: USB through the 3.3 V LDO, the CR2032 through Q1, and
 * the capacitance on VCC that keeps a sleeping chip up for a while after the
 * cell is pulled: board.json's vccUf, each capacitor at 3 V (about 40 uF).
 *
 * LED current: each conducting LED is a 1.75 V diode with 12 ohm, fed by the
 * anode pin and sunk by the cathode pin, each about 15 ohm at 20 mA drive or
 * 60 ohm at 5 mA (from VOL/VOH, datasheet 20.2). A pin can't push more than
 * about 35 mA (20 mA drive) or 10 mA (5 mA drive): the datasheet gives no
 * limit, these are typical for such outputs. LEDs sharing an anode share
 * its resistance and its limit, which is why a busy line is dimmer, as on
 * the real board. A Hi-Z line with its pull-down (or pull-up) on conducts
 * through 50k: the faint ghost light the firmware avoids.
 *
 * The cell has an internal resistance (about 12 ohm new, more as it runs
 * down), so VCC sags while LEDs are lit; the ADC's VBAT channel sees it.
 *
 * The cell runs down: every mA the board draws from it is counted
 * (cellUsedMah), and its open-circuit voltage follows CELL_CURVE, the
 * shape of a CR2032's discharge: a quick drop from new, a long flat
 * stretch, then the knee. The capacity is the nominal 225 mAh, which a
 * CR2032 gives at a fraction of a mA; at this board's several mA a real
 * cell gives less. setCellVoltage() puts the cell at the point of the
 * curve with that voltage; replaceCell() puts a new one in.
 * All of this is an estimate until the prototype is measured.
 */

const VF = 1.75, RLED = 12, R_DRV20 = 15, R_DRV5 = 60, R_PULL = 50e3, I_MAX20 = 35, I_MAX5 = 10;
const VIL = 0.9, VIH = 2.0, LVR = 1.5, VMIN_START = 1.75;
const C_VCC_UF = 10; // a board.json with no vccUf: about a first board's
const SCAN_GAP_NS = 2e6; // a line dark this long and lit again: a new frame (a line's window is 0.77 ms)
const LIT_MA = 0.05; // a slot's LED current, not a pull-up's ghost light
export const CELL_MAH = 225;

/* How lit an LED looks, from its average current: 0 at the firmware's faintest light, 1 at a lone
   full pixel, on a log scale; -1 is dark. The page and tools/render_games.mjs both draw with it.
   Since 2026-11-21 the firmware has four lights, 4, 16, 80 and 512 units (board.h LEVEL_UNITS; five,
   with 1, from 2026-11-11 until that one was found barely visible on a cell): steps of 4x and
   more, because on the real LEDs a 2x step can't be seen. On a log scale they come out evenly
   spaced (0, 0.29, 0.62, 1), from the measured current, whatever the table. The power law used
   before squeezed the dim ones into one look. */
export const LONE_FULL_MA = 1.5; // a lone BR_MAX pixel, averaged over the 10 ms frame (new cell)
export const LIGHT_RANGE = 128; // BR_MAX over BR_LOW, the faintest (board.h)
export function lightLevel(ma) {
  const faint = LONE_FULL_MA / LIGHT_RANGE;
  if (!(ma > faint / 16)) return -1; // under the 1 us pulse on a full line: dark
  return Math.min(1.1, Math.max(0, Math.log(ma / faint) / Math.log(LIGHT_RANGE)));
}
/* [share of the capacity used, open-circuit V], falling all the way. */
const CELL_CURVE = [[0, 3.2], [0.03, 3.0], [0.3, 2.92], [0.6, 2.85], [0.75, 2.78], [0.85, 2.7], [0.92, 2.6], [0.97, 2.3], [1, 1.6]];
export function cellVoltageAt(usedMah) {
  const u = Math.min(1, Math.max(0, usedMah / CELL_MAH));
  for (let i = 1; i < CELL_CURVE.length; i++) {
    const [u0, v0] = CELL_CURVE[i - 1], [u1, v1] = CELL_CURVE[i];
    if (u <= u1) return v0 + (v1 - v0) * (u - u0) / (u1 - u0);
  }
  return CELL_CURVE[CELL_CURVE.length - 1][1];
}
export function cellUsedAt(volts) {
  if (volts >= CELL_CURVE[0][1]) return 0;
  for (let i = 1; i < CELL_CURVE.length; i++) {
    const [u0, v0] = CELL_CURVE[i - 1], [u1, v1] = CELL_CURVE[i];
    if (volts >= v1) return CELL_MAH * (u0 + (u1 - u0) * (v0 - volts) / (v0 - v1));
  }
  return CELL_MAH;
}
const I_RUN = 3.4e-3, I_IDLE = 1.2e-3, I_SLEEP = 1.8e-6; // datasheet 20.2/20.3: 16 MHz from flash; idle (WFI); sleep + RAM24K + LSI

export function parsePin(name) {
  const m = /^P([AB])(\d+)$/.exec(name);
  return [m[1].toLowerCase(), +m[2]];
}

export class KCUSBBoard {
  constructor(def) {
    this.def = def;
    this.cVcc = (def.vccUf ?? C_VCC_UF) * 1e-6; // F
    this.lines = def.lines.map(parsePin);
    this.nLines = this.lines.length;
    this.lineOf = new Map(this.lines.map(([p, b], k) => [p + b, k]));
    this.buttons = {};
    this.buttonOf = new Map();
    for (const b of def.buttons) {
      const [port, bit] = parsePin(b.gpio);
      this.buttons[b.name] = { port, bit, pressed: false, def: b };
      this.buttonOf.set(port + bit, b.name);
    }
    const sig = (k) => parsePin(def.signals[k]).join('');
    this.vbusPin = sig('vbusSense');
    this.usbPins = new Set([sig('usbDm'), sig('usbDp')]);
    this.piezo = [parsePin(def.signals.piezoA), parsePin(def.signals.piezoB)];
    this.leds = def.leds;
    this.ledsByAnode = Array.from({ length: this.nLines }, () => []);
    def.leds.forEach((l, i) => this.ledsByAnode[l.anode].push([l.cathode, i]));
    this.ledCur = new Float64Array(def.leds.length); // mA now
    this.ledEnergy = new Float64Array(def.leds.length); // mA * ns since the last frame
    this.frameStart = 0;
    this.lastNs = 0;
    this.totalLedMa = 0;
    this.piezoV = 0;
    this.audio = []; // [timeNs, -1|0|1] at every change of PB14 - PB15
    this.usb = false;
    this.cellIn = true;
    this.cellV = 3.0;
    this.cellUsedMah = cellUsedAt(3.0); // drawn from this cell so far
    this.ledChargeMaNs = 0; // LED charge since the last step(), mA * ns
    this.idleNsSeen = 0;
    this.drainedAt = 0; // chip time of the last drain()
    this.capV = 0;
    this.chip = null;
    this.lineV = new Float64Array(this.nLines);
    this.lineR = new Float64Array(this.nLines);
    this.lineMax = new Float64Array(this.nLines);
    this.sinkCount = new Int32Array(this.nLines); // lit LEDs into each cathode (ledCurrents)
    this.vccNow = 3.0; // VCC under the present load
    this.ledAvgMa = 0; // LED current averaged over the last frame
    /* The scan's own frames, for the page (2026-11-13): each LED's average current over the last
       whole scan frame, found from the pins, so it needs no firmware symbol. A frame ends when a
       line lights again after other lines (or after more than SCAN_GAP_NS dark): every line is lit
       once a frame, in its own window, so a window from one such moment to the next holds exactly
       one slot of every LED, never part of one, however the picture changed. The page draws that:
       a moving picture is as sharp as the firmware drew it (the 10 ms box plus a 20 ms eye average
       before it left a trail that the log scale showed nearly full: the text scroll unreadable). */
    this.scanEnergy = new Float64Array(def.leds.length); // mA * ns since the frame began
    this.scanStart = 0;
    this.scanFrame = new Float32Array(def.leds.length); // mA, the last whole scan frame
    this.scanFrameAt = -Infinity; // chip ns when it ended
    this.scanPeriod = 10e6; // ns, the frame's length as seen (firmware SCAN_FRAME_US)
    this.litAnode = -1; // the line lighting LEDs now, or -1
    this.runLine = -1; // the line of the last lit slot
    this.runLastNs = -Infinity;
    this.linesSeen = 0; // lines lit since the frame began (bit per line)
  }

  attach(chip) { this.chip = chip; }

  /* ------------------------------ supply ------------------------------ */

  sourceV() { return this.usb ? 3.3 : this.cellIn ? this.cellV : 0; }
  vcc() { return this.usb ? 3.3 : this.cellIn ? this.vccNow : this.capV; }
  cellRint() { return 12 + 150 * Math.max(0, 2.9 - this.cellV); } // ohm: rises as the cell runs down

  /* Average supply current: LED current over the last frame. */
  chipCurrent(instant = false) {
    const s = this.chip?.state;
    if (s === 'run') return (this.chip.cpu.waiting ? I_IDLE : I_RUN) + (instant ? this.totalLedMa : this.ledAvgMa) / 1000;
    if (s === 'sleep') {
      let pulls = 0; // a held button draws its pull-up's 25-90 uA
      for (const b of Object.values(this.buttons)) if (b.pressed && this.chip.pinCfg(b.port, b.bit).pu) pulls += 60e-6;
      return I_SLEEP + pulls;
    }
    if (s === 'bootloader') return 5e-3 + (instant ? this.totalLedMa : this.ledAvgMa) / 1000; // + the rescue light
    return 0;
  }

  /* Before each chip.run(ns): the supply over that time. */
  step(ns) {
    const chip = this.chip, src = this.sourceV();
    this.drain();
    if (src > 0) {
      this.capV = src;
      if (chip.state === 'off' && src >= VMIN_START) chip.powerOn();
      else if (chip.state === 'run' && !this.usb && this.vccNow < LVR) {
        // a worn cell's resistance: the load pulls VCC under the chip's low-voltage reset
        chip.diag(`brown-out: the cell (${this.cellV.toFixed(2)} V at rest) gives ${this.vccNow.toFixed(2)} V under load`);
        chip.powerOff();
        this.pinsChanged(chip);
      }
      return;
    }
    if (chip.state === 'off') { this.capV = Math.max(0, this.capV - ns * 1e-9 * 0.05); return; } // leaks away
    this.capV -= this.chipCurrent(true) / this.cVcc * ns * 1e-9;
    if (this.capV < LVR) { this.capV = Math.max(this.capV, 0); chip.powerOff(); this.pinsChanged(chip); }
  }

  /* What the time since the last call took from the cell: the chip
     (running or waiting in WFI, by the time it really spent in each) and
     the LEDs' own charge. */
  drain() {
    const chip = this.chip, now = chip.nowNs();
    this.integrate(now);
    const ns = now - this.drainedAt, leds = this.ledChargeMaNs, idle = Math.min(ns, chip.idleNs - this.idleNsSeen);
    this.drainedAt = now;
    this.ledChargeMaNs = 0;
    this.idleNsSeen = chip.idleNs;
    if (ns <= 0) return;
    if (this.usb || !this.cellIn || chip.state === 'off') return;
    let maNs = leds;
    if (chip.state === 'run') maNs += 1e3 * (I_IDLE * idle + I_RUN * (ns - idle));
    else maNs += 1e3 * this.chipCurrent() * ns;
    if (maNs <= 0) return;
    this.cellUsedMah = Math.min(CELL_MAH, this.cellUsedMah + maNs / 3.6e12);
    this.cellV = cellVoltageAt(this.cellUsedMah);
  }

  setUsb(on) { this.usb = on; this.inputsChanged(); }
  setCell(inserted) { this.cellIn = inserted; this.inputsChanged(); }
  setCellVoltage(v) { this.cellV = v; this.cellUsedMah = cellUsedAt(v); this.pinsChanged(this.chip); }
  setCellUsed(mah) { this.cellUsedMah = Math.min(CELL_MAH, Math.max(0, mah)); this.cellV = cellVoltageAt(this.cellUsedMah); this.pinsChanged(this.chip); }
  replaceCell() { this.setCellUsed(0); }

  /* ------------------------------ inputs ------------------------------ */

  press(name, down) {
    const b = this.buttons[name];
    if (!b || b.pressed === down) return;
    b.pressed = down;
    this.inputsChanged();
  }

  inputsChanged() { this.chip?.inputsChanged(); }

  /* The level an input pin reads, given its pulls (cfg.pu / cfg.pd). */
  inputLevel(port, bit, cfg) {
    const key = port + bit, vcc = this.vcc();
    let extV = null, extR = Infinity;
    const name = this.buttonOf.get(key);
    if (name) { if (this.buttons[name].pressed) { extV = 0; extR = 1; } }
    else if (key === this.vbusPin) { if (this.usb) { extV = 5 * 100 / 110; extR = 10e3 * 100e3 / 110e3; } else { extV = 0; extR = 100e3; } }
    else if (this.usbPins.has(key)) { if (this.usb) { extV = 0; extR = 15e3; } }
    // Thevenin sum of the external source and the internal pulls
    let g = 0, gv = 0;
    if (extV !== null) { g += 1 / extR; gv += extV / extR; }
    if (cfg.pu) { g += 1 / R_PULL; gv += vcc / R_PULL; }
    if (cfg.pd) { g += 1 / R_PULL; }
    if (g === 0) return 0; // floating: undefined on the chip; port reads mask such bits
    const v = gv / g;
    if (v >= VIH) return 1;
    if (v <= VIL) return 0;
    this.chip?.diag(`P${port.toUpperCase()}${bit} reads ${v.toFixed(2)} V, between VIL and VIH: undefined on the chip`);
    return v > (VIL + VIH) / 2 ? 1 : 0;
  }

  /* ADC external channels: the pin's voltage (AIN0..13, table 1.2). */
  analogIn(ch, chip) {
    const pins = { 0: 'PA4', 1: 'PA5', 2: 'PA12', 3: 'PA13', 4: 'PA14', 5: 'PA15', 8: 'PB0', 9: 'PB6',
      10: 'PA6', 11: 'PA7', 12: 'PA8', 13: 'PA9' };
    if (!pins[ch]) return 0;
    const [port, bit] = parsePin(pins[ch]);
    const cfg = chip.pinCfg(port, bit);
    if (cfg.mode === 'out') return cfg.level ? this.vcc() : 0;
    return chip.pinLevel(port, bit) ? this.vcc() : 0;
  }

  /* ---------------------------- matrix, piezo -------------------------- */

  integrate(now) {
    const dt = now - this.lastNs;
    if (dt > 0 && this.totalLedMa > 0) {
      this.ledChargeMaNs += this.totalLedMa * dt;
      const e = this.ledEnergy, s = this.scanEnergy, c = this.ledCur;
      for (let i = 0; i < c.length; i++) if (c[i]) { e[i] += c[i] * dt; s[i] += c[i] * dt; }
    }
    this.lastNs = now;
  }

  pinsChanged(chip) {
    if (!chip) return;
    const now = chip.nowNs();
    this.integrate(now);
    const cfgs = this.lines.map(([port, bit]) => chip.pinCfg(port, bit));
    // VCC depends on the load through the cell's resistance. The LED current rises with VCC, so
    // src - I(v) * rint - v falls steadily and has one zero: bisect for it. (Feeding each VCC back
    // into the next current, as this did until 2026-11-10, swings ever wider once the cell's
    // resistance passes the LEDs' own: a 2.6 V cell came out at 0.4 V under a full line.)
    const src = this.sourceV(), rint = this.usb || !this.cellIn ? 0 : this.cellRint();
    const iChip = chip.state === 'run' ? I_RUN : 0;
    let vcc = src || this.capV;
    this.ledCurrents(cfgs, vcc);
    if (rint) {
      let hi = Math.max(0, src - iChip * rint), lo = 0;
      if (this.totalLedMa > 0) {
        for (let it = 0; it < 12; it++) { // to under 1 mV
          vcc = (lo + hi) / 2;
          this.ledCurrents(cfgs, vcc);
          if (src - (this.totalLedMa / 1000 + iChip) * rint > vcc) lo = vcc; else hi = vcc;
        }
        vcc = (lo + hi) / 2;
        this.ledCurrents(cfgs, vcc);
      } else vcc = hi;
    }
    this.vccNow = rint ? vcc : src || this.capV;
    this.scanSlot(now);
    this.piezoChanged(chip, now, this.vcc());
  }

  /* A lit slot (re)starts or goes on: a new run of a line already lit this frame ends the frame. */
  scanSlot(now) {
    const L = this.litAnode;
    if (L < 0) return;
    if (L !== this.runLine || now - this.runLastNs > SCAN_GAP_NS) {
      if (this.linesSeen & (1 << L)) this.scanEnded(now); // (13 lines: a 32-bit mask holds them)
      this.linesSeen |= 1 << L;
      this.runLine = L;
    }
    this.runLastNs = now;
  }

  scanEnded(now) {
    const dt = now - this.scanStart;
    /* Longer than two and a half frames: it spans a dark spell (nothing lit, or the scan stopped):
       not a frame, so nothing shown from it. Longer than a frame but less: lines went dark as the
       picture changed, and it still holds one slot per LED: so per the frame's length. */
    if (dt > 0 && dt < 2.5 * this.scanPeriod) {
      const per = Math.min(dt, this.scanPeriod), e = this.scanEnergy, f = this.scanFrame;
      for (let i = 0; i < f.length; i++) f[i] = e[i] / per;
      this.scanFrameAt = now;
    }
    if (dt > 0) this.scanPeriod = dt < 1.3 * this.scanPeriod ? dt : this.scanPeriod * 1.05;
    this.scanEnergy.fill(0);
    this.scanStart = now;
    this.linesSeen = 0;
  }

  ledCurrents(cfgs, vcc) {
    // each line as a source/sink: voltage, resistance (Infinity = Hi-Z), current limit
    for (let k = 0; k < this.nLines; k++) {
      const cfg = cfgs[k];
      if (cfg.mode === 'out') {
        this.lineV[k] = cfg.level ? vcc : 0;
        this.lineR[k] = cfg.drive20 ? R_DRV20 : R_DRV5;
        this.lineMax[k] = cfg.drive20 ? I_MAX20 : I_MAX5;
      } else if (cfg.mode === 'in' && (cfg.pu || cfg.pd)) { this.lineV[k] = cfg.pu ? vcc : 0; this.lineR[k] = R_PULL; this.lineMax[k] = 0.1; }
      else { this.lineV[k] = 0; this.lineR[k] = Infinity; }
    }
    const cur = this.ledCur;
    cur.fill(0);
    let total = 0;
    this.litAnode = -1;
    /* LEDs sharing a cathode share its resistance and its limit, as those sharing an anode share the anode's.
       A scan never shares a cathode (one anode at a time); the rescue light's static frames do (one cathode,
       several anodes: firmware/src/kcrom.h). */
    const m = this.sinkCount;
    m.fill(0);
    for (let a = 0; a < this.nLines; a++) {
      if (this.lineR[a] === Infinity) continue;
      for (const [c] of this.ledsByAnode[a])
        if (this.lineR[c] !== Infinity && this.lineV[a] - this.lineV[c] > VF) m[c]++;
    }
    for (let a = 0; a < this.nLines; a++) {
      const ra = this.lineR[a];
      if (ra === Infinity) continue;
      const va = this.lineV[a];
      if (va - VF <= 0) continue;
      const list = this.ledsByAnode[a];
      let n = 0;
      for (const [c] of list) if (this.lineR[c] !== Infinity && va - this.lineV[c] > VF) n++;
      if (!n) continue;
      for (const [c, i] of list) {
        const rc = this.lineR[c];
        if (rc === Infinity) continue;
        const drop = va - this.lineV[c] - VF;
        if (drop <= 0) continue;
        const mc = m[c] || 1;
        cur[i] = Math.min(1000 * drop / (n * ra + RLED + mc * rc), this.lineMax[a] / n, this.lineMax[c] / mc);
        total += cur[i];
        if (this.litAnode < 0 && cur[i] > LIT_MA) this.litAnode = a;
      }
    }
    this.totalLedMa = total;
  }

  piezoChanged(chip, now, vcc) {
    // piezo: PB14 - PB15
    const [pa, pb] = this.piezo;
    const ca = chip.pinCfg(pa[0], pa[1]), cb = chip.pinCfg(pb[0], pb[1]);
    const v = ca.mode === 'out' && cb.mode === 'out' ? ca.level - cb.level : 0; // -1, 0, +1 (times VCC)
    if (v !== this.piezoV) {
      this.piezoV = v;
      this.audio.push(now, v);
      if (this.audio.length > 400000) this.audio.splice(0, 200000);
    }
  }

  /* Average LED current (mA) since the last call, and restart. */
  takeFrame(now) {
    this.integrate(now);
    const dt = now - this.frameStart;
    const out = new Float32Array(this.ledEnergy.length);
    let sum = 0;
    if (dt > 0) for (let i = 0; i < out.length; i++) { out[i] = this.ledEnergy[i] / dt; sum += out[i]; }
    if (dt > 0) this.ledAvgMa = sum;
    this.ledEnergy.fill(0);
    this.frameStart = now;
    return out;
  }

  /* The picture as a 12x12 grid [row][col] of average mA, front view. */
  grid(frame) {
    const g = Array.from({ length: 12 }, () => new Array(12).fill(0));
    this.leds.forEach((l, i) => { g[l.row][l.col] = frame[i]; });
    return g;
  }
}
