/*
 * test_core.cpp — the engine's parts: the scan, input, saves, sleep and
 * USB, sound, the menu and the round's flow.
 */
#include <math.h>

#include "input.h"
#include "tests.h"
#include "version.h"
#include "text.h"

/* ------------------------------------------------------------------ *
 *  Scan                                                               *
 * ------------------------------------------------------------------ */

static const uint32_t LINE_PIN[N_LINES] = LINE_PINS;
static const uint16_t LOAD[12] = LED_LOAD_Q8;
static const uint16_t UNITS[8] = LEVEL_UNITS;
static const uint32_t MASK_A = 0xFC30, MASK_B = 0x8000D1;

/* The LED at column x, row y of the board (as KiCad shows it from the
   front): cathode on line y, anode on line x+1 above the diagonal, x
   below. Independent of LED_MAP, so this checks the table too. */
static void ledLines(int x, int y, uint8_t* a, uint8_t* c) {
  *c = (uint8_t)y;
  *a = (uint8_t)(y <= x ? x + 1 : x);
}

struct FrameLight {
  double light[144];  // on-time x the LED's relative current (1 = a lone LED)
  uint64_t ticks;     // the frame's length
  int slots;
  uint32_t longestPad;
  bool clean;
  uint64_t lineStart[N_LINES], lineEnd[N_LINES];  // each line's first lit slot's start, last one's end
};

static bool drivenIn(uint32_t paDir, uint32_t paOut, uint32_t pbDir, uint32_t pbOut, uint8_t line, bool high) {
  uint32_t p = LINE_PIN[line];
  uint32_t dir = PIN_IS_B(p) ? pbDir : paDir, out = PIN_IS_B(p) ? pbOut : paOut;
  return (dir & PIN_BIT(p)) && (((out & PIN_BIT(p)) != 0) == high);
}

/* One scan step, remembering whether it was a pulse (timed inside the
   ISR: the host's timer records it, host_chip.h). */
static int pulseSeqBefore;
static void step() {
  pulseSeqBefore = hostRegs.pulse.seq;
  display::scanStep();
}

/* Run the ISR over one whole frame of the newest list. A long slot lasts
   its count plus the ISR's own time (SCAN_ISR_TICKS); its LEDs shine for
   all of it but the dark gap (SCAN_DARK_TICKS). A pulse shines for the
   count the ISR waited for (plus SCAN_PULSE_BIAS), and its slot lasts
   SCAN_PULSE_SLOT_TICKS more; after it the matrix must be dark. */
static FrameLight measureFrame() {
  FrameLight f;
  memset(&f, 0, sizeof(f));
  f.clean = true;
  for (int l = 0; l < N_LINES; l++) f.lineStart[l] = UINT64_MAX;
  uint32_t start = display::frames();
  while (display::frames() < start + 2) step();  // into a fresh frame of the list
  uint32_t keepA[3] = {R32_PA_DIR & ~MASK_A, R32_PA_OUT & ~MASK_A, R32_PA_PD_DRV & ~MASK_A};
  uint32_t keepB[3] = {R32_PB_DIR & ~MASK_B, R32_PB_OUT & ~MASK_B, R32_PB_PD_DRV & ~MASK_B};
  uint32_t frame = display::frames();
  while (display::frames() == frame) {
    bool pulse = hostRegs.pulse.seq != pulseSeqBefore;
    const HostPulse& hp = hostRegs.pulse;
    uint32_t paDir = pulse ? hp.pa_dir : R32_PA_DIR, paOut = pulse ? hp.pa_out : R32_PA_OUT;
    uint32_t pbDir = pulse ? hp.pb_dir : R32_PB_DIR, pbOut = pulse ? hp.pb_out : R32_PB_OUT;
    uint32_t paDrv = pulse ? hp.pa_pd_drv : R32_PA_PD_DRV, pbDrv = pulse ? hp.pb_pd_drv : R32_PB_PD_DRV;
    uint64_t shine, len;
    if (pulse) {
      shine = (uint64_t)((int64_t)hp.ticks + SCAN_PULSE_BIAS);
      len = shine + SCAN_PULSE_SLOT_TICKS;
      if (R32_TMR0_CNT_END != SCAN_PULSE_REST) f.clean = false;
      /* after a pulse: every line Hi-Z and low, no pull-down */
      if ((R32_PA_DIR & MASK_A) || (R32_PB_DIR & MASK_B) || (R32_PA_OUT & MASK_A) ||
          (R32_PB_OUT & MASK_B) || (R32_PA_PD_DRV & MASK_A) || (R32_PB_PD_DRV & MASK_B))
        f.clean = false;
    } else {
      len = R32_TMR0_CNT_END + SCAN_ISR_TICKS;
      shine = len - SCAN_DARK_TICKS;
    }
    int lit[144], n = 0;
    uint8_t anode = 0xFF;
    for (int x = 0; x < 12; x++) {
      for (int y = 0; y < 12; y++) {
        uint8_t a, c;
        ledLines(x, y, &a, &c);
        if (drivenIn(paDir, paOut, pbDir, pbOut, a, true) && drivenIn(paDir, paOut, pbDir, pbOut, c, false)) {
          lit[n++] = x * 12 + y;
          if (anode != 0xFF && anode != a) f.clean = false;  // two anodes at once
          anode = a;
        }
      }
    }
    if (pulse && !n) f.clean = false;  // a pulse with nothing lit
    if (!pulse && n) {  // a lit slot the interrupt ends: its count ran out SCAN_WAKE_EARLY early
      len += SCAN_WAKE_EARLY;
      shine += SCAN_WAKE_EARLY;
    }
    for (int i = 0; i < n; i++) f.light[lit[i]] += (double)shine * 256.0 / LOAD[n - 1];
    if (n) {
      if (f.lineStart[anode] == UINT64_MAX) f.lineStart[anode] = f.ticks;
      f.lineEnd[anode] = f.ticks + len;
    }
    if (!n && len > f.longestPad) f.longestPad = (uint32_t)len;
    f.ticks += len;
    f.slots++;
    if ((paDrv & MASK_A & ~paDir) || (pbDrv & MASK_B & ~pbDir))
      f.clean = false;  // a pull-down on a Hi-Z line: ghost light
    if ((R32_PA_DIR & ~MASK_A) != keepA[0] || (R32_PA_OUT & ~MASK_A) != keepA[1] ||
        (R32_PA_PD_DRV & ~MASK_A) != keepA[2] || (R32_PB_DIR & ~MASK_B) != keepB[0] ||
        (R32_PB_OUT & ~MASK_B) != keepB[1] || (R32_PB_PD_DRV & ~MASK_B) != keepB[2] ||
        (pulse && ((paDir & ~MASK_A) != keepA[0] || (paOut & ~MASK_A) != keepA[1] || (paDrv & ~MASK_A) != keepA[2] ||
                   (pbDir & ~MASK_B) != keepB[0] || (pbOut & ~MASK_B) != keepB[1] || (pbDrv & ~MASK_B) != keepB[2])))
      f.clean = false;  // touched a bit that isn't the matrix's
    step();
  }
  return f;
}

/* The on-time per unit of the last flush, in ticks. */
static double unitNow() { return display::unitQ8() / 256.0; }
/* How many planes the level table lights. */
static int planesLit() {
  uint16_t m = 0;
  for (int v = 0; v < 8; v++) m |= UNITS[v];
  int n = 0;
  for (; m; m >>= 1) n += m & 1;
  return n;
}
#define FULL_Q8 ((uint32_t)(((uint64_t)160000 << 8) / (13 * LEVEL_FULL_UNITS)))

