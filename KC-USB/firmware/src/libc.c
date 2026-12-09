/*
 * libc.c — the C library functions the firmware calls, in every build on the chip (it links no C
 * library: -nostdlib, Makefile). Built without LTO, so what nothing calls is left out of the link and
 * what the compiler calls on its own (a struct copy's memcpy) is always there.
 *
 * memset() and memcpy() run from RAM, a word at a time where they can: from flash the CH592 at 16 MHz
 * gets one 32-bit word of code every ~8 cycles (measured on the chip,
 * 2026-11-12): a memset of 512 bytes took 2.7 ms as a byte loop from flash, 0.08 ms with these. display's
 * build() runs from RAM too and calls them for its tables and slot copies.
 *
 * memmove() (memcpy() when the two don't overlap), memcmp(), strlen() and strcpy() are byte loops in
 * flash: short, rare calls (the saves, the menu's names, the link's text, the KC API's memmove).
 *
 * The whole build has -fno-tree-loop-distribute-patterns (Makefile), so the compiler never turns these
 * loops back into memset/memcpy calls.
 */
#include <stddef.h>
#include <stdint.h>

#define RAMFN __attribute__((section(".highcode"), noinline, used))

typedef uint32_t __attribute__((may_alias)) word_t;

RAMFN void* memset(void* dest, int c, size_t n) {
  uint8_t* d = (uint8_t*)dest;
  uint8_t b = (uint8_t)c;
  while (n && ((uintptr_t)d & 3)) {
    *d++ = b;
    n--;
  }
  word_t w = (word_t)b * 0x01010101u;
  word_t* dw = (word_t*)d;
  for (; n >= 4; n -= 4) *dw++ = w;
  d = (uint8_t*)dw;
  while (n--) *d++ = b;
  return dest;
}

RAMFN void* memcpy(void* restrict dest, const void* restrict src, size_t n) {
  uint8_t* d = (uint8_t*)dest;
  const uint8_t* s = (const uint8_t*)src;
  if ((((uintptr_t)d ^ (uintptr_t)s) & 3) == 0) {  // aligned alike: words in the middle
    while (n && ((uintptr_t)d & 3)) {
      *d++ = *s++;
      n--;
    }
    word_t* dw = (word_t*)d;
    const word_t* sw = (const word_t*)s;
    for (; n >= 4; n -= 4) *dw++ = *sw++;
    d = (uint8_t*)dw;
    s = (const uint8_t*)sw;
  }
  while (n--) *d++ = *s++;
  return dest;
}

void* memmove(void* dest, const void* src, size_t n) {
  uint8_t* d = (uint8_t*)dest;
  const uint8_t* s = (const uint8_t*)src;
  if (d == s || n == 0) return dest;
  if (d + n <= s || s + n <= d) return memcpy(dest, src, n);
  if (d < s) {
    while (n--) *d++ = *s++;
  } else {
    while (n--) d[n] = s[n];
  }
  return dest;
}

int memcmp(const void* a, const void* b, size_t n) {
  const uint8_t* l = (const uint8_t*)a;
  const uint8_t* r = (const uint8_t*)b;
  for (; n; n--, l++, r++) {
    if (*l != *r) return *l - *r;
  }
  return 0;
}

size_t strlen(const char* s) {
  const char* e = s;
  while (*e) e++;
  return (size_t)(e - s);
}

char* strcpy(char* restrict dest, const char* restrict src) {
  char* d = dest;
  while ((*d++ = *src++) != 0) {
  }
  return dest;
}
