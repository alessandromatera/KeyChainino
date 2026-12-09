/*
 * usb.mjs: the CH592's USB controller in device mode (datasheet chapter 17, "USB Controller"), and a
 * computer at the other end of the cable (2026-11-25, for the stock firmware's USB link,
 * firmware/src/usblink.h). Enough of both for the firmware's USB devices, on our USB core
 * (firmware/src/usbdev.cpp), to enumerate and carry data both ways: the serial port
 * (firmware/src/usbcdc.cpp: the games, the updater, the test builds, the tree) and the bootloader's
 * drive (firmware/boot/usbmsc.cpp).
 *
 * The controller (17.2): the registers, read and written per byte; the transfer flag and its
 * interrupt (IRQ 22, R8_USB_INT_EN); RB_UC_INT_BUSY (while RB_UIF_TRANSFER is set every
 * transaction but a SETUP is answered NAK); each endpoint's response bits and toggles
 * (R8_UEPn_CTRL), its DMA buffer in RAM (R16_UEPn_DMA, the low 16 bits of the address; endpoints
 * 1-3 single-buffered, with both directions on the IN buffer is at DMA + 64, Table 17-4) and its
 * length (R8_UEPn_T_LEN, R8_USB_RX_LEN); a SETUP always taken into endpoint 0's buffer
 * (RB_UIS_SETUP_ACT). On the bus when the pins are USB's (R16_PIN_ANALOG_IE RB_PIN_USB_IE) with a
 * D+ pull-up (RB_UC_DEV_PU_EN and RB_UD_PORT_EN, or RB_UDP_PU_EN) and VBUS there. Not modelled:
 * host mode, double buffers, endpoints 4-7, RB_UEP_AUTO_TOG's flip (noted if set), suspend, the
 * NAK interrupt, FIFO overflow, low speed.
 *
 * The computer (UsbHost): what a desktop does with a serial port or a USB stick, at transaction level, in
 * simulated time. Attached (a test or the page says a computer is at the end of the cable, not a
 * charger) and seeing the pull-up, it resets the bus, reads the descriptors, sets an address and
 * the configuration; open() then does what a browser's Web Serial open() makes the system do
 * (SET_LINE_CODING, SET_CONTROL_LINE_STATE with DTR and RTS), close() drops DTR, write() sends
 * bulk OUT packets on the data interface's OUT endpoint, and the IN endpoint is read whenever the
 * port is open (at once again after a packet; a NAK asked again after 50 us for 20 ms after any
 * traffic, as a host with a read pending does, then once a 1 ms frame). Control requests NAKed are
 * asked again after 50 us. Each transaction takes no time; the firmware's interrupt runs between.
 *
 * A mass-storage device (an interface of class 08, the bootloader's drive) is
 * driven as a computer drives a USB stick, Bulk-Only Transport: GET_MAX_LUN once configured, then the commands
 * a test queues with scsi() (a CBW on the bulk OUT endpoint, the data either way, the CSW from the bulk IN),
 * one at a time, every transaction NAKed asked again after 50 us.
 */

const TRANSFER = 0x02, BUS_RST = 0x01, SUSPEND = 0x04;
const INT_BUSY = 0x08, DEV_PU_EN = 0x20, RESET_SIE = 0x04, CLR_ALL = 0x02, DMA_EN = 0x01;
const PORT_EN = 0x01;
const PIN_USB_IE = 0x80, UDP_PU_EN = 0x40;
const TOK_OUT = 0x00, TOK_IN = 0x20, TOK_IDLE = 0x30;
const SETUP_ACT = 0x80, TOG_OK = 0x40;
const RAM_BASE = 0x20000000;

export class UsbController {
  constructor(chip) {
    this.chip = chip;
    this.host = null;
    this.reset();
  }

  reset() {
    this.ctrl = 0x06; this.udev = 0x80; this.intEn = 0; this.devAd = 0; this.misSt = 0x20;
    this.intFg = 0; this.intSt = TOK_IDLE; this.rxLen = 0;
    this.mod41 = 0; this.mod23 = 0; this.mod567 = 0;
    this.dma = new Uint16Array(8); this.tLen = new Uint8Array(8); this.epCtrl = new Uint8Array(8);
  }

