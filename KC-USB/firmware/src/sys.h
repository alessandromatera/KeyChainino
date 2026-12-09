/*
 * sys.h — time, randomness and a few helpers every module uses (the
 * Arduino calls the 144 multigame was written against; no Arduino core
 * is linked): millis()/micros()/delay() from SysTick, avr-libc's random()
 * so the games' random sequences match the KC144's, utoa(), and the
 * PROGMEM names.
 *
 * Flash is memory-mapped on RISC-V, so PROGMEM is empty and pgm_read_*
 * are plain reads. Pointers are 32-bit here: a table of pointers must be
 * read with pgm_read_ptr, never pgm_read_word (16 bits on purpose, as on
 * AVR). Build with -fsigned-char: AVR's char is signed, RISC-V's isn't.
 */
#ifndef KC_SYS_H
#define KC_SYS_H

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define PROGMEM
#define PSTR(s) (s)
#define pgm_read_byte(p) (*(const uint8_t*)(p))
#define pgm_read_word(p) (*(const uint16_t*)(p))
#define pgm_read_dword(p) (*(const uint32_t*)(p))
#define pgm_read_ptr(p) (*(const void* const*)(p))
#define memcpy_P memcpy
#define strlen_P strlen

/* Code that runs from RAM (.highcode, copied there at start-up). On the chip
   flash is slow: 8.2 cycles a 32-bit word and 26 more a taken branch, RAM about
   one an instruction ("Flash and RAM"). So what runs at every pass of
   the main loop, in every pixel of a redraw or in an interrupt lives in RAM.
   noinline: inlined into a caller in flash, it would run from flash. The
   host tests have no such thing. */
#ifdef KC_HOST
#define KC_RAM
#elif defined(KC_STOCK_FILE)  // a stock game's file (stockgames/): its hot code lies in the file and the system copies it to RAM (kcabi.h, KC_CODE_*)
#define KC_RAM __attribute__((section(".kcram"), noinline))
#else
#define KC_RAM __attribute__((section(".highcode"), noinline))
#endif

uint32_t millis();
uint32_t micros();
void delay(uint32_t ms);
void delayMicroseconds(uint32_t us);

/* avr-libc's random(): Park–Miller "minimal standard", same distribution
   as the original firmware. */
long random(long howbig);
long random(long howsmall, long howbig);
void randomSeed(unsigned long seed);

extern "C" char* utoa(unsigned value, char* buf, int radix);

template <class T, class L, class H>
inline T constrain(T x, L lo, H hi) {
  return x < (T)lo ? (T)lo : (x > (T)hi ? (T)hi : x);
}
template <class T>
inline T min(T a, T b) { return b < a ? b : a; }
template <class T>
inline T max(T a, T b) { return a < b ? b : a; }

#endif