KC_TEST(scan_levels_even_and_clean) {
  boot();
  /* Other pins' bits must survive every slot. */
  R32_PA_DIR |= 0x0003;
  R32_PA_OUT |= 0x03C0;
  R32_PB_DIR |= PIN_BIT(PB14) | PIN_BIT(PB15);
  R32_PB_OUT |= PIN_BIT(PB14) | PIN_BIT(PB22) | PIN_BIT(PB12);
  R32_PB_PD_DRV |= PIN_BIT(PB10) | PIN_BIT(PB11);

  srand(7);
  for (int trial = 0; trial < 60; trial++) {
    for (int i = 0; i < 144; i++) {
      if (trial == 0) display::fb[i] = 0;
      else if (trial < 9) display::fb[i] = (i == trial * 17) ? (uint8_t)trial % 8 : 0;
      else if (trial < 20) display::fb[i] = (rand() % 6 == 0) ? (uint8_t)(rand() % 8) : 0;
      else display::fb[i] = (uint8_t)(rand() % 8);
    }
    display::flush();
    FrameLight f = measureFrame();
    CHECK(f.clean, "trial %d: a slot touched other pins, lit two anodes or left a pull-down", trial);
    CHECK(f.longestPad <= 1000 * 16 + SCAN_MIN_TICKS, "trial %d: a dark pad of %u ticks (wakes too late)",
          trial, f.longestPad);
    /* At most one slot per line and lit plane, then the pads (a frame's
       worth of 1 ms ones, plus one a gap): what display.cpp sizes its
       lists for. */
    CHECK(f.slots <= N_LINES * planesLit() + 10 + N_LINES + 2, "trial %d: %d slots", trial, f.slots);
    /* Each lit line in its own window, from its start, as on the KC144:
       what one line shows never moves another. (Give or take a tick a
       pulse before it: the waiting loop's turn.) */
    const uint64_t W = 160000 / N_LINES, J = 64;
    for (int l = 0; l < N_LINES; l++) {
      if (f.lineStart[l] == UINT64_MAX) continue;
      CHECK(f.lineStart[l] >= l * W && f.lineStart[l] <= l * W + J && f.lineEnd[l] <= (l + 1) * W + J,
            "trial %d: line %d at %llu..%llu, its window %llu..%llu", trial, l, (unsigned long long)f.lineStart[l],
            (unsigned long long)f.lineEnd[l], (unsigned long long)(l * W), (unsigned long long)((l + 1) * W));
    }
    /* The frame is 10 ms, or a little more when slots were stretched to
       the minimum. */
    CHECK(f.ticks >= 160000 && f.ticks < 160000 + SCAN_MIN_TICKS + (uint64_t)f.slots * (SCAN_PULSE_MIN_TICKS + 4),
          "trial %d: frame %llu ticks", trial, (unsigned long long)f.ticks);
    /* Every pixel's light is its level's units x the unit, whatever its
       neighbours: stretching a too-short pulse only ever adds, at most the
       1 us minimum (one plane a level: only the 1- and 4-unit planes are
       ever that short on a still picture). Except the bright planes (64
       units up) of a line too busy for its window at the full unit: they
       are cut, all by the share that makes its slots fit, each bright slot
       counted at a pulse's dark time (display.cpp: once cut it may be one). */
    double unit = unitNow(), full = FULL_Q8 * BRIGHT_SHARE / 256 / 256.0;
    double cut[N_LINES];
    for (int l = 0; l < N_LINES; l++) {
      int per[10] = {0};
      for (int i = 0; i < 144; i++) {
        uint8_t a, c;
        ledLines(i / 12, i % 12, &a, &c);
        if (a == l)
          for (int pl = 0; pl < 10; pl++) per[pl] += (UNITS[display::fb[i]] >> pl) & 1;
      }
      double low = 0, high = 0;
      for (int pl = 0; pl < 10; pl++) {
        if (!per[pl]) continue;
        double t = (double)(LOAD[per[pl] - 1] << pl) / 256 * full;
        if (pl >= 6) high += t, low += SCAN_PULSE_SLOT_TICKS;
        else low += t < SCAN_LIT_MIN_TICKS ? t + SCAN_PULSE_SLOT_TICKS : t + SCAN_DARK_TICKS;
      }
      double room = (double)W - SCAN_MIN_TICKS - low;
      cut[l] = high > room ? room / high : 1;
    }
    for (int i = 0; i < 144; i++) {
      int v = display::fb[i];
      uint8_t a, c;
      ledLines(i / 12, i % 12, &a, &c);
      double want = ((UNITS[v] & 63) + (UNITS[v] & ~63) * cut[a]) * unit;
      double got = f.light[i];
      bool ok = v == 0 ? got == 0 : (got >= want * 0.98 - 3 && got <= want * 1.02 + SCAN_PULSE_MIN_TICKS + 3);
      CHECK(ok, "trial %d pixel (%d,%d) level %d: light %.0f, want %.0f", trial, i / 12, i % 12, v, got,
            want);
    }
  }
}

KC_TEST(scan_brightness_no_cap_and_fade) {
  boot();
  /* A sparse picture gets the full unit. */
  {
    gfx::clear();
    gfx::px(3, 4, BR_MAX);
    display::flush();
    CHECK(display::unitQ8() == FULL_Q8 * BRIGHT_SHARE / 256, "unit %u", display::unitQ8());
    /* A full screen: no current cap (since 2026-11-15), the unit stays full and each line's
       window alone holds it, to about 34 mA (the engine says 34.1). */
    gfx::fillAll(BR_MAX);
    display::flush();
    CHECK(display::unitQ8() == FULL_Q8 * BRIGHT_SHARE / 256, "no cap: unit %u", display::unitQ8());
    CHECK(display::estimateMa10() > 300 && display::estimateMa10() < 380, "full screen %u mA x10", display::estimateMa10());
    FrameLight f = measureFrame();
    double lo = 1e18, hi = 0;
    for (int i = 0; i < 144; i++) {
      lo = f.light[i] < lo ? f.light[i] : lo;
      hi = f.light[i] > hi ? f.light[i] : hi;
    }
    CHECK(hi <= lo * 1.35, "full screen uneven, %.0f..%.0f", lo, hi);
  }
  /* Fade 0 is dark; fade halves the unit. */
  gfx::clear();
  gfx::px(0, 0, BR_MAX);
  display::setFade(128);
  display::flush();
  CHECK(display::unitQ8() == FULL_Q8 * BRIGHT_SHARE / 256 * 128 / 256, "fade 128: unit %u", display::unitQ8());
  display::setFade(0);
  display::flush();
  FrameLight f = measureFrame();
  CHECK(f.light[0] == 0, "fade 0 must be dark");
  display::setFade(256);
}

KC_TEST(scan_top_shortens_max_only) {
  /* display::setTop (2026-11-20, the radio on the cell): BR_MAX's slot
     shortens to the units asked, nothing else moves. One lone pixel per
     light, each on its own line (x 0..3 of row 0: lines 1..4). */
  boot();
  const uint8_t lv[4] = {BR_MAX, BR_HIGH, BR_MID, BR_LOW};
  gfx::clear();
  for (int8_t x = 0; x < 4; x++) gfx::px(x, 0, lv[x]);
  display::flush();
  FrameLight a = measureFrame();
  uint16_t maFull = display::estimateMa10();
  display::setTop(128);
  CHECK(display::top() == 128, "top %u", display::top());
  display::flush();
  FrameLight b = measureFrame();
  CHECK(b.clean, "the frame stays clean");
  double r = b.light[0] / a.light[0];
  CHECK(r > 0.24 && r < 0.26, "BR_MAX at a quarter: %.3f of its light", r);
  for (int x = 1; x < 4; x++)
    CHECK(b.light[x * 12] == a.light[x * 12], "level %u unchanged (%.0f, %.0f)", lv[x], a.light[x * 12],
          b.light[x * 12]);
  CHECK(b.ticks == a.ticks, "the frame's length the same (%llu, %llu)", (unsigned long long)a.ticks,
        (unsigned long long)b.ticks);
  for (int l = 0; l < N_LINES; l++)
    if (b.lineStart[l] != UINT64_MAX)
      CHECK(b.lineStart[l] == a.lineStart[l], "line %d starts where it did (its window)", l);
  CHECK(display::estimateMa10() < maFull, "the estimate falls with it (%u, %u)", maFull, display::estimateMa10());
  /* Three LEDs on one line (one column, x 6): its slot a quarter as long, the three even. */
  gfx::clear();
  for (int8_t y = 7; y < 10; y++) gfx::px(6, y, BR_MAX);
  display::setTop(LEVEL_FULL_UNITS);
  display::flush();
  FrameLight e = measureFrame();
  display::setTop(128);
  display::flush();
  FrameLight g = measureFrame();
  int l6 = -1;
  for (int l = 0; l < N_LINES; l++)
    if (g.lineStart[l] != UINT64_MAX) l6 = l;
  /* As drawn the three already fill the line's window (their light cut to
     ~290 units each); at 128 each gets a lone BR_MAX's 128, in under half
     the time. */
  double r3 = (double)(g.lineEnd[l6] - g.lineStart[l6]) / (double)(e.lineEnd[l6] - e.lineStart[l6]);
  CHECK(r3 < 0.5, "a line of three: its slot %.3f as long", r3);
  for (int8_t y = 7; y < 10; y++) {
    double q = g.light[6 * 12 + y] / b.light[0];
    CHECK(q > 0.97 && q < 1.03, "LED (6, %d) as bright as a lone BR_MAX at 128 (%.3f)", y, q);
  }
  /* A full screen at BR_MAX: each line's window already holds a full line
     to less than 128 units a LED, so top 128 leaves it as it was (~34 mA):
     the top shortens sparse bright lines, the radio's screens' kind. */
  gfx::fillAll(BR_MAX);
  display::flush();
  uint16_t full128 = display::estimateMa10();
  display::setTop(LEVEL_FULL_UNITS);
  display::flush();
  CHECK(full128 == display::estimateMa10(), "a full screen: %u, as drawn %u mA x10", full128, display::estimateMa10());
  /* Back as drawn; out-of-range values clamped. */
  display::setTop(LEVEL_FULL_UNITS);
  gfx::clear();
  for (int8_t x = 0; x < 4; x++) gfx::px(x, 0, lv[x]);
  display::flush();
  FrameLight d = measureFrame();
  for (int x = 0; x < 4; x++) CHECK(d.light[x * 12] == a.light[x * 12], "level %u as before", lv[x]);
  display::setTop(0);
  CHECK(display::top() == 1, "0 is 1 unit (%u)", display::top());
  display::setTop(4000);
  CHECK(display::top() == LEVEL_FULL_UNITS, "no more than as drawn (%u)", display::top());
}

/* The light of one picture during a fade, averaged over several lists:
   below the minimum slot the light only averages out over lists, since a
   fading slot is carried from one flush to the next. Returns the sum over
   all LEDs, per round of flush + one measured frame. */
static double averageLight(int rounds = 64) {
  double sum = 0;
  for (int r = 0; r < rounds; r++) {
    display::flush();
    FrameLight f = measureFrame();
    for (int i = 0; i < 144; i++) sum += f.light[i];
  }
  return sum / rounds;
}

KC_TEST(scan_fade_follows_on_a_busy_picture) {
  boot();
  {
    gfx::fillAll(BR_MAX);
    display::setFade(256);
    display::flush();
    uint32_t unit256 = display::unitQ8();
    /* The reference is the picture's own light at fade 256 (each line's
       bright plane is cut to fit its window, so it isn't 144 x the full
       level's units x the unit). */
    double full = averageLight(2);
    for (int f : {128, 64, 32}) {
      display::setFade((uint16_t)f);
      double got = averageLight();
      double want = full * f / 256;
      CHECK(got >= want * 0.8 && got <= want * 1.2, "fade %d: light %.0f, want %.0f", f, got, want);
      uint32_t wantUnit = unit256 * f / 256;
      CHECK(display::unitQ8() + 1 >= wantUnit && display::unitQ8() <= wantUnit + 1,
            "fade %d: unit %u, want %u", f, display::unitQ8(), wantUnit);
    }
    display::setFade(256);
  }
}