  /* The IRQ line. */
  get line() { return (this.intFg & this.intEn & 0x1f) !== 0; }

  /* On the bus: the pins USB's, a D+ pull-up, VBUS there. */
  attached() {
    const ie = this.chip.pinAnalogIe;
    if (!(ie & PIN_USB_IE)) return false;
    const pull = (ie & UDP_PU_EN) || ((this.ctrl & DEV_PU_EN) && (this.udev & PORT_EN));
    return !!pull && !(this.ctrl & RESET_SIE) && !!this.chip.board?.usb;
  }

  /* ---- registers (0x40008000 + off), a byte at a time ---- */

  read8(off) {
    switch (off) {
      case 0x00: return this.ctrl;
      case 0x01: return this.udev & 0x87;
      case 0x02: return this.intEn;
      case 0x03: return this.devAd;
      case 0x05: return this.misSt;
      case 0x06: return this.intFg | (this.intSt & TOG_OK) | 0x20; // bit 6 mirrors RB_UIS_TOG_OK, bit 5 SIE free
      case 0x07: return this.intSt;
      case 0x08: return this.rxLen;
      case 0x0c: return this.mod41;
      case 0x0d: return this.mod23;
      case 0x0e: return this.mod567;
    }
    if (off >= 0x10 && off < 0x20) { const n = (off - 0x10) >> 2, b = off & 3; return b < 2 ? (this.dma[n] >> (8 * b)) & 0xff : 0; }
    if (off >= 0x20 && off < 0x34) { const n = (off - 0x20) >> 2, b = off & 3; return b === 0 ? this.tLen[n] : b === 2 ? this.epCtrl[n] : 0; }
    return 0;
  }

  write8(off, v) {
    switch (off) {
      case 0x00:
        this.ctrl = v;
        if (v & CLR_ALL) { this.intFg = 0; this.intSt = TOK_IDLE; }
        if (v & RESET_SIE) { this.intFg = 0; this.intSt = TOK_IDLE; this.rxLen = 0; }
        this.changed();
        return;
      case 0x01: this.udev = (this.udev & 0x30) | (v & 0x87); this.changed(); return;
      case 0x02: this.intEn = v; return;
      case 0x03: this.devAd = v; return;
      case 0x06: // write 1 to clear the flags (bits 0-4); the rest reads only
        if (v & TRANSFER) {
          /* 17.2.1: a transfer and a SETUP both waiting are cleared one after the other, the transfer
             first: its clear leaves the SETUP (and the flag) for the second */
          if ((this.intSt & TOK_IDLE) !== TOK_IDLE) {
            this.intSt = (this.intSt & SETUP_ACT) | TOK_IDLE;
            if (!(this.intSt & SETUP_ACT)) this.intFg &= ~TRANSFER;
          } else {
            this.intSt &= ~SETUP_ACT;
            this.intFg &= ~TRANSFER;
          }
        }
        this.intFg &= ~(v & 0x1d);
        this.chip.irqCheck();
        this.host?.kick();
        return;
      case 0x0c: this.mod41 = v; return;
      case 0x0d: this.mod23 = v; return;
      case 0x0e: this.mod567 = v; return;
    }
    if (off >= 0x10 && off < 0x20) {
      const n = (off - 0x10) >> 2, b = off & 3;
      if (b < 2) this.dma[n] = (this.dma[n] & ~(0xff << (8 * b))) | (v << (8 * b));
      return;
    }
    if (off >= 0x20 && off < 0x34) {
      const n = (off - 0x20) >> 2, b = off & 3;
      if (b === 0) this.tLen[n] = v & 0x7f;
      else if (b === 2) {
        if ((v & 0x10) && n !== 0 && !this.autoTogNoted) { this.autoTogNoted = true; this.chip.diag('USB: RB_UEP_AUTO_TOG is not modelled'); }
        this.epCtrl[n] = v;
        this.host?.kick();
      }
      return;
    }
  }

