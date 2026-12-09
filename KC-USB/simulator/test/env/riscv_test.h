/* Bare-metal environment for riscv-tests on the simulator's core
   (test/riscv-tests.sh). Machine mode only, no trap setup: the test ends
   with ecall, which the runner catches. gp = 1 passes; otherwise gp holds
   (failing test number << 1) | 1. */
#ifndef KC_RISCV_TEST_H
#define KC_RISCV_TEST_H

#define RVTEST_RV32U .macro init; .endm
#define RVTEST_RV64U RVTEST_RV32U
#define RVTEST_RV32UF RVTEST_RV32U
#define TESTNUM gp

#define RVTEST_CODE_BEGIN \
  .section .text.init; .align 6; .globl _start; _start: li TESTNUM, 0; init;
#define RVTEST_CODE_END unimp

#define RVTEST_PASS fence; li TESTNUM, 1; li a7, 93; li a0, 0; ecall
#define RVTEST_FAIL fence; 1: beqz TESTNUM, 1b; sll TESTNUM, TESTNUM, 1; \
  or TESTNUM, TESTNUM, 1; li a7, 93; addi a0, TESTNUM, 0; ecall

#define EXTRA_DATA
#define RVTEST_DATA_BEGIN EXTRA_DATA .align 4; .global begin_signature; begin_signature:
#define RVTEST_DATA_END .align 4; .global end_signature; end_signature:

#endif