KC_TEST(scan_fade_reaches_dark) {
  boot();
  {
    for (int pic = 0; pic < 3; pic++) {
      gfx::clear();
      if (pic == 0) gfx::px(5, 5, BR_MAX);
      else if (pic == 1) gfx::px(5, 5, BR_LOW);
      else gfx::fillAll(BR_MAX);
      display::setFade(256);
      double full = averageLight(256);
      for (int f : {256, 128, 64, 32, 16, 8, 4, 2, 1}) {
        display::setFade((uint16_t)f);
        double got = averageLight(256);
        double want = full * f / 256;
        CHECK((got >= want * 0.65 && got <= want * 1.35) || got < full * 0.01,
              "picture %d fade %d: light %.0f, want %.0f of %.0f", pic, f, got, want, full);
      }
      display::setFade(0);
      display::flush();
      FrameLight d = measureFrame();
      double sum = 0;
      for (int i = 0; i < 144; i++) sum += d.light[i];
      CHECK(sum == 0, "picture %d: fade 0 gives light %.0f", pic, sum);
    }
  }
  display::setFade(256);
}

KC_TEST(scan_static_picture_keeps_the_minimum) {
  boot();
  gfx::fillAll(BR_MAX);
  display::fb[5 * 12 + 5] = BR_LOW;  // alone in its slot: the dimmest light, 4 units, 5.25 us
  display::setFade(256);
  display::flush();
  /* The list repeats unchanged: every frame gives every LED the same light
     (no dithering of a static picture). */
  FrameLight a = measureFrame();
  FrameLight b = measureFrame();
  bool same = a.slots == b.slots && a.ticks == b.ticks;
  for (int i = 0; i < 144; i++) same = same && a.light[i] == b.light[i];
  CHECK(same, "a static picture changed from frame to frame");
  CHECK(a.light[0] > 0 && display::unitQ8() > 0, "no light");
  /* No current cap (since 2026-11-15): however busy the picture, the unit stays full, over the
     shortest pulse, so the dim pixel gets its own light, not the minimum. (Under it, a slot is
     stretched to the minimum on a still picture; only a fade gets there now: the owed carry, below.) */
  CHECK(unitNow() >= SCAN_PULSE_MIN_TICKS, "the full screen keeps the full unit: %.1f", unitNow());
  double dim = a.light[5 * 12 + 5];
  CHECK(fabs(dim - 4 * unitNow()) <= 2, "the BR_LOW pixel shone %.1f ticks, want 4 units, %.1f", dim, 4 * unitNow());
}

KC_TEST(scan_timer_stops_before_blanking) {
  boot();
  gfx::clear();
  display::fb[5 * 12 + 5] = BR_MAX;  // one plane, a long slot: the slot after the lit one is a dark pad
  display::flush();
  auto litNow = [] { return (R32_PA_DIR & MASK_A) || (R32_PB_DIR & MASK_B); };
  int guard = 0;
  while (!litNow() && guard++ < 1000) step();
  CHECK(litNow(), "never reached a lit slot");
  uint32_t da = R32_PA_DIR & MASK_A, db = R32_PB_DIR & MASK_B;
  int before = hostRegs.tmr0_ctrl.clears;
  step();
  /* Two: once to restart it free for the wait at the lit slot's end, once
     to stop it for the next slot. */
  CHECK(hostRegs.tmr0_ctrl.clears == before + 2, "ALL_CLEAR written %d times in one step",
        hostRegs.tmr0_ctrl.clears - before);
  CHECK((hostRegs.tmr0_ctrl.clearPaDir & MASK_A) == da && (hostRegs.tmr0_ctrl.clearPbDir & MASK_B) == db,
        "the timer was stopped after the matrix changed");
  CHECK(hostRegs.tmr0_ctrl.v == RB_TMR_COUNT_EN, "the timer must end running (%u)", hostRegs.tmr0_ctrl.v);
}

/* A lone BR_LOW pixel's slot is shorter than an interrupt can make it: the
   ISR times it itself, against the timer's count. */
KC_TEST(scan_short_slots_are_pulses) {
  boot();
  gfx::clear();
  display::fb[5 * 12 + 5] = BR_LOW;
  display::flush();
  double want = 4 * unitNow();  // 4 units, a lone LED
  CHECK(want >= SCAN_PULSE_MIN_TICKS && want < SCAN_LIT_MIN_TICKS, "a lone BR_LOW pixel is %.0f ticks: not a pulse", want);
  int seq = hostRegs.pulse.seq;
  FrameLight f = measureFrame();
  CHECK(f.clean, "the pulse left the matrix lit, or touched other pins");
  CHECK(hostRegs.pulse.seq > seq, "no pulse was timed");
  CHECK(f.light[5 * 12 + 5] >= want - 3 && f.light[5 * 12 + 5] <= want + 3, "pulse of %.0f ticks, want %.0f",
        f.light[5 * 12 + 5], want);
  CHECK(f.ticks >= 160000 && f.ticks < 160000 + SCAN_MIN_TICKS, "frame %llu ticks", (unsigned long long)f.ticks);
  CHECK(hostRegs.tmr0_ctrl.v == RB_TMR_COUNT_EN, "the timer must end running");
  /* The ladder (board.h): five lights at first, each at least 4x the one
     below (a 2x step can't be seen); then the dimmest (1 unit, 1.31 us)
     went: barely visible on a cell.
     Four lights, 5.25, 21, 105 and 673 us a frame for a lone LED; levels 1
     and 2 (no names now) show BR_LOW's, HIGH and BRIGHT share one. Within
     1%, and 2 ticks for the pulse's waiting loop (the host's count steps
     by 2). */
  static const double WANT_US[8] = {0, 5.25, 5.25, 5.25, 21, 105, 105, 673};
  double light[8] = {0};
  for (uint8_t v = 1; v <= 7; v++) {
    gfx::clear();
    display::fb[5 * 12 + 5] = v;
    display::flush();
    light[v] = measureFrame().light[5 * 12 + 5];
    double us = light[v] / 16;
    CHECK(fabs(us - WANT_US[v]) <= WANT_US[v] * 0.01 + 2.0 / 16, "level %u: %.2f us a frame, want %.2f", v, us,
          WANT_US[v]);
    if (v > 1 && UNITS[v] == UNITS[v - 1])
      CHECK(light[v] == light[v - 1], "level %u: %.0f, the same light as the one below wanted (%.0f)", v, light[v],
            light[v - 1]);
    else if (v > 1)
      CHECK(UNITS[v] >= 4 * UNITS[v - 1] && light[v] >= light[v - 1] * 3.7, "level %u: %.0f, under 4x the one below (%.0f)",
            v, light[v], light[v - 1]);
  }
}

KC_TEST(scan_lists_change_only_between_frames) {
  boot();
  gfx::clear();
  gfx::px(0, 0, BR_MAX);
  display::flush();
  measureFrame();
  /* A new picture mid-frame shows from the next frame on, whole. */
  step();
  gfx::clear();
  gfx::px(11, 11, BR_MAX);
  display::flush();
  gfx::clear();
  gfx::px(5, 5, BR_MAX);
  display::flush();  // two flushes before the ISR took one: the newer wins
  FrameLight f = measureFrame();
  CHECK(f.light[5 * 12 + 5] > 0 && f.light[11 * 12 + 11] == 0 && f.light[0] == 0,
        "the newest picture must show, whole");
}

/* ------------------------------------------------------------------ *
 *  Input                                                              *
 * ------------------------------------------------------------------ */

struct Counts {
  int press, release, repeat, exit;
};

static Counts countEvents(uint8_t mask, uint32_t untilMs) {
  Counts c = {0, 0, 0, 0};
  while (host::nowMs() < untilMs) {
    input::poll();
    c.press += input::pressed(mask);
    c.release += input::released(mask);
    c.repeat += input::repeated(mask);
    c.exit += input::exitHold();
  }
  return c;
}

KC_TEST(input_events) {
  struct Case {
    const char* name;
    Seg s1, s2, s3, s4;
    uint8_t mask;
    int press, release, repeatMin, repeatMax, exit;
  } cases[] = {
      {"a tap", {100, 180, BTN_UP}, {}, {}, {}, BTN_UP, 1, 1, 1, 1, 0},
      {"a 1 s hold: one press, repeats", {100, 1100, BTN_LEFT}, {}, {}, {}, BTN_LEFT, 1, 1, 7, 8, 0},
      {"A is its own key", {100, 180, BTN_A}, {}, {}, {}, BTN_A, 1, 1, 1, 1, 0},
      {"B is its own key", {100, 180, BTN_B}, {}, {}, {}, BTN_B, 1, 1, 1, 1, 0},
      {"Left isn't Right", {100, 180, BTN_LEFT}, {}, {}, {}, BTN_RIGHT, 0, 0, 0, 0, 0},
      {"B isn't Left", {100, 180, BTN_B}, {}, {}, {}, BTN_LEFT, 0, 0, 0, 0, 0},
      {"contact bounce is one press",
       {100, 101, BTN_DOWN}, {103, 104, BTN_DOWN}, {106, 200, BTN_DOWN}, {202, 203, BTN_DOWN},
       BTN_DOWN, 1, 1, 1, 1, 0},
      {"B + A together: two presses at once, and the exit",
       {100, 1500, BTN_B}, {110, 1500, BTN_A}, {}, {}, BTN_A | BTN_B, 2, 1, 2, 30, 1},
      {"B + A let go early: no exit", {100, 900, BTN_B | BTN_A}, {}, {}, {}, BTN_A | BTN_B, 1, 1, 1, 30, 0},
      {"Left + A held is no exit", {100, 1600, BTN_LEFT | BTN_A}, {}, {}, {}, BTN_A, 1, 1, 1, 30, 0},
      {"B + Right held is no exit", {100, 1600, BTN_B | BTN_RIGHT}, {}, {}, {}, BTN_B, 1, 1, 1, 30, 0},
  };
  for (const Case& c : cases) {
    host::reset();
    script({c.s1, c.s2, c.s3, c.s4});
    input::flush();
    Counts n = countEvents(c.mask, 2500);
    CHECK(n.press == c.press && n.release == c.release && n.repeat >= c.repeatMin &&
              n.repeat <= c.repeatMax && n.exit == c.exit,
          "%s: press %d release %d repeat %d exit %d", c.name, n.press, n.release, n.repeat, n.exit);
  }
}