  changed() { this.chip.usbChanged?.(); this.host?.kick(); }

  /* ---- the bus side (UsbHost calls these) ---- */

  busReset() {
    if (!this.attached()) return;
    this.intFg |= BUS_RST;
    this.chip.irqCheck();
  }

  /* Endpoint n's buffer in RAM, for direction 'out' or 'in'. */
  buffer(n, dir) {
    let a = RAM_BASE + this.dma[n];
    if (n >= 1 && n <= 3 && dir === 'in') {
      const mod = n === 1 ? this.mod41 >> 4 : n === 2 ? this.mod23 : this.mod23 >> 4;
      if (mod & 0x08) a += 64; // RX and TX both enabled: the IN buffer follows the OUT one
    }
    if (this.dma[n] & 3) this.chip.diag(`USB: endpoint ${n}'s buffer isn't 4-byte aligned`);
    return a - RAM_BASE;
  }

  enabled(n, dir) {
    if (n === 0) return true;
    const mod = n === 1 ? this.mod41 >> 4 : n === 2 ? this.mod23 : n === 3 ? this.mod23 >> 4 : 0;
    return !!(mod & (dir === 'out' ? 0x08 : 0x04));
  }

  /* The device answers its address only. */
  ours(addr) { return this.attached() && (this.ctrl & DMA_EN) && addr === (this.devAd & 0x7f); }

  setup(addr, bytes) {
    if (!this.ours(addr)) return 'timeout';
    const r = this.buffer(0, 'out');
    for (let i = 0; i < 8; i++) this.chip.ram[r + i] = bytes[i];
    this.intSt |= SETUP_ACT;
    this.intFg |= TRANSFER;
    this.chip.irqCheck();
    return 'ack';
  }

  out(addr, ep, data, pid) {
    if (!this.ours(addr) || !this.enabled(ep, 'out')) return 'timeout';
    if ((this.ctrl & INT_BUSY) && (this.intFg & TRANSFER)) return 'nak';
    const c = this.epCtrl[ep], res = (c >> 2) & 3;
    if (res === 2) return 'nak';
    if (res === 3) return 'stall';
    if (res === 1) return 'timeout';
    const r = this.buffer(ep, 'out');
    for (let i = 0; i < data.length; i++) this.chip.ram[r + i] = data[i];
    this.rxLen = data.length;
    const tog = ((c >> 7) & 1) === pid;
    this.intSt = (this.intSt & SETUP_ACT) | (tog ? TOG_OK : 0) | TOK_OUT | ep;
    this.intFg |= TRANSFER;
    this.chip.irqCheck();
    return 'ack';
  }

  in(addr, ep) {
    if (!this.ours(addr) || !this.enabled(ep, 'in')) return { r: 'timeout' };
    if ((this.ctrl & INT_BUSY) && (this.intFg & TRANSFER)) return { r: 'nak' };
    const c = this.epCtrl[ep], res = c & 3;
    if (res === 2) return { r: 'nak' };
    if (res === 3) return { r: 'stall' };
    const r = this.buffer(ep, 'in'), n = Math.min(this.tLen[ep], 64);
    const data = this.chip.ram.slice(r, r + n);
    this.intSt = (this.intSt & SETUP_ACT) | TOG_OK | TOK_IN | ep;
    this.intFg |= TRANSFER;
    this.chip.irqCheck();
    return { r: 'ack', data, pid: (c >> 6) & 1 };
  }
}

/* ------------------------------------------------------------------ *
 *  The computer                                                        *
 * ------------------------------------------------------------------ */

const NAK_RETRY_NS = 50e3, FRAME_NS = 1e6, ATTACH_NS = 20e6, RESET_NS = 10e6, ADDRESS_NS = 2e6;
const BUSY_NS = 20e6; // after traffic, a NAKed IN is asked again at once (a read pending); idle, once a frame
const ADDR = 5;

export class UsbHost {
  constructor(chip) {
    this.chip = chip;
    this.dev = chip.usb;
    this.dev.host = this;
    this.present = false;      // a computer at the end of the cable (not a charger)
    this.log = [];             // what happened, for the tests: [ns, text]
    this.reset();
  }

