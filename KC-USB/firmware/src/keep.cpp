#include "keep.h"

namespace keep {

static uint32_t pack(uint32_t cause, uint32_t pc) {
  bool ram = pc >= 0x20000000u;
  return ((cause & 15) << 20) | ((uint32_t)ram << 19) | (pc & 0x7FFFF);
}

uint32_t takeWhy() {
  uint32_t* k = hw::keepArea();
  uint32_t why = 0;
  if (k[W_FAULT] == FAULT_MAGIC) {
    uint32_t c = k[W_CAUSE] & 0x7FFFFFFF;
    why = pack(c < WHY_HANG ? c : WHY_HANG - 1, k[W_EPC]);
  } else if (k[W_PC] == ~k[W_PC_NOT]) {
    why = pack(WHY_HANG, k[W_PC]);
  }
  k[W_FAULT] = 0;
  k[W_PC] = k[W_PC_NOT] = 0;  // doesn't check out until the scan notes one
  return why;
}

/* The words' sum, turned as it goes: a few random bits left over from a
   power-up don't pass for a note. */
static uint32_t sumOf(const uint32_t* k) {
  uint32_t s = 0x5A5A5A5Au;
  for (uint8_t i = W_CLOCK; i < W_SUM; i++) s = ((s << 5) | (s >> 27)) ^ k[i];
  return s;
}

void storeClock(uint32_t rtcCount, int64_t wallMs, uint32_t rateMhz) {
  uint32_t* k = hw::keepArea();
  k[W_SUM] = 0;  // not valid while it changes
  k[W_CLOCK] = CLOCK_MAGIC;
  k[W_COUNT] = rtcCount;
  k[W_WALL_LO] = (uint32_t)wallMs;
  k[W_WALL_HI] = (uint32_t)((uint64_t)wallMs >> 32);
  k[W_RATE] = rateMhz;
  k[W_SUM] = sumOf(k);
}

bool loadClock(uint32_t& rtcCount, int64_t& wallMs, uint32_t& rateMhz) {
  const uint32_t* k = hw::keepArea();
  if (k[W_CLOCK] != CLOCK_MAGIC || k[W_SUM] != sumOf(k)) return false;
  rtcCount = k[W_COUNT];
  wallMs = (int64_t)(((uint64_t)k[W_WALL_HI] << 32) | k[W_WALL_LO]);
  rateMhz = k[W_RATE];
  return true;
}

void dropClock() { hw::keepArea()[W_CLOCK] = 0; }

#ifdef KC_HOST
void hostClear() {
  uint32_t* k = hw::keepArea();
  for (uint8_t i = 0; i < HW_KEEP_BYTES / 4; i++) k[i] = 0x1234567u * (i + 3);  // not zeros: a power-up's leftovers
}
void hostFault(uint32_t cause, uint32_t epc) {
  uint32_t* k = hw::keepArea();
  k[W_CAUSE] = cause;
  k[W_EPC] = epc;
  k[W_TVAL] = 0;
  k[W_FAULT] = FAULT_MAGIC;
}
#endif

}  // namespace keep