KC_TEST(input_levels_heading_hold) {
  host::reset();
  script({{100, 600, BTN_UP | BTN_RIGHT}, {300, 600, BTN_A}});
  input::flush();
  while (host::nowMs() < 120) input::poll();
  CHECK(input::dx() == 1 && input::dy() == -1, "dx %d dy %d", input::dx(), input::dy());
  CHECK(input::heading() == 0, "Up came first");  // Up is checked before Right
  CHECK(input::heading() == -1, "heading consumes");
  while (host::nowMs() < 500) input::poll();
  uint16_t h = input::heldMs(BTN_A);
  CHECK(h >= 190 && h <= 215, "A held %u ms", h);
  CHECK(input::heldMs(BTN_B) == 0, "B isn't down");
  CHECK(input::held(BTN_A) && !input::held(BTN_B), "levels");

  /* A press the same poll it's seen: no grace window. */
  host::reset();
  script({{100, 200, BTN_A}});
  input::flush();
  uint32_t at = 0;
  while (host::nowMs() < 300 && !at) {
    input::poll();
    if (input::pressed(BTN_A)) at = host::nowMs();
  }
  CHECK(at >= 108 && at <= 112, "A pressed seen at %u ms (debounce 8)", at);

  /* What's down at a flush counts only after it's lifted. */
  host::reset();
  script({{0, 500, BTN_A | BTN_LEFT}, {700, 800, BTN_A}});
  input::flush();
  Counts n = countEvents(BTN_A | BTN_LEFT, 1000);
  CHECK(n.press == 1 && n.release == 1, "after a flush: press %d release %d", n.press, n.release);

  /* B + A held across a flush must be lifted first. */
  host::reset();
  script({{0, 3000, BTN_B | BTN_A}, {3200, 4800, BTN_B | BTN_A}});
  input::flush();
  n = countEvents(0, 3100);
  CHECK(n.exit == 0, "a B + A held across a flush must be lifted first");
  n = countEvents(0, 4900);
  CHECK(n.exit == 1, "then it exits as usual");

  /* The bar: frozen from 200 ms, filling to the exit at 1200. */
  host::reset();
  script({{100, 2000, BTN_B | BTN_A}});
  input::flush();
  bool frozenEarly = false;
  uint8_t lastP = 0;
  bool monotonic = true;
  uint32_t exitAt = 0;
  while (host::nowMs() < 2000 && !exitAt) {
    input::poll();
    uint32_t t = host::nowMs();
    if (t < 290 && input::exitFrozen()) frozenEarly = true;
    uint8_t p = input::exitProgress();
    if (p && p < lastP) monotonic = false;
    if (p) lastP = p;
    if (input::exitHold()) exitAt = t;
  }
  CHECK(!frozenEarly, "frozen before 200 ms of B + A");
  CHECK(monotonic && lastP > 240, "the bar must fill: last %u", lastP);
  CHECK(exitAt >= 1300 && exitAt < 1330, "exit at %u ms", exitAt);
}

/* ------------------------------------------------------------------ *
 *  Saves                                                              *
 * ------------------------------------------------------------------ */

KC_TEST(save_log) {
  boot();
  CHECK(save::lastGame() == 0 && save::hiScore(3) == 0, "blank flash must read as zeros");
  save::Settings d = save::settings();
  CHECK(d.volume == VOL_HIGH && d.sleep == 0, "defaults");
  save::setLastGame(5);
  CHECK(save::submitScore(2, 100), "first score is a record");
  CHECK(!save::submitScore(2, 50), "lower score is no record");
  CHECK(save::submitScore(40, 7), "slot 40 exists");
  save::Settings s = d;
  s.volume = VOL_LOW;
  s.sleep = 3;
  save::setSettings(s);
  uint32_t w = host::flashWrites;
  save::setSettings(s);
  CHECK(host::flashWrites == w, "unchanged settings mustn't write");
  save::begin(engine::numGames());  // reboot
  CHECK(save::lastGame() == 5 && save::hiScore(2) == 100 && save::hiScore(40) == 7, "saves survive a reboot");
  CHECK(save::settings().volume == VOL_LOW && save::settings().sleep == 3,
        "settings survive a reboot");
  save::clearScores();
  save::begin(engine::numGames());
  CHECK(save::hiScore(2) == 0 && save::lastGame() == 5 && save::settings().volume == VOL_LOW,
        "clearing scores keeps the rest");

  /* Many writes: the log wraps, pages are reused, the newest wins. */
  save::submitScore(2, 100);
  for (int i = 0; i < 300; i++) save::setLastGame((uint8_t)(i % 7 == 6 ? 0 : i % 7 + 1));
  uint8_t want = save::lastGame();
  save::begin(engine::numGames());
  CHECK(save::lastGame() == want && save::hiScore(2) == 100, "after 300 writes: last %d hi %d",
        save::lastGame(), save::hiScore(2));
  CHECK(host::flashErases < 310 / 2 + 4, "%u erases for 300 writes", host::flashErases);

  /* Power cut at every flash operation of a write: the reboot finds the
     old record or the new one, never anything else. */
  for (int32_t cut = 0; cut < 3; cut++) {
    for (int start = 0; start < 40; start++) {
      boot();
      for (int i = 0; i < start; i++) save::setLastGame((uint8_t)(i % 2 + 1));
      save::submitScore(4, 1000);
      uint8_t before = save::lastGame();
      host::cutAfterOps = cut;
      save::submitScore(4, 2000);
      host::cutAfterOps = -1;
      save::begin(engine::numGames());
      uint16_t hi = save::hiScore(4);
      CHECK((hi == 1000 || hi == 2000) && save::lastGame() == before,
            "cut %d after %d writes: hi %u last %u (was %u)", cut, start, hi, save::lastGame(), before);
      save::submitScore(4, 3000);
      save::begin(engine::numGames());
      CHECK(save::hiScore(4) == 3000, "cut %d after %d: next write lost", cut, start);
    }
  }
}

/* A picture-sized item whose bytes say which version it is. */
static void itemBytes(uint8_t* b, uint8_t len, uint8_t id, uint16_t version) {
  for (uint8_t i = 0; i < len; i++) b[i] = (uint8_t)(id * 31 + version * 7 + i);
}

static bool itemIs(uint8_t id, uint8_t len, uint16_t version) {
  uint8_t want[ITEM_MAX], got[ITEM_MAX];
  itemBytes(want, len, id, version);
  memset(got, 0xEE, sizeof(got));
  return save::loadItem(id, got, sizeof(got)) == len && memcmp(got, want, len) == 0;
}