  reset() {
    this.state = 'detached';   // detached, enumerating, configured
    this.addr = 0;
    this.device = null; this.config = null; this.strings = [];
    this.portOpen = false;
    this.kind = null;          // 'serial' (a CDC data interface) or 'drive' (mass storage), once configured
    this.maxLun = null;        // a drive's GET_MAX_LUN
    this.scsiQueue = [];       // a drive's commands still to go (scsi())
    this.jobs = [];            // control requests a test asked for (request())
    this.tag = 0;
    this.inEp = 0; this.outEp = 0;
    this.togIn = 0; this.togOut = 0;
    this.outQueue = [];        // packets to send (Uint8Array, up to 64)
    this.received = [];        // bytes from the board
    this.task = null;          // the control transfer under way (a generator)
    this.ep0Size = 64;         // endpoint 0's packet size, as the device descriptor gives it
    this.pending = null;       // the transaction it asked for
    this.after = null;         // what comes next (functions run in order once the task is done)
    this.nextNs = Infinity;
    this.errors = [];
    this.repeats = 0;          // packets dropped as repeats (the wrong toggle)
    this.inRepeats = 0;        // the same on the bulk IN endpoint (the serial port's data)
    this.trafficNs = -Infinity; // the last data packet either way
  }

  note(t) { this.log.push([this.chip.nowNs(), t]); }

  /* A computer at the end of the cable, or not. */
  connect(on = true) { this.present = on; this.kick(); }

  /* ---- the scheduler's hooks (ch592.mjs) ---- */

  nextEvent() { return this.nextNs === Infinity ? Infinity : this.chip.cyclesAt(this.nextNs); }

  at(ns) { this.nextNs = Math.min(this.nextNs, ns); this.chip.reschedule(); }

  /* Something changed on the device side (a register): look again soon. */
  kick() {
    if (this.state === 'detached' && this.present && this.dev.attached()) this.at(this.chip.nowNs() + ATTACH_NS);
    else if (this.state !== 'detached' && !(this.present && this.dev.attached())) this.at(this.chip.nowNs());
    else if (this.pending || this.outQueue.length) this.at(this.chip.nowNs() + NAK_RETRY_NS);
  }

  /* Due by the same sum as nextEvent() (cycles are fractional: ch592.mjs's Timer.due). */
  sync() {
    if (this.nextNs === Infinity || this.chip.cpu.cycles < Math.ceil(this.chip.cyclesAt(this.nextNs))) return;
    const now = this.chip.nowNs();
    this.nextNs = Infinity;
    this.step(now);
  }

  /* ---- what the computer does next ---- */

  step(now) {
    const there = this.present && this.dev.attached();
    if (this.state !== 'detached' && !there) {
      this.note('detached');
      this.reset();
      this.onDetach?.(); // a browser's port errors and closes
      return;
    }
    if (!there) return;
    if (this.state === 'detached') {
      this.state = 'enumerating';
      this.note('attached: bus reset');
      this.dev.busReset();
      this.startTask(this.enumerate(), now + RESET_NS);
      return;
    }
    if (this.task) { this.runTask(now); return; }
    if (this.state === 'configured' && this.jobs.length) { this.startTask(this.jobs.shift()(), now + 1); return; }
    if (this.state === 'configured' && this.kind === 'drive') {
      if (this.scsiQueue.length) this.startTask(this.bot(this.scsiQueue.shift()), now + 1);
      return;
    }
    if (this.state !== 'configured' || !this.portOpen) return;
    /* the data interface: what is queued goes out, else the IN endpoint is read */
    if (this.outQueue.length) {
      const p = this.outQueue[0];
      const r = this.dev.out(this.addr, this.outEp, p, this.togOut);
      if (r === 'ack') { this.outQueue.shift(); this.togOut ^= 1; this.trafficNs = now; this.at(now + 1); return; }
      if (r === 'stall') { this.errors.push('bulk OUT stalled'); this.outQueue = []; return; }
      // NAK: try the IN side meanwhile, and the OUT again soon
    }
    const r = this.dev.in(this.addr, this.inEp);
    if (r.r === 'ack') {
      if (r.pid === this.togIn) { // a repeat (our ACK lost) would carry the old toggle: dropped
        for (const b of r.data) this.received.push(b);
        this.togIn ^= 1;
        this.trafficNs = now;
        this.onData?.(r.data);
      } else {
        this.inRepeats++;  // counted: a device that toggles wrong loses data here
        this.note(`bulk IN: DATA${r.pid} again (${r.data.length} bytes), dropped as a repeat`);
      }
      this.at(now + 1);
      return;
    }
    if (r.r === 'stall') { this.errors.push('bulk IN stalled'); return; }
    this.at(now + (this.outQueue.length || now - this.trafficNs < BUSY_NS ? NAK_RETRY_NS : FRAME_NS));
  }

