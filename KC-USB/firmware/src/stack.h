/*
 * stack.h — how deep the stack has gone (its high-water mark).
 *
 * The RAM above the variables (the end of .bss) is the stack's: it grows
 * down from the top of RAM towards them. paint() fills that free RAM with
 * STACK_PAINT once, first thing at power-on (a watchdog reset paints it
 * again; sleep keeps all the RAM, so the mark carries on through it);
 * room() then finds the lowest word the stack has overwritten since. What
 * was never touched is the margin left: if it ever reaches 0 the stack has
 * run into the variables.
 *
 * Read by the test builds' status lines (the two-player test's `stk` and
 * `room`, the radio test's `I`) and by the simulator, which scans the same
 * RAM up from the ELF's _ebss (simulator/tools/play_check.mjs prints each
 * card's deepest stack; a simulator test checks the room). The host build
 * has no such stack: 0 everywhere.
 */
#ifndef KC_STACK_H
#define KC_STACK_H

#include <stdint.h>

#define STACK_PAINT 0xA5u  // the byte painted (0xA5A5A5A5 a word)

namespace stack {

void paint();      // first thing in main(): paints the free RAM below the stack
uint32_t room();   // bytes above the variables the stack has never reached
uint32_t size();   // all of it: room() + the stack's deepest since paint()

}  // namespace stack

#endif