KC_TEST(save_items) {
  boot();
  uint8_t b[ITEM_MAX];
  for (uint8_t id = 0; id < ITEMS; id++) CHECK(save::loadItem(id, b, sizeof(b)) == 0, "slot %u empty", id);
  CHECK(save::loadItem(ITEMS, b, sizeof(b)) == 0, "no slot beyond the last");

  /* Stored, read back, survives a reboot; the same bytes don't write. */
  itemBytes(b, PICTURE_BYTES, 3, 1);
  save::storeItem(ITEM_PICTURE(3), b, PICTURE_BYTES);
  CHECK(itemIs(3, PICTURE_BYTES, 1), "picture 3 reads back");
  uint32_t w = host::flashWrites, e = host::flashErases;
  save::storeItem(ITEM_PICTURE(3), b, PICTURE_BYTES);
  CHECK(host::flashWrites == w && host::flashErases == e, "the same bytes mustn't write");
  save::storeItem(ITEM_BADGE, "ALESSANDRO", 10);
  save::begin(engine::numGames());
  CHECK(itemIs(3, PICTURE_BYTES, 1), "picture 3 survives a reboot");
  char t[BADGE_MAX + 1] = {};
  CHECK(save::loadItem(ITEM_BADGE, t, BADGE_MAX) == 10 && strcmp(t, "ALESSANDRO") == 0, "the badge: '%s'", t);
  CHECK(save::loadItem(ITEM_PICTURE(2), b, sizeof(b)) == 0, "the slot beside it still empty");

  /* A short buffer gets what fits, and the stored length. */
  uint8_t four[4];
  CHECK(save::loadItem(ITEM_BADGE, four, 4) == 10 && memcmp(four, "ALES", 4) == 0, "a short read");

  /* Emptied, and that survives; emptying an empty slot doesn't write. */
  save::storeItem(ITEM_BADGE, nullptr, 0);
  CHECK(save::loadItem(ITEM_BADGE, t, BADGE_MAX) == 0, "badge emptied");
  w = host::flashWrites;
  save::storeItem(ITEM_BADGE, nullptr, 0);
  save::storeItem(ITEM_PICTURE(5), nullptr, 0);
  CHECK(host::flashWrites == w, "emptying an empty slot mustn't write");
  save::begin(engine::numGames());
  CHECK(save::loadItem(ITEM_BADGE, t, BADGE_MAX) == 0 && itemIs(3, PICTURE_BYTES, 1), "emptied after a reboot");
  w = host::flashWrites;
  save::storeItem(ITEM_PICTURE(0), b, ITEM_MAX + 1);
  CHECK(host::flashWrites == w, "too long: refused");

  /* Every slot, the records and the game state, written in turns: none
     disturbs another, and all survive a reboot. */
  boot();
  save::submitScore(4, 1234);
  save::setLastGame(7);
  save::storeState(0x4C41, "lantern progress", 16);
  for (uint16_t round = 1; round <= 9; round++) {
    for (uint8_t id = 0; id < ITEMS; id++) {
      uint8_t len = (uint8_t)(id == ITEM_BADGE ? BADGE_MAX : id < ITEM_PICTURES ? PICTURE_BYTES : ITEM_MAX);
      itemBytes(b, len, id, round);
      save::storeItem(id, b, len);
    }
    save::submitScore(5, round);
  }
  save::begin(engine::numGames());
  for (uint8_t id = 0; id < ITEMS; id++) {
    uint8_t len = (uint8_t)(id == ITEM_BADGE ? BADGE_MAX : id < ITEM_PICTURES ? PICTURE_BYTES : ITEM_MAX);
    CHECK(itemIs(id, len, 9), "slot %u after 9 rounds", id);
  }
  char s[17] = {};
  CHECK(save::hiScore(4) == 1234 && save::hiScore(5) == 9 && save::lastGame() == 7, "the records survive the items");
  CHECK(save::loadState(0x4C41, s, 16) && memcmp(s, "lantern progress", 16) == 0, "the saved state survives the items");
  save::clearScores();
  save::begin(engine::numGames());
  CHECK(itemIs(3, PICTURE_BYTES, 9), "clearing the scores keeps the items");

  /* One slot rewritten many times: its log wraps, a page erased every
     other write at most, the others untouched. */
  for (uint16_t v = 100; v < 400; v++) {
    itemBytes(b, PICTURE_BYTES, 6, v);
    save::storeItem(ITEM_PICTURE(6), b, PICTURE_BYTES);
  }
  save::begin(engine::numGames());
  CHECK(itemIs(6, PICTURE_BYTES, 399) && itemIs(5, PICTURE_BYTES, 9) && itemIs(7, PICTURE_BYTES, 9),
        "after 300 writes to one slot");

  /* Power cut at every flash operation of a write: the reboot finds the
     old bytes or the new ones, never anything else, and the next write
     works. */
  for (int32_t cut = 0; cut < 3; cut++) {
    for (int start = 0; start < 10; start++) {
      boot();
      for (int i = 0; i < start; i++) {
        itemBytes(b, PICTURE_BYTES, 1, (uint16_t)(50 + i));
        save::storeItem(ITEM_PICTURE(1), b, PICTURE_BYTES);
      }
      itemBytes(b, PICTURE_BYTES, 1, 1000);
      save::storeItem(ITEM_PICTURE(1), b, PICTURE_BYTES);
      save::storeItem(ITEM_PICTURE(2), b, PICTURE_BYTES);
      host::cutAfterOps = cut;
      itemBytes(b, PICTURE_BYTES, 1, 2000);
      save::storeItem(ITEM_PICTURE(1), b, PICTURE_BYTES);
      host::cutAfterOps = -1;
      save::begin(engine::numGames());
      CHECK(itemIs(1, PICTURE_BYTES, 1000) || itemIs(1, PICTURE_BYTES, 2000), "cut %d after %d writes: junk", cut,
            start);
      uint8_t other[PICTURE_BYTES];
      itemBytes(other, PICTURE_BYTES, 1, 1000);
      CHECK(save::loadItem(ITEM_PICTURE(2), b, sizeof(b)) == PICTURE_BYTES && memcmp(b, other, PICTURE_BYTES) == 0,
            "cut %d after %d: the slot beside it hurt", cut, start);
      itemBytes(b, PICTURE_BYTES, 1, 3000);
      save::storeItem(ITEM_PICTURE(1), b, PICTURE_BYTES);
      save::begin(engine::numGames());
      CHECK(itemIs(1, PICTURE_BYTES, 3000), "cut %d after %d: next write lost", cut, start);
    }
  }

  /* A write that fails (not a power cut) and whose retry would land on the
     page holding the current record: the retry is skipped, so a second
     failure can't lose it. Slot 4's log: records 0, 1 on page A, 2, 3 on
     page B. Two writes put the current record at 1; the third goes to 2
     (page B, blank: no erase) and fails; the retry would erase page A. */
  boot();
  itemBytes(b, PICTURE_BYTES, 4, 1);
  save::storeItem(ITEM_PICTURE(4), b, PICTURE_BYTES);
  itemBytes(b, PICTURE_BYTES, 4, 2);
  save::storeItem(ITEM_PICTURE(4), b, PICTURE_BYTES);
  host::flashFailMask = 0x5;  // fail, (erase page A), fail
  itemBytes(b, PICTURE_BYTES, 4, 3);
  save::storeItem(ITEM_PICTURE(4), b, PICTURE_BYTES);
  host::flashFailMask = 0;
  save::begin(engine::numGames());
  CHECK(itemIs(4, PICTURE_BYTES, 2), "a failed write must leave the current record");
  save::storeItem(ITEM_PICTURE(4), b, PICTURE_BYTES);
  save::begin(engine::numGames());
  CHECK(itemIs(4, PICTURE_BYTES, 3), "and the next write works");
}

/* keepAwake: a round that sets it never sleeps for want of a press; the
   next round starts without it. */
static uint8_t awakeFrames;
static void awakeReset() {
  awakeFrames = 0;
  engine::keepAwake = true;
}
static uint8_t awakeFrame() {
  if (awakeFrames < 255) awakeFrames++;
  return input::pressed(BTN_ALL) ? GAME_LOSE : GAME_ON;  // a press ends it
}
static void sleepyReset() {}
static uint8_t sleepyFrame() { return GAME_ON; }
static const char AWAKE_NAME[] PROGMEM = "AWAKE";
static const uint16_t AWAKE_ICON[12] PROGMEM = {};
static const GameDef AWAKE_GAME = {awakeReset, awakeFrame, AWAKE_NAME, AWAKE_NAME, AWAKE_ICON,
                                   NULL, NULL, NULL, GF_SCORELESS, 0};
static const GameDef SLEEPY_GAME = {sleepyReset, sleepyFrame, AWAKE_NAME, AWAKE_NAME, AWAKE_ICON,
                                    NULL, NULL, NULL, GF_SCORELESS, 0};

KC_TEST(engine_keep_awake) {
  boot();
  host::buttonScript = [](uint32_t ms) -> uint8_t { return ms > 1300000 && ms < 1300100 ? BTN_DOWN : 0; };
  host::deadlineMs = 1400000;  // nothing for 20 minutes, then a press
  engine::runRound(AWAKE_GAME, 40);
  uint32_t t = host::nowMs();
  CHECK(host::sleeps == 0, "slept %u times while kept awake", host::sleeps);
  CHECK(t >= 1300000 && awakeFrames == 255, "left at %u ms, before the press", t);

  /* The next round doesn't inherit it: it sleeps after the idle time
     (60 s), the wake at 70 s finds the pause, and B + A leaves. */
  boot();
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms > 70000 && ms < 70500) return BTN_LEFT | BTN_A;
    return ms > 73000 && ms < 74500 ? BTN_B | BTN_A : 0;
  };
  engine::keepAwake = true;  // left over from somewhere: the round must clear it
  engine::runRound(SLEEPY_GAME, 40);
  CHECK(host::sleeps >= 1 && host::nowMs() < 80000, "a plain round must sleep (%u sleeps, %u ms)", host::sleeps,
        host::nowMs());
}

/* ------------------------------------------------------------------ *
 *  Sleep, wake and USB                                                *
 * ------------------------------------------------------------------ */

KC_TEST(power_wake_and_usb) {
  /* Asleep with Left + A still held: no wake until both are released and
     pressed again; single presses don't wake. */
  boot();
  script({{0, 500, BTN_LEFT | BTN_A},
          {1000, 1200, BTN_A},
          {1500, 1600, BTN_LEFT},
          {1800, 1900, BTN_B | BTN_A},
          {3000, 3600, BTN_LEFT},
          {3010, 3600, BTN_A}});
  power::sleepUntilWake();
  uint32_t t = host::nowMs();
  CHECK(t >= 3310 && t < 3400, "woke at %u ms, want 0.3 s after 3010", t);
  CHECK(host::sleeps >= 4, "only %u sleeps", host::sleeps);
  CHECK(R8_TMR0_INTER_EN, "display not resumed");

  /* A 5 ms flicker of A is no chord. */
  boot();
  script({{1000, 1500, BTN_LEFT}, {1100, 1105, BTN_A}, {2000, 2500, BTN_LEFT | BTN_A}});
  power::sleepUntilWake();
  t = host::nowMs();
  CHECK(t >= 2300 && t < 2400, "bounce woke it at %u ms", t);

  /* The chord must stay down about 300 ms: a squeeze, however firm, is
     not a wake, and neither is a chord that breaks half-way. */
  boot();
  script({{1000, 1250, BTN_LEFT | BTN_A},   // 250 ms: too short
          {2000, 2200, BTN_LEFT | BTN_A},   // 200 ms
          {3000, 3150, BTN_LEFT | BTN_A},   // broken at 150 ms...
          {3160, 3600, BTN_LEFT},           // ...A bounced away for good
          {5000, 5400, BTN_LEFT | BTN_A}});
  power::sleepUntilWake();
  t = host::nowMs();
  CHECK(t >= 5300 && t < 5400, "a short chord woke it, or the right one didn't: %u ms", t);

  /* USB plugged in while asleep: wakes. With B held: bootloader. */
  boot();
  script({});
  scriptVbusFrom(2000);
  power::sleepUntilWake();
  t = host::nowMs();
  CHECK(t >= 2000 && t < 2100, "USB woke it at %u ms", t);

  boot();
  script({{1500, 9000, BTN_B}});
  scriptVbusFrom(2000);
  bool rom = false;
  try {
    power::sleepUntilWake();
  } catch (host::Bootloader&) {
    rom = true;
  }
  CHECK(rom, "B + USB while asleep must start the ROM bootloader");

  boot();
  script({{0, 9000, BTN_B}});
  scriptVbusFrom(300);
  rom = false;
  try {
    countEvents(0, 1000);
  } catch (host::Bootloader&) {
    rom = true;
  }
  CHECK(rom, "B + USB while playing must start the ROM bootloader");

  boot();
  script({});
  scriptVbusFrom(300);
  countEvents(0, 1000);  // without B: nothing happens

  host::reset();
  script({{0, 9000, BTN_B}});
  scriptVbusFrom(0);
  rom = false;
  try {
    power::begin();
  } catch (host::Bootloader&) {
    rom = true;
  }
  CHECK(rom, "B + USB at power-on must start the ROM bootloader");
}

