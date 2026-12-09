#include "stack.h"

#include <string.h>

#ifndef KC_HOST

extern "C" uint32_t _ebss[], _eusrstack[];  // the linker script's: the end of the variables, the top of RAM

namespace stack {

void paint() {
  uintptr_t sp;
  asm volatile("mv %0, sp" : "=r"(sp));
  uint8_t* lo = (uint8_t*)_ebss;
  uint8_t* hi = (uint8_t*)((sp - 64) & ~(uintptr_t)3);  // main()'s frame and memset's (a leaf) stay as they are
  if (hi > lo) memset(lo, STACK_PAINT, (size_t)(hi - lo));  // src/libc.c: a word at a time, from RAM
}

/* From RAM: ~900 words to look at, ~4 ms a scan from flash on the chip (a
   status line that long made the two-player guest's tick late: false
   desyncs, 2026-11-13); from RAM ~10x quicker. Not `used`: the stock
   build never calls it, so it leaves it out. */
__attribute__((section(".highcode"), noinline)) uint32_t room() {
  const uint32_t pat = STACK_PAINT * 0x01010101u;
  const uint32_t* p = _ebss;
  while (p < _eusrstack && *p == pat) p++;
  return (uint32_t)((uint8_t*)p - (uint8_t*)_ebss);
}

uint32_t size() { return (uint32_t)((uint8_t*)_eusrstack - (uint8_t*)_ebss); }

}  // namespace stack

#else

namespace stack {
void paint() {}
uint32_t room() { return 0; }
uint32_t size() { return 0; }
}  // namespace stack

#endif
