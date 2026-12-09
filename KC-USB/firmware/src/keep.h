/*
 * keep.h — what outlives a reset (2026-11-15): 64 bytes at the top of RAM
 * that the start-up neither zeroes nor paints (hw::keepArea(); the stack
 * tops out just below: the Makefile's --defsym _eusrstack). A watchdog or
 * software reset keeps the chip's RAM; taking the cell out doesn't, and
 * then nothing here checks out and everything starts as before.
 *
 *   Where it hung   The scan interrupt notes the program counter it
 *                   interrupted, 3600 times a second. After a watchdog
 *                   reset that is where the main loop was going round.
 *   What faulted    An exception (a bad address, a bad instruction) notes
 *                   its cause and address and waits for the watchdog.
 *   The clock       wall.cpp notes the wall time at an RTC count, and the
 *                   LSI's rate. The RTC counts through a reset, so the
 *                   time is worked out again from the count at the start.
 *
 * To check on a chip: that a watchdog reset really leaves this
 * RAM and the RTC count alone (the ROM runs first after every reset).
 */
#ifndef KC_KEEP_H
#define KC_KEEP_H

#include <stdint.h>

#include "hw.h"

namespace keep {

/* The words of the area. */
enum : uint8_t { W_PC, W_PC_NOT, W_FAULT, W_CAUSE, W_EPC, W_TVAL, W_CLOCK, W_COUNT, W_WALL_LO, W_WALL_HI, W_RATE, W_SUM, WORDS };
static_assert(WORDS * 4 <= HW_KEEP_BYTES, "the area holds them");
constexpr uint32_t FAULT_MAGIC = 0x4B43464Cu;  // "KCFL"
constexpr uint32_t CLOCK_MAGIC = 0x4B43434Bu;  // "KCCK"

/* The scan interrupt's: the program counter it interrupted. Two stores. */
__attribute__((always_inline)) inline void notePc(uint32_t pc) {
  uint32_t* k = hw::keepArea();
  k[W_PC] = pc;
  k[W_PC_NOT] = ~pc;
}

/* Why the watchdog reset the board, in 24 bits (save.h keeps them):
   bits 23-20 the cause (an exception's mcause 0..14, or WHY_HANG: no
   fault, the loop stopped polling), bit 19 set for an address in RAM,
   bits 18-0 the address (in flash, or from the start of RAM). 0: unknown. */
constexpr uint8_t WHY_HANG = 15;
inline uint32_t whyCause(uint32_t why) { return why >> 20; }
inline bool whyInRam(uint32_t why) { return (why >> 19) & 1; }
inline uint32_t whyAddress(uint32_t why) { return why & 0x7FFFF; }

/* At the start, before the scan runs: what the area says about the reset
   just past (0: nothing that checks out), and the notes cleared. */
uint32_t takeWhy();

/* The clock's note. */
void storeClock(uint32_t rtcCount, int64_t wallMs, uint32_t rateMhz);
bool loadClock(uint32_t& rtcCount, int64_t& wallMs, uint32_t& rateMhz);
void dropClock();

#ifdef KC_HOST
void hostClear();                                   // the tests' boot(): as after the cell went in
void hostFault(uint32_t cause, uint32_t epc);       // as the fault handler would note
#endif

}  // namespace keep

#endif