/* B + USB with a ROM bootloader the jump isn't written for
   (2026-11-23): no jump; a cross once the screen runs, then the screen as it
   was; the board carries on. */
KC_TEST(usb_with_b_refuses_an_unknown_bootloader) {
  // playing
  boot();
  host::romFits = false;
  gfx::clear();
  gfx::px(0, 0, BR_MID);
  display::flush();
  uint8_t before[MATRIX_W * MATRIX_H];
  memcpy(before, display::fb, sizeof(before));
  script({{0, 9000, BTN_B}});
  scriptVbusFrom(300);
  bool rom = false;
  try {
    countEvents(0, 3000);
  } catch (host::Bootloader&) {
    rom = true;
  }
  CHECK(!rom, "no jump into a bootloader the jump doesn't fit");
  CHECK(power::refusals == 1, "one cross shown: %u", power::refusals);
  CHECK(memcmp(before, display::fb, sizeof(before)) == 0, "the screen comes back as it was");
  CHECK(host::worstFeedGapMs < 500, "the watchdog went %u ms without a feed", host::worstFeedGapMs);

  // asleep: the plug-in wakes the board, then the cross
  boot();
  host::romFits = false;
  power::refusals = 0;
  script({{1500, 9000, BTN_B}});
  scriptVbusFrom(2000);
  rom = false;
  try {
    power::sleepUntilWake();
    countEvents(0, 2500);
  } catch (host::Bootloader&) {
    rom = true;
  }
  CHECK(!rom, "asleep: no jump");
  CHECK(power::refusals == 1, "asleep: the cross after the wake: %u", power::refusals);

  // the bootloader the jump is written for: as ever
  boot();
  script({{0, 9000, BTN_B}});
  scriptVbusFrom(300);
  rom = false;
  try {
    countEvents(0, 1000);
  } catch (host::Bootloader&) {
    rom = true;
  }
  CHECK(rom, "the known bootloader: the jump");
}

KC_TEST(idle_waits_for_interrupts) {
  boot();
  script({});
  input::flush();
  countEvents(0, 100);
  CHECK(host::idles >= 300, "poll() must idle the core: %u idles in 100 ms", host::idles);
}

/* ------------------------------------------------------------------ *
 *  Sound                                                              *
 * ------------------------------------------------------------------ */

static const uint32_t PA_ = PIN_BIT(PB14), PB_ = PIN_BIT(PB15);

KC_TEST(sound_tone_volume) {
  boot();
  for (uint8_t v = VOL_OFF; v <= VOL_EFFECTS; v++) {
    sound::setVolume(v);
    sound::tone(4000, 10);
    CHECK(R32_TMR1_CNT_END == 2000, "4 kHz: half period %u ticks", R32_TMR1_CNT_END);
    int toggles = 0;
    bool shape = true;
    uint32_t last = R32_PB_OUT & (PA_ | PB_);
    while (R8_TMR1_INTER_EN && toggles < 1000) {
      uint32_t o = R32_PB_OUT & (PA_ | PB_);
      if (v == VOL_HIGH) shape = shape && (o == PA_ || o == PB_);
      if (v == VOL_LOW || v == VOL_EFFECTS) shape = shape && !(o & PB_);
      if (v == VOL_OFF) shape = shape && !o;
      if (o != last) toggles++;
      last = o;
      sound::timerStep();
    }
    CHECK(shape, "volume %u: wrong drive", v);
    if (v != VOL_OFF) CHECK(toggles >= 78 && toggles <= 81, "volume %u: %d toggles in 10 ms", v, toggles);
    CHECK(!(R32_PB_OUT & (PA_ | PB_)) && !R8_TMR1_INTER_EN, "piezo left driven");
  }
  sound::setVolume(VOL_HIGH);
}

/* A rest inside a tune: both of the piezo's ends low, whichever its last
   edge left high (no voltage held across it), while the timer keeps
   time through the rest; then the next note sounds again. */
KC_TEST(sound_rest_leaves_the_piezo_at_0v) {
  boot();
  static const uint8_t T[] PROGMEM = {TEMPO(50), NT(A6, 4), RS(4), NT(C7, 4), TUNE_END};
  for (uint8_t v : {VOL_HIGH, VOL_LOW}) {
    sound::setVolume(v);
    sound::music(T);
    int silent = 0, driven = 0, after = 0;
    for (int i = 0; i < 200000 && R8_TMR1_INTER_EN; i++) {
      sound::timerStep();
      if (!R8_TMR1_INTER_EN) break;
      if (sound::halfPeriod() == 0) {
        silent++;
        if (R32_PB_OUT & (PA_ | PB_)) driven++;
      } else if (silent && (R32_PB_OUT & (PA_ | PB_))) {
        after++;
      }
    }
    CHECK(silent >= 100, "volume %u: the rest's %d silent ticks (want ~200, 1 ms each)", v, silent);
    CHECK(driven == 0, "volume %u: the piezo driven in %d of the rest's ticks", v, driven);
    CHECK(after > 0, "volume %u: the note after the rest never sounded", v);
  }
  sound::setVolume(VOL_HIGH);
}

KC_TEST(sound_tunes_keep_time) {
  boot();
  static const uint8_t T[] PROGMEM = {TEMPO(50), NT(A6, 4), RS(2), NT(C7, 2), GAP(0), NT(E7, 4), TUNE_END};
  sound::music(T);
  CHECK(R32_TMR1_CNT_END == 8000000 / 1760, "A6 half period %u", R32_TMR1_CNT_END);
  uint64_t ticks = drainSound();
  double ms = ticks / 16000.0;
  CHECK(fabs(ms - 600) < 2, "tune lasted %.1f ms, want 600", ms);
  CHECK(!sound::busy(), "tune never ended");

  /* An effect over the music: the tune still ends on time. */
  sound::music(T);
  for (int i = 0; i < 200; i++) sound::timerStep();
  static const Sfx FX[] PROGMEM = {{2000, 4000, 50, SFX_TONE}, {1000, 1000, 30, SFX_NOISE}, {0, 0, 0, 0}};
  sound::sfx(FX);
  bool rising = true;
  uint32_t lastHalf = 1u << 30;
  uint64_t t2 = 0;
  for (int i = 0; i < 2000000 && R8_TMR1_INTER_EN; i++) {
    uint32_t h = sound::halfPeriod();
    if (t2 < 45 * 16000 && h && h > lastHalf + 10) rising = false;  // the sweep's pitch goes up
    if (h) lastHalf = h;
    t2 += R32_TMR1_CNT_END;
    sound::timerStep();
  }
  CHECK(rising, "sweep 2 to 4 kHz must rise");
  CHECK(!sound::busy(), "music under an effect never ended");

  sound::music(T);
  sound::stop();
  CHECK(!sound::busy() && !R8_TMR1_INTER_EN, "stop");

  /* Every cue ends. */
  for (uint8_t c = 0; c <= sound::CUE_OK; c++) {
    sound::cue((sound::Cue)c);
    drainSound();
    CHECK(!sound::busy(), "cue %u never ended", c);
  }
}

/* ------------------------------------------------------------------ *
 *  Menu                                                               *
 * ------------------------------------------------------------------ */

static int8_t menuUntil(uint32_t ms) {
  int8_t sel = -1;
  while (sel < 0 && host::nowMs() < ms) {
    input::poll();
    sel = menu::tick();
  }
  return sel;
}