  startTask(gen, atNs) {
    this.task = gen;
    this.pending = null;
    this.advance(undefined);
    this.at(atNs);
  }

  /* Feed the task the last result and take its next transaction (or its end). */
  advance(result) {
    let n;
    try { n = this.task.next(result); } catch (e) {
      this.errors.push(String(e.message || e));
      this.note(`error: ${e.message || e}`);
      this.task = null; this.pending = null;
      return;
    }
    if (n.done) { this.task = null; this.pending = null; this.at(this.chip.nowNs() + 1); return; }
    this.pending = n.value;
  }

  runTask(now) {
    const t = this.pending;
    if (!t) return;
    if (t.wait) { this.pending = null; this.advance(undefined); this.at(now + t.wait); return; }
    let res;
    if (t.kind === 'setup') res = this.dev.setup(this.addr, t.data);
    else if (t.kind === 'out') res = this.dev.out(this.addr, t.ep ?? 0, t.data, t.pid);
    else res = this.dev.in(this.addr, t.ep ?? 0);
    const r = typeof res === 'string' ? res : res.r;
    if (r === 'nak' || r === 'timeout') {
      t.tries = (t.tries || 0) + 1;
      if (t.tries > 20000) { this.advance({ r: 'gave up' }); return; } // a second of NAKs: the request fails
      this.at(now + NAK_RETRY_NS);
      return;
    }
    this.advance(typeof res === 'string' ? { r } : res);
    if (this.task) this.at(now + 1);
  }

  /* ---- control transfers (generators: yield a transaction, get its result) ---- */

  *control(reqType, req, value, index, length, dataOut) {
    const setup = [reqType, req, value & 0xff, value >> 8, index & 0xff, index >> 8, length & 0xff, length >> 8];
    yield { kind: 'setup', data: setup };
    if (reqType & 0x80) {
      const got = [];
      let pid = 1;
      for (;;) {
        const r = yield { kind: 'in' };
        if (r.r === 'stall') throw new Error(`request ${req.toString(16)} stalled`);
        if (r.r !== 'ack') throw new Error(`request ${req.toString(16)}: ${r.r}`);
        /* The wrong toggle is a repeat to a host (its ACK lost): taken, thrown away, asked again, as a
           real computer does (a device that answers so still works with one; counted in repeats). */
        if (r.pid !== pid) {
          if (++this.repeats > 1000) throw new Error(`request ${req.toString(16)}: DATA${r.pid} for ever`);
          continue;
        }
        got.push(...r.data);
        pid ^= 1;
        if (r.data.length < this.ep0Size || got.length >= length) break; // a short packet ends the data stage
      }
      const s = yield { kind: 'out', data: [], pid: 1 };
      if (s.r !== 'ack') throw new Error(`request ${req.toString(16)}: status stage ${s.r}`);
      return new Uint8Array(got);
    }
    if (dataOut) {
      const r = yield { kind: 'out', data: dataOut, pid: 1 };
      if (r.r !== 'ack') throw new Error(`request ${req.toString(16)}: data stage ${r.r}`);
    }
    const s = yield { kind: 'in' };
    if (s.r === 'stall') throw new Error(`request ${req.toString(16)} stalled`);
    if (s.r !== 'ack' || s.data.length !== 0 || s.pid !== 1) throw new Error(`request ${req.toString(16)}: status stage ${s.r} ${s.data?.length}`);
    return null;
  }

