/*
 * host_chip.h — the CH592 as the host tests see it: src/ch592.h itself,
 * every register's name and every bit, pin and interrupt number, with the
 * registers in memory of the tests' own (hostChip), so display.cpp,
 * sound.cpp and the rest run unchanged. A register sits in hostChip at its
 * address's offset from the peripherals' base, and a test reads or writes
 * it by its name (R32_PB_OUT = ...). The few that do more than hold a value
 * are redefined below: TMR0's control and count, the ports' CLR and SET,
 * and the interrupt controller.
 */
#ifndef KC_HOST_CHIP_H
#define KC_HOST_CHIP_H

#include <stdint.h>

#define HOST_CHIP_BASE 0x40000000u
#define HOST_CHIP_SIZE 0x9000u  // to past the USB controller's last register (0x4000802E)
extern uint32_t hostChip[HOST_CHIP_SIZE / 4];
#define CH592_R8(a) (((volatile uint8_t *)hostChip)[(a) - HOST_CHIP_BASE])
#define CH592_R16(a) (*(volatile uint16_t *)((volatile uint8_t *)hostChip + ((a) - HOST_CHIP_BASE)))
#define CH592_R32(a) (*(volatile uint32_t *)((volatile uint8_t *)hostChip + ((a) - HOST_CHIP_BASE)))
#include "ch592.h"

/* TMR0's control register: remembers the matrix direction registers as
   they were at each ALL_CLEAR write (the test for "timer stopped first"),
   and an ALL_CLEAR write zeroes the count. */
struct Tmr0Ctrl {
  uint8_t v;
  uint32_t clearPaDir, clearPbDir;  // R32_PA_DIR / R32_PB_DIR at the last ALL_CLEAR write
  int clears;                       // ALL_CLEAR writes so far
  Tmr0Ctrl& operator=(uint8_t x);
  operator uint8_t() const { return v; }
};

/* A pulse the scan timed inside its ISR (display.cpp): the matrix
   registers while it was lit, and the timer's count when it ended. seq
   counts the pulses. */
struct HostPulse {
  uint32_t pa_dir, pa_out, pa_pd_drv, pb_dir, pb_out, pb_pd_drv;
  uint32_t ticks;
  int seq;
};

/* What the registers with behaviour keep, beside hostChip. */
struct HostRegs {
  Tmr0Ctrl tmr0_ctrl;
  uint32_t tmr0_count;  // advances 2 ticks at each read while the timer runs
  bool pulseOpen;       // the count was read since the last ALL_CLEAR
  uint32_t tmr0_late;   // what the scan reads as its lateness (hostTmr0Late)
  uint32_t tmr0_waited; // the count it last waited to (hostTmr0Wait)
  HostPulse pulse;      // the last pulse
  uint32_t nvic_enabled;  // bit per IRQ number from 16
};
extern HostRegs hostRegs;

#undef R8_TMR0_CTRL_MOD
#define R8_TMR0_CTRL_MOD hostRegs.tmr0_ctrl
#undef R32_TMR0_COUNT
#define R32_TMR0_COUNT hostTmr0Count()

/* A port's CLR and SET registers: write-only, a 1 clears or sets that bit
   of OUT, a 0 leaves it. */
struct HostPortWrite {
  volatile uint32_t& out;
  bool set;
  void operator=(uint32_t v) const { out = set ? out | v : out & ~v; }
};
#undef R32_PA_CLR
#undef R32_PA_SET
#undef R32_PB_CLR
#undef R32_PB_SET
#define R32_PA_CLR (HostPortWrite{R32_PA_OUT, false})
#define R32_PA_SET (HostPortWrite{R32_PA_OUT, true})
#define R32_PB_CLR (HostPortWrite{R32_PB_OUT, false})
#define R32_PB_SET (HostPortWrite{R32_PB_OUT, true})

inline Tmr0Ctrl& Tmr0Ctrl::operator=(uint8_t x) {
  v = x;
  if (x & RB_TMR_ALL_CLEAR) {
    clearPaDir = R32_PA_DIR;
    clearPbDir = R32_PB_DIR;
    clears++;
    hostRegs.tmr0_count = 0;
    hostRegs.pulseOpen = false;
  }
  return *this;
}

/* The only reader of the count is the scan's pulse: the first read after
   a clear opens one, and the last read before the next clear is its end. */
inline uint32_t hostTmr0Count() {
  HostPulse& p = hostRegs.pulse;
  if (!hostRegs.pulseOpen) {
    hostRegs.pulseOpen = true;
    p.pa_dir = R32_PA_DIR, p.pa_out = R32_PA_OUT, p.pa_pd_drv = R32_PA_PD_DRV;
    p.pb_dir = R32_PB_DIR, p.pb_out = R32_PB_OUT, p.pb_pd_drv = R32_PB_PD_DRV;
    p.seq++;
  }
  if (hostRegs.tmr0_ctrl.v & RB_TMR_COUNT_EN) hostRegs.tmr0_count += 2;
  p.ticks = hostRegs.tmr0_count;
  return hostRegs.tmr0_count;
}

/* The scan's two reads when it ends a lit slot (display.cpp): how late its
   interrupt came (a test can set it), and the count it waits on. Neither
   is a pulse. */
inline uint32_t hostTmr0Late() { return hostRegs.tmr0_late; }
inline uint32_t hostTmr0Wait() {
  if (hostRegs.tmr0_ctrl.v & RB_TMR_COUNT_EN) hostRegs.tmr0_count += 2;
  hostRegs.tmr0_waited = hostRegs.tmr0_count;
  return hostRegs.tmr0_count;
}

/* The interrupt controller: which interrupts are enabled, nothing pends. */
inline void NVIC_EnableIRQ(IRQn_Type n) { hostRegs.nvic_enabled |= 1u << (n - 16); }
inline void NVIC_DisableIRQ(IRQn_Type n) { hostRegs.nvic_enabled &= ~(1u << (n - 16)); }
inline void NVIC_ClearPendingIRQ(IRQn_Type) {}

#endif