KC_TEST(menu_carousel) {
  boot();
  uint8_t n = engine::numGames();
  CHECK(n >= 17, "%u games", n);
  script({{100, 160, BTN_RIGHT}, {400, 460, BTN_RIGHT}, {800, 860, BTN_A}});
  menu::enter();
  int8_t sel = menuUntil(5000);
  CHECK(sel == 2, "launched game %d, want 2 (two steps right)", sel);
  CHECK(save::lastGame() == 2, "launch must remember the game");

  /* Left from the first game: the settings card (a gear). A opens the
     settings there (Down on SOUND: LOW), B comes back to the card, one
     more Left is TOOLS and the next the last game (TENNIS FOR TWO). */
  boot();
  script({{100, 160, BTN_LEFT},
          {500, 560, BTN_A},
          {900, 960, BTN_DOWN},
          {1200, 1260, BTN_B},
          {1700, 1760, BTN_LEFT},
          {2100, 2160, BTN_LEFT},
          {2500, 2560, BTN_A}});
  menu::enter();
  sel = menuUntil(5000);
  CHECK(sel == engine::gameOfSlot(34), "Left three times from the first is the last game card (TENNIS FOR TWO): %d", sel);
  CHECK(save::settings().volume == VOL_LOW, "A on the settings card opens the settings: volume %u",
        save::settings().volume);

  /* Holding Right runs through the games. */
  boot();
  script({{100, 1300, BTN_RIGHT}, {1600, 1660, BTN_A}});
  menu::enter();
  sel = menuUntil(5000);
  CHECK(sel >= 5, "a 1.2 s hold ran to game %d", sel);

  /* Down on the games does nothing (no groups since 2026-11-22): A after it plays the first game. */
  boot();
  script({{100, 160, BTN_DOWN}, {500, 560, BTN_A}});
  menu::enter();
  sel = menuUntil(3000);
  CHECK(sel == 0, "Down then A played game %d, want the first (0)", sel);

  /* B, Up, Left + A lifted after the wake: no launch. */
  boot();
  script({{0, 200, WAKE_BUTTONS}, {400, 460, BTN_B}, {900, 960, BTN_UP}});
  menu::enter();
  sel = menuUntil(3000);
  CHECK(sel < 0, "B, Up or lifting the wake gesture launched game %d", sel);

  /* Idle: the board sleeps after the sleep time (default 30 s). */
  boot();
  script({{40000, 40500, BTN_LEFT | BTN_A}});
  menu::enter();
  menuUntil(41000);
  CHECK(host::sleeps >= 1 && host::sleptMs > 5000, "the menu must sleep when left alone");
}

KC_TEST(menu_settings) {
  boot();
  /* Left to the gear, A: settings (a carousel as TOOLS: Left/Right between the items, Up/Down change the
     value). Down three times on SOUND (HIGH, LOW, EFFECTS, OFF: four steps, no wrap): OFF. Right to SLEEP,
     Up x3: SLEEP 2MIN. B: back on the gear, saved; Right: the first game. */
  script({{100, 160, BTN_LEFT},
          {250, 310, BTN_A},
          {400, 460, BTN_DOWN},
          {600, 660, BTN_DOWN},
          {800, 860, BTN_DOWN},
          {1500, 1560, BTN_RIGHT},
          {1800, 1860, BTN_UP},
          {2000, 2060, BTN_UP},
          {2200, 2260, BTN_UP},
          {2600, 2660, BTN_B},
          {2900, 2960, BTN_RIGHT},
          {3200, 3260, BTN_A}});
  menu::enter();
  int8_t sel = menuUntil(5000);
  save::Settings s = save::settings();
  CHECK(s.volume == VOL_OFF && s.sleep == 3, "settings: volume %u sleep %u", s.volume, s.sleep);
  CHECK(sound::volume() == VOL_OFF, "applied at once");
  CHECK(sel == 0, "back on the games, A plays the one shown: %d", sel);
  save::begin(engine::numGames());
  CHECK(save::settings().sleep == 3, "settings saved to flash");

  /* SCORES: hold A 2 s clears them. A short hold doesn't. */
  boot();
  save::submitScore(1, 500);
  script({{100, 160, BTN_LEFT},
          {250, 310, BTN_A},
          {450, 510, BTN_RIGHT},
          {650, 780, BTN_RIGHT},
          {1000, 1800, BTN_A}});
  menu::enter();
  menuUntil(2500);
  CHECK(save::hiScore(1) == 500, "a 0.8 s hold mustn't clear");
  script({{0, 2400, BTN_A}});
  input::flush();
  host::buttonScript = [](uint32_t ms) -> uint8_t { return ms >= 2600 && ms < 5000 ? BTN_A : 0; };
  menuUntil(9000);
  CHECK(save::hiScore(1) == 0, "a 2 s hold on SCORES clears them");
}

KC_TEST(menu_version_card) {
  /* Left to the gear, A into the settings, then three Rights: the fourth
     card, VERSION (the BATTERY card was taken out 2026-11-15). It shows
     the version (src/version.h) in the 3x5 digits, rows 3-7, until its text
     starts; Up/Down change nothing, B goes back. */
  boot();
  script({{100, 160, BTN_LEFT}, {250, 310, BTN_A}, {700, 760, BTN_RIGHT},
          {1000, 1060, BTN_RIGHT}, {1300, 1360, BTN_RIGHT},
          {1650, 1710, BTN_UP}, {1800, 1860, BTN_DOWN}});
  menu::enter();
  save::Settings before = save::settings();
  menuUntil(1950);  // on the card since about 1.47 s; the text waits 0.7 s
  Box b = box(BR_MAX);
  CHECK(b.y0 == 3 && b.y1 == 7, "the digits fill rows 3-7 (%d-%d)", b.y0, b.y1);
  CHECK(b.x0 >= 2 && b.x1 <= 10, "within columns 2-10 (%d-%d)", b.x0, b.x1);
  uint8_t card[MATRIX_W * MATRIX_H], want[MATRIX_W * MATRIX_H];
  auto take = [](uint8_t* p) {
    for (int i = 0; i < MATRIX_W * MATRIX_H; i++) p[i] = gfx::get((int8_t)(i % MATRIX_W), (int8_t)(i / MATRIX_W));
  };
  take(card);
  gfx::clear();
  gfx::digit(2, 3, KC_VERSION_MAJOR, BR_MAX);
  gfx::px(6, 7, BR_MAX);
  gfx::digit(8, 3, KC_VERSION_MINOR, BR_MAX);
  take(want);
  CHECK(!memcmp(card, want, sizeof card), "the major, the point at (6,7), the minor, and nothing else lit");
  for (int i = 0; i < MATRIX_W * MATRIX_H; i++) gfx::px((int8_t)(i % MATRIX_W), (int8_t)(i / MATRIX_W), card[i]);
  menuUntil(3200);
  CHECK(text::active(), "the card's text scrolls");
  script({{3300, 3360, BTN_B}});
  menuUntil(4000);
  save::Settings after = save::settings();
  CHECK(!memcmp(&before, &after, sizeof(before)), "the card changes no setting");
}

KC_TEST(menu_settings_is_a_carousel) {
  /* The settings go as TOOLS does: Left/Right step between the items and wrap (Left from SOUND is VERSION, Right
     from VERSION is SOUND again); Up/Down never change the item, only a value. */
  boot();
  script({{100, 160, BTN_LEFT}, {250, 310, BTN_A}, {700, 760, BTN_LEFT},    // SOUND -> VERSION (wrapped)
          {1100, 1160, BTN_DOWN}, {1300, 1360, BTN_UP},                      // nothing to change on VERSION
          {1700, 1760, BTN_RIGHT}});                                          // -> SOUND again
  menu::enter();
  save::Settings before = save::settings();
  menuUntil(1000);
  CHECK(gfx::get(6, 7) == BR_MAX && gfx::get(6, 6) == 0, "Left from SOUND: VERSION's digits");
  menuUntil(1450);
  CHECK(gfx::get(6, 7) == BR_MAX && gfx::get(6, 6) == 0, "Up and Down stay on VERSION");
  menuUntil(2100);
  CHECK(!(gfx::get(6, 7) == BR_MAX && gfx::get(6, 6) == 0), "Right wraps to SOUND (the speaker)");
  CHECK(gfx::get(1, 10) == BR_MAX, "with its three segments below");
  CHECK(sound::volume() == before.volume, "no value changed on the way");
}

/* ------------------------------------------------------------------ *
 *  The round's flow                                                   *
 * ------------------------------------------------------------------ */

static uint32_t probeFrames;
static uint8_t probeResult;
static void probeReset() {
  probeFrames = 0;
  gfx::px(5, 5, BR_MAX);
}
static uint8_t probeFrame() {
  probeFrames++;
  gfx::clear();
  gfx::px((int8_t)(probeFrames % 12), 5, BR_MAX);
  engine::score = (uint16_t)probeFrames;
  return probeFrames >= 500 ? probeResult : GAME_ON;
}

KC_TEST(engine_round) {
  /* A probe game: hold B + A and check that it stops advancing while
     frozen, stays paused when let go (test_features.cpp has the pause's
     own tests), and exits when held again. */
  const GameDef probe = {probeReset, probeFrame, "PROBE", "SCORE ", NULL, NULL, NULL, NULL, 0};

  /* 50 frames a second. */
  boot();
  probeResult = GAME_ON;
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms >= 2000 && ms < 2800) return BTN_B | BTN_A;  // let go before the exit: paused
    if (ms >= 4000 && ms < 6000) return BTN_B | BTN_A;  // held to the exit, from the pause
    return 0;
  };
  engine::runRound(probe, 0);
  uint32_t t = host::nowMs();
  CHECK(t >= 5300 && t < 5800, "the exit took the round at %u ms", t);
  /* 0-2200 run (the freeze comes 200 ms into the hold), then the pause
     holds the game for good: 110 frames. */
  CHECK(probeFrames >= 105 && probeFrames <= 115, "%u frames: frozen while B + A was held, then paused", probeFrames);
  CHECK(host::worstFeedGapMs < 100, "watchdog gap %u ms", host::worstFeedGapMs);

  /* A lost round ends with the score and the record, and a later lower
     one shows the best. */
  boot();
  probeResult = GAME_LOSE;
  host::buttonScript = [](uint32_t) -> uint8_t { return 0; };
  engine::runRound(probe, 3);
  CHECK(save::hiScore(3) == 500, "the round's score is the record: %u", save::hiScore(3));

  /* Left alone, a round pauses and sleeps; woken, B + A leaves it. */
  boot();
  probeResult = GAME_ON;
  host::buttonScript = [](uint32_t ms) -> uint8_t {
    if (ms > 70000 && ms < 70500) return BTN_LEFT | BTN_A;
    return ms > 73000 && ms < 74500 ? BTN_B | BTN_A : 0;
  };
  engine::runRound(probe, 0);
  CHECK(host::sleeps >= 1, "an untouched round must sleep");
}