  *enumerate() {
    this.addr = 0;
    this.ep0Size = 64; // until the device says: its first packet is short if its endpoint 0 is smaller
    const d0 = yield* this.control(0x80, 6, 0x0100, 0, 64);
    if (d0.length < 8) throw new Error('device descriptor too short');
    this.ep0Size = d0[7]; // bMaxPacketSize0: 8, 16, 32 or 64
    if (![8, 16, 32, 64].includes(this.ep0Size)) throw new Error(`bMaxPacketSize0 ${this.ep0Size}`);
    yield* this.control(0x00, 5, ADDR, 0, 0);
    this.addr = ADDR;
    yield { wait: ADDRESS_NS };
    this.device = yield* this.control(0x80, 6, 0x0100, 0, 18);
    const head = yield* this.control(0x80, 6, 0x0200, 0, 9);
    const total = head[2] | (head[3] << 8);
    this.config = yield* this.control(0x80, 6, 0x0200, 0, total);
    const langs = yield* this.control(0x80, 6, 0x0300, 0, 255);
    const lang = langs.length >= 4 ? langs[2] | (langs[3] << 8) : 0x0409;
    for (let i = 1; i <= 3; i++) {
      if (!this.device[13 + i]) continue;
      const s = yield* this.control(0x80, 6, 0x0300 | this.device[13 + i], lang, 255);
      let t = '';
      for (let k = 2; k + 1 < s.length; k += 2) t += String.fromCharCode(s[k] | (s[k + 1] << 8));
      this.strings[i] = t;
    }
    this.findEndpoints();
    yield* this.control(0x00, 9, this.config[5], 0, 0);
    this.togIn = this.togOut = 0;
    if (this.kind === 'drive') this.maxLun = (yield* this.control(0xa1, 0xfe, 0, 0, 1))[0]; // GET_MAX_LUN
    this.state = 'configured';
    this.note(`configured: ${this.strings[1]} ${this.strings[2]} ${this.strings[3]}`);
    if (this.wantOpen && this.kind === 'serial') yield* this.openPort();
  }

  /* The data interface (class 0x0A) or the mass-storage one (class 0x08): its bulk OUT and IN endpoints. */
  findEndpoints() {
    const c = this.config;
    let cls = -1;
    for (let i = 0; i < c.length; i += c[i]) {
      if (!c[i]) break;
      if (c[i + 1] === 4) cls = c[i + 5];
      if (c[i + 1] === 5 && (cls === 0x0a || cls === 0x08) && (c[i + 3] & 3) === 2) {
        this.kind = cls === 0x08 ? 'drive' : 'serial';
        if (c[i + 2] & 0x80) this.inEp = c[i + 2] & 0x0f;
        else this.outEp = c[i + 2] & 0x0f;
      }
    }
    if (!this.inEp || !this.outEp) throw new Error('no CDC data interface and no mass-storage interface');
  }

  /* ---- a drive: Bulk-Only Transport ---- */

  *bulkOut(bytes) {
    for (let i = 0; i < bytes.length || (i === 0 && !bytes.length); i += 64) {
      const r = yield { kind: 'out', ep: this.outEp, data: bytes.subarray(i, i + 64), pid: this.togOut };
      if (r.r !== 'ack') throw new Error(`bulk OUT: ${r.r}`);
      this.togOut ^= 1;
    }
  }

  /* Up to n bytes from the bulk IN endpoint: a short packet ends it early. */
  *bulkIn(n) {
    const got = [];
    while (got.length < n) {
      const r = yield { kind: 'in', ep: this.inEp };
      if (r.r !== 'ack') throw new Error(`bulk IN: ${r.r}`);
      if (r.pid !== this.togIn) { this.inRepeats++; continue; } // a repeat (its ACK lost): dropped
      this.togIn ^= 1;
      got.push(...r.data);
      if (r.data.length < 64) break;
    }
    return new Uint8Array(got);
  }

