/*
 * ui.mjs: the simulator page. Draws the KC-USB front to scale from
 * board.json, lights each LED from its simulated current (lightLevel(),
 * board.mjs: a log scale over the firmware's 512:1 ladder), plays the
 * piezo through WebAudio, and wires buttons, keyboard and touch.
 */
import { Simulator } from './sim.mjs';
import { CELL_MAH, cellUsedAt, lightLevel } from './board.mjs';
import { readGame, placeGame, gameHeader, KC_LIB_BASE, KC_LIB_END, KC_LIB_ALIGN } from './kc-game.mjs';
import { openLastGame } from './script.mjs';
import { boardFaceSvg, switchSize } from './board-art.mjs';

const STORE_KEY = 'kcusb-sim-dataflash-v1';
const CELL_KEY = 'kcusb-sim-cell-used-mah-v1';
/* Open-circuit volts for the meter's colours. The firmware never stops on the cell's voltage
   (2026-11-15): under about LOW_V its goodbye blinks an empty battery, and that is all. Under STOP_V
   the cell is as good as spent: the LEDs go dim and the chip's own reset is near. */
const LOW_V = 2.7, STOP_V = 2.6;
const PX = 14; // canvas pixels per mm (before devicePixelRatio)

function b64ToBytes(s) {
  const bin = atob(s);
  const out = new Uint8Array(bin.length);
  for (let i = 0; i < bin.length; i++) out[i] = bin.charCodeAt(i);
  return out;
}
function bytesToB64(bytes) {
  let s = '';
  for (let i = 0; i < bytes.length; i += 0x8000) s += String.fromCharCode.apply(null, bytes.subarray(i, i + 0x8000));
  return btoa(s);
}
const store = {
  get(k) { try { return localStorage.getItem(k); } catch { return null; } },
  set(k, v) { try { localStorage.setItem(k, v); } catch { /* private mode: saves last for the session */ } },
  del(k) { try { localStorage.removeItem(k); } catch { /* ignore */ } },
};

/* One LED's light at (x, y) mm, t from lightLevel(): 0 the faintest level, 1 a
   lone full pixel. Each of the firmware's four lights has to look different
   here: the dot grows and gets stronger step by step, from a small pale dot
   (the faintest, still plain to see) to a large hot core with a halo (full).
   test/page-check.mjs draws them side by side and checks they differ. */
export function drawLight(ctx, x, y, t) {
  const q = Math.sqrt(t);
  if (t > 0.15) {
    const r = 0.55 + 1.05 * t;
    const halo = ctx.createRadialGradient(x, y, 0, x, y, r);
    halo.addColorStop(0, `rgba(255, 40, 24, ${Math.min(0.8, 0.75 * t)})`);
    halo.addColorStop(0.5, `rgba(240, 28, 18, ${Math.min(0.45, 0.4 * t)})`);
    halo.addColorStop(1, 'rgba(230, 20, 12, 0)');
    ctx.fillStyle = halo;
    ctx.beginPath();
    ctx.arc(x, y, r, 0, Math.PI * 2);
    ctx.fill();
  }
  const rc = 0.2 + 0.5 * Math.pow(t, 0.6), al = Math.min(1, 0.45 + 0.55 * q), hot = t * t;
  const core = ctx.createRadialGradient(x, y, 0, x, y, rc);
  core.addColorStop(0, `rgba(${Math.round(215 + 40 * Math.min(1, t))}, ${Math.round(30 + 185 * Math.min(1, hot))}, ${Math.round(22 + 150 * Math.min(1, hot))}, ${al})`);
  core.addColorStop(0.65, `rgba(${Math.round(205 + 50 * Math.min(1, t))}, ${Math.round(24 + 40 * Math.min(1, hot))}, ${Math.round(16 + 24 * Math.min(1, hot))}, ${al})`);
  core.addColorStop(1, `rgba(${Math.round(200 + 40 * Math.min(1, t))}, 20, 12, 0)`);
  ctx.fillStyle = core;
  ctx.beginPath();
  ctx.arc(x, y, rc, 0, Math.PI * 2);
  ctx.fill();
}