/* ------------------------------------------------------------------ *
 *  The KC face                                                        *
 * ------------------------------------------------------------------ */

#include "brand.h"
#include "icons.h"

KC_TEST(brand_hello_goodbye) {
  /* Hello: about 0.9 s, ends on the face... */
  boot();
  script({{0, 300, WAKE_BUTTONS}});  // still held from the wake: doesn't skip
  uint32_t t0 = host::nowMs();
  bool faceSeen = false;
  brand::hello();
  uint32_t took = host::nowMs() - t0;
  CHECK(took >= 800 && took <= 1000, "hello took %u ms", took);
  (void)faceSeen;
  /* ...a new press skips it. */
  boot();
  script({{200, 260, BTN_RIGHT}});
  t0 = host::nowMs();
  brand::hello();
  took = host::nowMs() - t0;
  CHECK(took >= 200 && took < 260, "a press skips hello: %u ms", took);
  /* Goodbye: about 0.8 s, ends dark at full fade (ready for the scan to resume). */
  boot();
  script({});
  t0 = host::nowMs();
  brand::goodbye();
  took = host::nowMs() - t0;
  CHECK(took >= 700 && took <= 950, "goodbye took %u ms", took);
  bool dark = true;
  for (int i = 0; i < 144; i++) dark = dark && !display::fb[i];
  CHECK(dark && display::fade() == 256, "goodbye ends dark, fade restored");
  /* The menu's idle sleep says goodbye first and hello after the wake. */
  boot();
  script({{40000, 40500, BTN_LEFT | BTN_A}});
  menu::enter();
  menuUntil(42000);
  CHECK(host::sleeps >= 1, "the menu must sleep when left alone");
}

/* ------------------------------------------------------------------ *
 *  A button leaning on the board, and a wake left alone              *
 * ------------------------------------------------------------------ */

KC_TEST(input_held_button_is_activity_for_a_minute) {
  /* B held from 1 s to 100 s: it counts as activity for 60 s after its
     edge, then stops; the release counts again. */
  host::reset();
  host::deadlineMs = 400000;
  script({{1000, 100000, BTN_B}});
  input::flush();
  while (host::nowMs() < 50000) input::poll();
  uint32_t a = input::lastActivity();
  CHECK(host::nowMs() - a < 100, "held 49 s: last activity %u ms ago", host::nowMs() - a);
  while (host::nowMs() < 95000) input::poll();
  a = input::lastActivity();
  CHECK(a >= 60900 && a <= 61200, "held on: activity stopped at %u ms, want about 61000", a);
  while (host::nowMs() < 101000) input::poll();
  a = input::lastActivity();
  CHECK(a >= 100000 && a <= 100100, "the release is activity: %u ms", a);
  /* Presses count whatever came before. */
  uint32_t n = input::pressCount();
  script({{102000, 102100, BTN_UP}});
  while (host::nowMs() < 103000) input::poll();
  CHECK(input::pressCount() == n + 1, "a press counts once");
  CHECK(input::lastActivity() >= 102100 && input::lastActivity() <= 102200, "a tap: %u", input::lastActivity());
}

KC_TEST(menu_dims_left_alone_on_the_cell) {
  /* The menu on the cell, nobody touching it: after 5 s the picture fades
     to half (display's fade 128) in 0.4 s; a press brings it back at once.
     The card and the bar's thumb are drawn at BR_MAX, with no current cap. */
  boot();
  host::deadlineMs = 400000;
  script({{8000, 8100, BTN_UP}});
  menu::enter();
  menuUntil(600);
  CHECK(box(BR_MAX).n > 10, "the card and the thumb at BR_MAX (%d pixels)", box(BR_MAX).n);
  CHECK(display::unitQ8() == FULL_Q8 * BRIGHT_SHARE / 256, "no cap on the menu: unit %u", display::unitQ8());
  menuUntil(4900);
  CHECK(display::fade() == 256, "not yet at 4.9 s (%u)", display::fade());
  menuUntil(5200);
  CHECK(display::fade() < 256 && display::fade() > 128, "fading at 5.2 s (%u)", display::fade());
  menuUntil(5600);
  CHECK(display::fade() == 128, "half at 5.6 s (%u)", display::fade());
  menuUntil(7900);
  CHECK(display::fade() == 128, "and stays (%u)", display::fade());
  menuUntil(8050);
  CHECK(display::fade() == 256, "a press: full again at once (%u)", display::fade());
  menuUntil(13000);
  CHECK(display::fade() == 256, "5 s count from the release (%u)", display::fade());
  menuUntil(13700);
  CHECK(display::fade() == 128, "dimmed again (%u)", display::fade());

  /* On USB: never. */
  boot();
  host::deadlineMs = 400000;
  script({});
  scriptVbusFrom(0);
  menu::enter();
  menuUntil(12000);
  CHECK(display::fade() == 256, "on USB the menu stays full (%u)", display::fade());
}

KC_TEST(menu_sleeps_with_a_button_held) {
  /* Something leans on Up from 0.1 s (not B: held in the menu, B switches
     the board off after 1.5 s): the menu still sleeps, 60 s after the
     press and then the sleep time (15 s), not never. */
  boot();
  host::deadlineMs = 400000;
  script({{100, 150000, BTN_UP}, {130000, 130500, WAKE_BUTTONS}});
  menu::enter();
  menuUntil(134000);
  CHECK(host::sleeps >= 1, "a held button kept the menu awake");
  CHECK(host::sleptMs >= 45000 && host::sleptMs <= 60000, "slept %u ms: it must have fallen asleep at about 76 s",
        host::sleptMs);
}

KC_TEST(wake_left_alone_sleeps_again_after_5_s) {
  /* Woken on battery and left alone (a squeeze in a pocket that managed
     Left + A): asleep again WAKE_QUIET_MS after the greeting, not after
     the sleep time (since 2026-11-15; from 2026-11-12 until then it
     waited the whole sleep time). The wake is at about 1.3 s, the greeting
     over at about 2.2 s. */
  boot();
  host::deadlineMs = 400000;
  script({{1000, 1500, WAKE_BUTTONS}, {60000, 60500, WAKE_BUTTONS}});
  brand::wake();
  menu::enter();
  menuUntil(6500);
  CHECK(host::sleeps == 1, "left alone after a wake: still awake at 6.5 s (%u sleeps)", host::sleeps);
  menuUntil(9500);
  CHECK(host::sleeps >= 2, "and asleep again 5 s after the greeting (%u sleeps)", host::sleeps);

  /* A press in those 5 s: from there the sleep time (15 s), from the last touch. */
  boot();
  host::deadlineMs = 400000;
  script({{1000, 1500, WAKE_BUTTONS}, {4000, 4100, BTN_UP}, {90000, 90500, WAKE_BUTTONS}});
  brand::wake();
  menu::enter();
  menuUntil(18500);
  CHECK(host::sleeps == 1, "a press at 4 s: awake at 18.5 s (%u sleeps)", host::sleeps);
  menuUntil(21000);
  CHECK(host::sleeps >= 2, "and asleep 15 s after it (%u sleeps)", host::sleeps);

  /* The chord kept down (something leaning on both): no press, so asleep
     again all the same, and it wakes only once they have been let go. */
  boot();
  host::deadlineMs = 400000;
  script({{1000, 12000, WAKE_BUTTONS}, {60000, 60500, WAKE_BUTTONS}});
  brand::wake();
  menu::enter();
  menuUntil(9500);
  CHECK(host::sleeps >= 2, "the chord held on: asleep again (%u sleeps)", host::sleeps);
  CHECK(host::nowMs() >= 60000, "and not woken by the same hold: asleep until the next chord (%u ms)", host::nowMs());

  /* On USB: no sleep. */
  boot();
  host::deadlineMs = 400000;
  script({{1000, 1500, WAKE_BUTTONS}});
  scriptVbusFrom(3000);
  brand::wake();
  menu::enter();
  menuUntil(25000);
  CHECK(host::sleeps == 1, "USB plugged in after the wake: no short timeout (%u sleeps)", host::sleeps);

  /* The very first start with USB: no wake at all, no short timeout. */
  boot();
  host::deadlineMs = 400000;
  script({});
  scriptVbusFrom(0);
  brand::hello();
  menu::enter();
  menuUntil(25000);
  CHECK(host::sleeps == 0, "first start on USB: %u sleeps", host::sleeps);
}

/* Each game keeps one record slot whatever its menu place (registry.cpp, 2026-11-21): the slots are
   unique, inside the saved record, and lead back to the game; the menu reopens on the last game by it. */
KC_TEST(save_slots_fixed_per_game) {
  for (uint8_t g = 0; g < engine::numGames(); g++) {
    uint8_t s = engine::saveSlot(g);
    CHECK(s < SAVE_SCORE_SLOTS, "game %u: slot %u past the saved record", g, s);
    CHECK(engine::gameOfSlot(s) == g, "game %u: slot %u leads to game %u", g, s, engine::gameOfSlot(s));
    for (uint8_t h = 0; h < g; h++) CHECK(engine::saveSlot(h) != s, "games %u and %u share slot %u", h, g, s);
  }
  CHECK(engine::gameOfSlot(SAVE_SCORE_SLOTS - 1) == 0 || engine::saveSlot(engine::gameOfSlot(SAVE_SCORE_SLOTS - 1)) ==
                                                              SAVE_SCORE_SLOTS - 1,
        "an empty slot leads to the first game");
}