  /* One command: the CBW, its data, the CSW. cmd = { cb, in: n | out: bytes }; done, data, status set at its end. */
  *bot(cmd) {
    const tag = (this.tag = (this.tag + 1) >>> 0);
    const len = cmd.out ? cmd.out.length : cmd.in || 0;
    const cbw = new Uint8Array(31);
    const v = new DataView(cbw.buffer);
    v.setUint32(0, 0x43425355, true); // "USBC"
    v.setUint32(4, tag, true);
    v.setUint32(8, len, true);
    cbw[12] = cmd.out ? 0x00 : 0x80;
    cbw[14] = cmd.cb.length;
    cbw.set(cmd.cb, 15);
    yield* this.bulkOut(cbw);
    if (cmd.out) yield* this.bulkOut(cmd.out);
    else if (len) cmd.data = yield* this.bulkIn(len);
    const csw = yield* this.bulkIn(13);
    const w = new DataView(csw.buffer);
    if (csw.length !== 13 || w.getUint32(0, true) !== 0x53425355 || w.getUint32(4, true) !== tag) throw new Error('bad CSW');
    cmd.residue = w.getUint32(8, true);
    cmd.status = csw[12];
    cmd.done = true;
  }

  *openPort() {
    yield* this.control(0x21, 0x20, 0, 0, 7, [0x00, 0xc2, 0x01, 0x00, 0, 0, 8]); // SET_LINE_CODING 115200 8N1
    yield* this.control(0x21, 0x22, 3, 0, 0); // SET_CONTROL_LINE_STATE: DTR, RTS
    this.portOpen = true;
    this.note('port open (DTR)');
  }

  *closePort() {
    yield* this.control(0x21, 0x22, 0, 0, 0);
    this.portOpen = false;
    this.note('port closed (no DTR)');
  }

  /* ---- what a test or the page does ---- */

  /* The port opened (now, or once enumerated). */
  open() {
    this.wantOpen = true;
    if (this.state === 'configured' && !this.portOpen && !this.task) this.startTask(this.openPort(), this.chip.nowNs());
  }

  close() {
    this.wantOpen = false;
    if (this.state === 'configured' && this.portOpen && !this.task) this.startTask(this.closePort(), this.chip.nowNs());
  }

  write(data) {
    const b = typeof data === 'string' ? new TextEncoder().encode(data) : Uint8Array.from(data);
    for (let i = 0; i < b.length; i += 64) this.outQueue.push(b.subarray(i, i + 64));
    this.at(this.chip.nowNs());
  }

  /* A drive: a SCSI command block queued (opts: { in: n } bytes to read, or { out: bytes } to write); the
     object returned gets done, data (what came in), status (the CSW's) and residue once it has run. */
  scsi(cb, opts = {}) {
    const cmd = { cb: Uint8Array.from(cb), in: opts.in, out: opts.out && Uint8Array.from(opts.out), done: false };
    this.scsiQueue.push(cmd);
    this.at(this.chip.nowNs());
    return cmd;
  }

  /* A control request of a test's own, once configured: the object returned gets done, r ('ok', 'stall' or what
     went wrong) and data (an IN request's reply). A CLEAR_FEATURE(ENDPOINT_HALT) that the device takes puts
     this side's toggle for that endpoint back to DATA0 too, as a computer does (USB 2.0, 9.4.5). */
  request(type, req, value, index, length, data) {
    const res = { done: false };
    const self = this;
    this.jobs.push(function* () {
      try {
        res.data = yield* self.control(type, req, value, index, length, data);
        res.r = 'ok';
        if (type === 0x02 && req === 1 && value === 0) {
          if (index === (0x80 | self.inEp)) self.togIn = 0;
          if (index === self.outEp) self.togOut = 0;
        }
      } catch (e) {
        res.r = /stall/.test(e.message) ? 'stall' : String(e.message || e);  // in the data or the status stage
      }
      res.done = true;
    });
    this.at(this.chip.nowNs());
    return res;
  }

  /* What the board sent since the last call, as text. */
  take() {
    const s = new TextDecoder().decode(Uint8Array.from(this.received));
    this.received = [];
    return s;
  }
}