export function start({ board: boardDef, firmware, firmwareName }) {
  const $ = (id) => document.getElementById(id);
  const canvas = $('board');
  const ctx = canvas.getContext('2d');
  let sim, speed = 1, soundOn = true, debugEn = false;
  /* ?embed: KC Studio's frame: the board alone, saves not kept, and a game it sends (message 'kc-run') played */
  const embed = new URLSearchParams(location.search).has('embed');
  /* KC Studio's frame is sandboxed: allow-scripts, an origin of its own, but its address is
     still the page's: messages go to that origin and are taken only from it. From a file there is no origin to name. */
  const PARENT = location.protocol === 'file:' ? '*' : location.origin;
  if (embed) document.body.classList.add('embed');
  let cellUsed = +store.get(CELL_KEY) || 0; // mAh drawn from the cell in the clip: kept in this browser
  if (!(cellUsed >= 0 && cellUsed <= CELL_MAH)) cellUsed = 0;

  /* ------------------------------ setup ------------------------------ */

  function makeSim(bytes, name) {
    sim = new Simulator(boardDef, { debugEn });
    sim.onDiag = (msg, t) => addLog(msg, t);
    sim.chip.onFlashWrite = () => saveSoon();
    sim.chip.onState = () => updateStatus();
    /* a .uf2 goes in behind the page's own bootloader, as the drive would write it */
    const fw = sim.load(bytes, name, { bootloader: b64ToBytes(firmware) });
    const saved = embed ? null : store.get(STORE_KEY);
    if (saved) { try { sim.setDataFlash(b64ToBytes(saved)); } catch { /* corrupt: start blank */ } }
    sim.board.setCell($('cell').checked);
    sim.board.setUsb($('usb').checked);
    sim.board.setCellUsed(cellUsed);
    drawSamples.length = 0;
    $('fwname').textContent = `${name} (${(fw.size / 1024).toFixed(1)} KB, ${fw.kind})`;
    $('log').textContent = '';
    audio.reset();
    bornNs = sim.chip.nowNs();
    powerSeen = powerShown = null;
    stopped = false;
  }

  /* KC Studio's Stop: the simulated board halts where it is, matrix blank, no sound; Run or Restart makes a
     new board, so it starts fresh. Only the embed frame is sent it. */
  let stopped = false;
  function stopSim() {
    stopped = true;
    script = [];
    for (const n of Object.keys(sim.board.buttons)) sim.press(n, false);
    picture.fill(0);
    for (const s of slices) s.fill(0);
    audio.reset();
    parent.postMessage({ type: 'kc-sim-state', stopped: true, text: 'Stopped. Run starts it again' }, PARENT);
  }

  let saveTimer = 0;
  function saveSoon() {
    if (embed) return;
    clearTimeout(saveTimer);
    saveTimer = setTimeout(() => store.set(STORE_KEY, bytesToB64(sim.dataFlash())), 300);
  }

  /* ---- a game from KC Studio ---- */

  let script = [], lastGame = null;
  /* the first free 4 KB place after the games in the library (the stock ones lie from KC_LIB_BASE) */
  function libraryEnd() {
    let at = KC_LIB_BASE;
    for (let a = KC_LIB_BASE; a < KC_LIB_END; a += KC_LIB_ALIGN) {
      const h = gameHeader(sim.chip.flash.subarray(a, a + 80));
      if (h && h.base === a && h.end > a) { at = Math.ceil(h.end / KC_LIB_ALIGN) * KC_LIB_ALIGN; a = at - KC_LIB_ALIGN; }
    }
    return at;
  }
  function runGame(kcg) {
    lastGame = kcg;
    const game = readGame(kcg);
    if (!game) throw new Error('not a game file');
    makeSim(b64ToBytes(firmware), firmwareName);
    const at = libraryEnd();
    const where = game.fixups ? at : game.base;
    sim.chip.flash.set(placeGame(game, where), where);
    const t0 = sim.chip.nowNs();
    script = openLastGame(game.kind === 'TOOL' ? 'TOOL' : 'GAME').map(([ms, what, names]) => ({ ns: t0 + ms * 1e6, what, names }));
    parent.postMessage({ type: 'kc-sim-state', game: game.name, text: `Playing ${game.name}. D-pad: arrow keys; A: X; B: Z. Hold B + A to leave.` }, PARENT);
  }
  function scriptTick() {
    while (script.length && sim.chip.nowNs() >= script[0].ns) {
      const step = script.shift();
      for (const n of step.names) sim.press(n, step.what === 'down');
    }
  }
  let started = false;
  window.addEventListener('message', (e) => {
    if (e.source !== parent || (PARENT !== '*' && e.origin !== PARENT)) return;
    if (e.data?.type === 'kc-sound') { $('esound').checked = !!e.data.on; $('esound').dispatchEvent(new Event('change')); return; }
    if (e.data?.type === 'kc-restart') { $('erestart').click(); return; }
    if (e.data?.type === 'kc-stop') { stopSim(); return; }
    if (e.data?.type === 'kc-power') { powerOn(); return; }
    if (e.data?.type === 'kc-sim-hello') { if (started) parent.postMessage({ type: 'kc-sim-ready' }, PARENT); return; }
    if (e.data?.type !== 'kc-run') return;
    try { runGame(new Uint8Array(e.data.kcg)); } catch (err) { parent.postMessage({ type: 'kc-sim-state', text: `Could not run it: ${err.message}` }, PARENT); }
  });

  /* ---- the page's "Switch it on" (the website's KC-USB page, 2026-12-05: a mouse can't hold two switches, and the
     owner couldn't start the board there) ---- */

  /* Left + A held 0.4 s, as a hand switches the board on: only while it isn't on, and not before half a second from
     power-on (the firmware takes no button held through its start). */
  let bornNs = 0;
  function powerOn() {
    if (powerShown === true) return;  // on: Left and A would act in the menu or the game
    const at = Math.max(sim.chip.nowNs(), bornNs + 500e6);
    script.push({ ns: at, what: 'down', names: ['left', 'a'] }, { ns: at + 400e6, what: 'up', names: ['left', 'a'] });
    script.sort((x, y) => x.ns - y.ns);
  }
  /* On or asleep (the chip running, or in its deep sleep), told to the page that holds this frame once it has stayed
     so for 0.4 s, so the page can offer the switch while the board is dark. */
  let powerShown = null, powerSeen = null, powerSeenAt = 0;
  function reportPower() {
    const on = sim.chip.state === 'run', now = sim.chip.nowNs();
    if (on !== powerSeen) { powerSeen = on; powerSeenAt = now; }
    if (powerSeen === powerShown || now - powerSeenAt < 400e6) return;
    powerShown = powerSeen;
    if (embed && parent !== window) parent.postMessage({ type: 'kc-sim-power', on: powerShown }, PARENT);
  }

  function addLog(msg, t) {
    const line = document.createElement('div');
    line.textContent = `${(t / 1e9).toFixed(3)} s  ${msg}`;
    $('log').prepend(line);
    while ($('log').childNodes.length > 60) $('log').lastChild.remove();
  }

  /* ------------------------------ drawing ---------------------------- */

  const W = boardDef.size[0], H = boardDef.size[1];
  const MARGIN = 6; // mm around the board for labels
  /* The board as KC Studio's upload pictures draw it (web/src/board-art.mjs, since 2026-11-26): outline, plated ring, the LEDs' bodies, silkscreen,
     switches. Rendered once per canvas size from its SVG, then the light and the pressed caps go on top each frame. */
  const art = {
    outline: boardDef.outline, hole: boardDef.hole,
    leds: boardDef.leds.map((l) => [l.pos[0], l.pos[1], l.col, l.row]),
    buttons: Object.fromEntries(boardDef.buttons.map((b) => [b.name, [b.pos[0], b.pos[1], b.rot]])),
  };
  let face = null;
  function buildFace() {
    const svg = `<svg xmlns="http://www.w3.org/2000/svg" width="${canvas.width}" height="${canvas.height}" ` +
      `viewBox="${-MARGIN} -1 ${W + 2 * MARGIN} ${H + 2}">${boardFaceSvg(art)}</svg>`;
    const img = new Image();
    img.onload = () => { face = img; };
    img.src = `data:image/svg+xml;charset=utf-8,${encodeURIComponent(svg)}`;
  }
  function resize() {
    const dpr = window.devicePixelRatio || 1;
    canvas.width = Math.round((W + 2 * MARGIN) * PX * dpr);
    canvas.height = Math.round((H + 2) * PX * dpr);
    ctx.setTransform(PX * dpr, 0, 0, PX * dpr, MARGIN * PX * dpr, 1 * PX * dpr);
    face = null;
    buildFace();
  }


  function roundRect(x, y, w, h, r) {
    ctx.beginPath();
    if (ctx.roundRect) ctx.roundRect(x, y, w, h, r); else ctx.rect(x, y, w, h);
  }

  function drawBoard(frame) {
    ctx.save();
    ctx.setTransform(1, 0, 0, 1, 0, 0);
    ctx.clearRect(0, 0, canvas.width, canvas.height);
    if (face) ctx.drawImage(face, 0, 0, canvas.width, canvas.height);   // no shadow on board pictures
    ctx.restore();
    // USB-C: the plug at the bottom edge when connected (the connector's outline on the board went, 2026-11-26)
    const u = boardDef.usb;
    if (sim.board.usb) {
      ctx.fillStyle = '#454a53';
      roundRect(u.pos[0] - 4.1, H - 0.4, 8.2, 1.9, 0.5);
      ctx.fill();
    }
    // a pressed switch: its cap red
    for (const b of boardDef.buttons) {
      if (!sim.board.buttons[b.name].pressed) continue;
      const [, , cw, ch] = switchSize(b.rot);
      roundRect(b.pos[0] - cw / 2, b.pos[1] - ch / 2, cw, ch, 0.75);
      ctx.fillStyle = '#c8352a';
      ctx.fill();
    }
    // the light: the LED's body turns red with its level, then drawLight's dot and halo (the four levels kept apart,
    // page-check.mjs). No smoothing over screen frames here: it smeared moving pictures (a text scroll steps every
    // 50 ms); the picture is one whole scan frame (see the loop).
    for (let i = 0; i < boardDef.leds.length; i++) {
      const t = lightLevel(frame[i]);
      if (t < 0) continue;
      const l = boardDef.leds[i];
      ctx.save();
      ctx.translate(l.pos[0], l.pos[1]);
      ctx.rotate(Math.PI / 4);                     // as placed (KiCad -45) and as board-art.mjs draws them
      ctx.globalAlpha = Math.min(1, 0.35 + 0.65 * Math.sqrt(t));
      roundRect(-0.8, -0.4, 1.6, 0.8, 0.12);
      ctx.fillStyle = '#ff2e1f';
      ctx.fill();
      ctx.restore();
      drawLight(ctx, l.pos[0], l.pos[1], t);
    }
  }

  /* ------------------------------- audio ----------------------------- */

  const audio = {
    ctx: null, next: 0, lastNs: 0, idx: 0, v: 0, hp: 0, hpIn: 0, lp: 0,
    reset() { this.lastNs = sim ? sim.chip.nowNs() : 0; this.idx = 0; this.v = 0; if (sim) sim.board.audio.length = 0; },
    ensure() {
      if (this.ctx || !soundOn) return;
      const AC = window.AudioContext || window.webkitAudioContext;
      if (!AC) return;
      this.ctx = new AC();
    },
    /* Render the piezo voltage from lastNs to nowNs and queue it. */
    pump(nowNs) {
      const ev = sim.board.audio;
      const ctxA = this.ctx;
      if (!ctxA || !soundOn || speed !== 1 || ctxA.state !== 'running') {
        if (ev.length) { this.v = ev[ev.length - 1]; ev.length = 0; this.idx = 0; }
        this.lastNs = nowNs;
        return;
      }
      const rate = ctxA.sampleRate;
      const n = Math.floor((nowNs - this.lastNs) * rate / 1e9);
      if (n <= 0) return;
      const buf = ctxA.createBuffer(1, n, rate);
      const out = buf.getChannelData(0);
      let i = this.idx;
      const t0 = this.lastNs, dt = 1e9 / rate;
      for (let s = 0; s < n; s++) {
        const t = t0 + s * dt;
        while (i < ev.length && ev[i] <= t) { this.v = ev[i + 1]; i += 2; }
        // DC block + a little low-pass: a piezo doesn't pass DC or square edges
        const x = this.v;
        this.hp = 0.995 * (this.hp + x - this.hpIn);
        this.hpIn = x;
        this.lp += (this.hp - this.lp) * 0.35;
        out[s] = this.lp * 0.25;
      }
      ev.splice(0, i);
      this.idx = 0;
      this.lastNs = t0 + n * dt;
      const src = ctxA.createBufferSource();
      src.buffer = buf;
      src.connect(ctxA.destination);
      const when = Math.max(this.next, ctxA.currentTime + 0.06);
      src.start(when);
      this.next = when + n / rate;
    },
  };

  /* ------------------------------- status ---------------------------- */

  const STATE = { run: 'running', sleep: 'asleep', bootloader: 'ROM bootloader', off: 'off' };
  function updateStatus() {
    const c = sim.chip, b = sim.board;
    $('state').textContent = STATE[c.state] || c.state;
    $('state').dataset.s = c.state;
    $('fsys').textContent = c.state === 'run' ? `${(c.fsys / 1e6).toFixed(c.fsys < 1e6 ? 3 : 1)} MHz` : 'stopped';
    $('vcc').textContent = `${b.vcc().toFixed(2)} V`;
    const i = b.chipCurrent();
    $('current').textContent = i >= 1e-3 ? `${(i * 1e3).toFixed(1)} mA` : `${(i * 1e6).toFixed(1)} µA`;
    $('simtime').textContent = `${(c.nowNs() / 1e9).toFixed(1)} s`;
  }

  /* ------------------------------- cell ------------------------------ */

  const drawSamples = []; // [sim ns, mAh used], one a simulated second, the last 10 s
  let cellShownAt = -1e9, cellSavedAt = 0, sliderAt = -1e9;
  const span = (h) => h < 1 / 60 ? 'under a minute' : h < 1 ? `${Math.round(h * 60)} min` : h < 48 ? `${h.toFixed(h < 10 ? 1 : 0)} h`
    : h < 24 * 365 ? `${Math.round(h / 24)} days` : h < 24 * 365 * 5 ? `${(h / 24 / 365).toFixed(1)} years` : 'over 5 years';
  function updateCell(force) {
    const b = sim.board, now = sim.chip.nowNs(), wall = performance.now();
    cellUsed = b.cellUsedMah;
    const lastS = drawSamples[drawSamples.length - 1];
    if (!lastS || now - lastS[0] >= 1e9) {
      drawSamples.push([now, cellUsed]);
      while (drawSamples.length > 11) drawSamples.shift();
    }
    if (wall - cellSavedAt > 5000) { cellSavedAt = wall; store.set(CELL_KEY, cellUsed.toFixed(4)); }
    if (!force && wall - cellShownAt < 250) return;
    cellShownAt = wall;
    const left = 1 - cellUsed / CELL_MAH, stopAt = cellUsedAt(STOP_V);
    $('cellbar').style.width = `${(100 * left).toFixed(1)}%`;
    $('cellmeter').dataset.s = b.cellV < STOP_V ? 'empty' : b.cellV < LOW_V ? 'low' : 'ok';
    $('cellinfo').textContent = `${(100 * left).toFixed(left > 0.995 ? 2 : 1)}% left · ${cellUsed.toFixed(cellUsed < 10 ? 3 : 1)} of ${CELL_MAH} mAh used`;
    if (wall - sliderAt > 1000) {
      $('cellv').value = b.cellV.toFixed(2);
      $('cellvv').textContent = `${b.cellV.toFixed(2)} V`;
    }
    const first = drawSamples[0];
    let text;
    if (!b.cellIn) text = 'no cell in the clip';
    else if (b.usb) text = 'on USB: nothing is drawn from the cell';
    else if (cellUsed >= stopAt) text = `under ${STOP_V} V: the cell is nearly spent (the firmware carries on until the chip itself resets, near 1.5 V)`;
    else if (now - first[0] < 1e9) text = 'measuring the draw…';
    else {
      const ma = (cellUsed - first[1]) / ((now - first[0]) / 3.6e12);
      const shown = ma >= 0.1 ? `${ma.toFixed(1)} mA` : `${(ma * 1000).toFixed(1)} µA`;
      text = ma > 0 ? `drawing ${shown} (last ${Math.round((now - first[0]) / 1e9)} s) · like this, ${span((stopAt - cellUsed) / ma)} until the cell is spent` : 'nothing drawn';
    }
    $('celldraw').textContent = text;
  }
  /* The cell changed by hand: forget the measured draw, keep the new state. */
  function cellChanged() {
    cellUsed = sim.board.cellUsedMah;
    drawSamples.length = 0;
    store.set(CELL_KEY, cellUsed.toFixed(4));
    updateCell(true);
  }

  /* ------------------------------- loop ------------------------------ */

  let last = performance.now(), busyMs = 0, simMsDone = 0, wallMsDone = 0, owedMs = 0;
  const WINDOW_MS = 10; // one scan frame
  const picture = new Float32Array(boardDef.leds.length);
  /* What's drawn: the last whole scan frame (board.mjs scanFrame: from one
     frame's start to the next, found on the pins), so every LED shows one
     slot's light, never part of one: a moving picture is as sharp as the
     firmware drew it. Until 2026-11-13 the window below went through an
     eye average of 20 ms as well, and on the log scale the trail it left
     looked nearly full: the text scroll couldn't be read. With
     nothing lit for SCAN_FRESH_NS (no frame to find), the window below is
     drawn, so the screen goes dark as it should. */
  const SCAN_FRESH_NS = 25e6;
  let slices = Array.from({ length: WINDOW_MS }, () => new Float32Array(boardDef.leds.length)), sliceAt = 0;
  function frame(now) {
    const wall = Math.min(50, now - last);
    last = now;
    if (speed > 0 && !stopped) {
      const t = performance.now();
      /* The picture is the LEDs' average current over the last WINDOW_MS
         of simulated time, in 1 ms slices. The scan repeats every 10 ms and
         the screen redraws every 16.7 ms or so: a window of a whole scan
         frame holds every slot once wherever it
         starts, so a still picture doesn't flicker, and a moving one is
         sharp again one screen frame after it changes. */
      owedMs += wall * speed;
      while (owedMs >= 1) {
        sim.run(1, 1);
        owedMs -= 1;
        if (script.length) scriptTick();
        const slice = sim.board.takeFrame(sim.chip.nowNs());
        const old = slices[sliceAt];
        for (let i = 0; i < picture.length; i++) picture[i] += (slice[i] - old[i]) / WINDOW_MS;
        slices[sliceAt] = slice;
        sliceAt = (sliceAt + 1) % WINDOW_MS;
        simMsDone += 1;
      }
      let sum = 0;
      for (let i = 0; i < picture.length; i++) { if (picture[i] < 1e-7) picture[i] = 0; sum += picture[i]; }
      sim.board.ledAvgMa = sum; // the status line's current, over the same window
      busyMs = performance.now() - t;
      wallMsDone += wall;
    }
    const nowNs = sim.chip.nowNs();
    audio.pump(nowNs);
    drawBoard(!stopped && nowNs - sim.board.scanFrameAt < SCAN_FRESH_NS ? sim.board.scanFrame : picture);
    if (wallMsDone > 500) {
      $('perf').textContent = `${Math.round(100 * simMsDone / wallMsDone)}% of real time, CPU ${(busyMs / Math.max(1, wall) * 100).toFixed(0)}% busy`;
      simMsDone = wallMsDone = 0;
    }
    updateStatus();
    updateCell();
    reportPower();
    requestAnimationFrame(frame);
  }

  /* ------------------------------ inputs ----------------------------- */

  const KEYS = { ArrowUp: 'up', ArrowDown: 'down', ArrowLeft: 'left', ArrowRight: 'right', KeyX: 'a', KeyK: 'a', KeyZ: 'b', KeyJ: 'b' };
  window.addEventListener('keydown', (e) => {
    if (e.target.closest && e.target.closest('input, select, textarea')) return;
    audio.ensure();
    if (KEYS[e.code]) { sim.press(KEYS[e.code], true); e.preventDefault(); }
    else if (e.code === 'KeyU' && !e.repeat) { $('usb').checked = !$('usb').checked; sim.board.setUsb($('usb').checked); }
    else if (e.code === 'KeyC' && !e.repeat) { $('cell').checked = !$('cell').checked; sim.board.setCell($('cell').checked); }
  });
  window.addEventListener('keyup', (e) => { if (KEYS[e.code]) sim.press(KEYS[e.code], false); });
  window.addEventListener('blur', () => { for (const n of Object.keys(sim.board.buttons)) sim.press(n, false); });

  const pointers = new Map(); // pointerId -> button name
  function buttonAt(ev) {
    const r = canvas.getBoundingClientRect();
    const mmX = (ev.clientX - r.left) / r.width * (W + 2 * MARGIN) - MARGIN;
    const mmY = (ev.clientY - r.top) / r.height * (H + 2) - 1;
    let best = null, bestD = 4.2;
    for (const b of boardDef.buttons) {
      const d = Math.hypot(mmX - b.pos[0], mmY - b.pos[1]);
      if (d < bestD) { bestD = d; best = b.name; }
    }
    return best;
  }
  canvas.addEventListener('pointerdown', (e) => {
    audio.ensure();
    audio.ctx?.resume?.();
    const name = buttonAt(e);
    if (!name) return;
    canvas.setPointerCapture(e.pointerId);
    pointers.set(e.pointerId, name);
    sim.press(name, true);
    e.preventDefault();
  });
  const release = (e) => {
    const name = pointers.get(e.pointerId);
    if (!name) return;
    pointers.delete(e.pointerId);
    if (![...pointers.values()].includes(name)) sim.press(name, false);
  };
  canvas.addEventListener('pointerup', release);
  canvas.addEventListener('pointercancel', release);
  canvas.addEventListener('contextmenu', (e) => e.preventDefault());

  $('usb').addEventListener('change', (e) => sim.board.setUsb(e.target.checked));
  $('cell').addEventListener('change', (e) => sim.board.setCell(e.target.checked));
  $('cellv').addEventListener('input', (e) => {
    sliderAt = performance.now();
    sim.board.setCellVoltage(+e.target.value);
    $('cellvv').textContent = `${(+e.target.value).toFixed(2)} V`;
    cellChanged();
  });
  $('replace').addEventListener('click', () => {
    if (!sim.board.usb) { sim.chip.powerOff(); sim.board.capV = 0; } // the clip is empty for a moment
    sim.board.replaceCell();
    $('cell').checked = true;
    sim.board.setCell(true);
    sliderAt = -1e9;
    cellChanged();
    addLog('a new CR2032 in the clip', sim.chip.nowNs());
  });
  $('speed').addEventListener('change', (e) => { speed = +e.target.value; });
  $('sound').addEventListener('change', (e) => { soundOn = e.target.checked; if (soundOn) { audio.ensure(); audio.ctx?.resume?.(); } });
  $('debug').addEventListener('change', (e) => {
    debugEn = e.target.checked;
    sim.chip.config.debugEn = debugEn;
    sim.board.pinsChanged(sim.chip);
  });
  $('powercycle').addEventListener('click', () => {
    sim.chip.powerOff();
    sim.board.capV = 0;
  });
  $('erase').addEventListener('click', () => {
    store.del(STORE_KEY);
    sim.chip.flash.fill(0xff, 0x70000, 0x78000);
    addLog('DataFlash erased (saved scores, last game, kept progress)', sim.chip.nowNs());
  });

  async function loadFile(file) {
    const bytes = new Uint8Array(await file.arrayBuffer());
    try { makeSim(bytes, file.name); } catch (err) { addLog(`could not load ${file.name}: ${err.message}`, sim.chip.nowNs()); }
  }
  $('file').addEventListener('change', (e) => { if (e.target.files[0]) loadFile(e.target.files[0]); });
  window.addEventListener('dragover', (e) => { e.preventDefault(); document.body.classList.add('drop'); });
  window.addEventListener('dragleave', () => document.body.classList.remove('drop'));
  window.addEventListener('drop', (e) => {
    e.preventDefault();
    document.body.classList.remove('drop');
    if (e.dataTransfer.files[0]) loadFile(e.dataTransfer.files[0]);
  });
  $('defaultfw').addEventListener('click', () => makeSim(b64ToBytes(firmware), firmwareName));

  if (embed) Object.defineProperty(window, '__kcSim', { get: () => sim });  // for the page check
  $('esound').addEventListener('change', (e) => { $('sound').checked = e.target.checked; soundOn = e.target.checked; if (soundOn) { audio.ensure(); audio.ctx?.resume?.(); } });
  $('erestart').addEventListener('click', () => {
    if (lastGame) { runGame(lastGame); return; }
    makeSim(b64ToBytes(firmware), firmwareName);
    if (embed && parent !== window) parent.postMessage({ type: 'kc-sim-state', text: 'Run builds your game and plays it here' }, PARENT);
  });

  resize();
  window.addEventListener('resize', resize);
  makeSim(b64ToBytes(firmware), firmwareName);
  requestAnimationFrame(frame);
  /* ready: said once now, and again to the page's hello. The frame runs in a process of its own and its script may come
     from the cache before the page's has started listening: a "ready" said only once could be lost, and Run then waited
     for ever (web/site/check.mjs caught it on the served copy) */
  started = true;
  if (embed && parent !== window) parent.postMessage({ type: 'kc-sim-ready' }, PARENT);
}
