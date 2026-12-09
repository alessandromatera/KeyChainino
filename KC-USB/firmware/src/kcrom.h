/*
 * kcrom.h — B + USB's jump into WCH's ROM bootloader 2.30, with our patches
 * to its RAM copy (2026-11-24).
 *
 * Everything here is read off a dump of the chip's ROM bootloader (its flash
 * 0x78000-0x7FFFF, and its RAM image disassembled). When the chip boots into it, the ROM's reset
 * (its flash 0x78000) sets gp 0x200064B0 and sp 0x20006800, copies its flash
 * from 0x94 on to RAM 0x20003800 (its start-up; the start-up then copies its
 * code and data, which follow in flash, to 0x200038F4-0x20005CB7), zeroes its
 * .bss 0x20005CB8-0x2000621C and enters the start-up, 0x20003880, by mret. A
 * jump does the same by hand: 9.25 KB from flash 0x78094 to RAM 0x20003800 (the
 * whole image, 0x24B8 bytes, and a little more: the span the fingerprint
 * KC_ROM_BOOT_SUM in kcboot.h covers), the .bss zeroed, gp, then mret. (The
 * reset's mtvec, CSR 0xBC0 and INTSYSCR are left as they are: the bootloader
 * takes no interrupt.) It first patches the download pin's test (0x20003998:
 * R32_PB_PIN bit 11, PB11, the pin these chips ship with) to answer "held", so
 * the bootloader stays. Then these, each found in the dump:
 *
 *  0. Its own clock. The ROM's start-up (0x20003880 in the copy) turns the
 *     PLL on, runs the core at 48 MHz (R16_CLK_SYS_CFG 0x4A, R8_FLASH_CFG 3)
 *     and calls a routine that copies its code and data from 0x188, then
 *     main. A jump straight into main would leave it at our 16 MHz.
 *     Patched: the copy routine's call is two nops (after a jump 0x188 is our
 *     flash: the jump copies from 0x78094 itself) and the jump enters the
 *     start-up, which switches the clock from RAM, exactly as the ROM does on
 *     its own. Our clockInit() (chip.h) already powers the PLL (RB_PLL_PWR_EN), so
 *     WCH's wait for it is skipped.
 *  1. It stays while USB powers the board. Its window is a byte counter
 *     (0x20005CCE) that every request sets back to 0 and every TMR0 period
 *     adds one to; past 249 it leaves (a software reset). A period is
 *     1,920,000 cycles until IDENTIFY, 11,520,000 after (40 ms / 240 ms at
 *     its 48 MHz: ~10 s / ~1 min; 3x that at our 16 MHz). Patched at the tick
 *     (0x2000533E): while PB12 (VBUS sense) is high the counter goes back
 *     to 0; once VBUS has been high and goes low, the counter jumps to 247,
 *     so it leaves within four periods. VBUS never seen high: the ROM's own
 *     count, as before.
 *  2. The real UID. Its flash routine (0x2000545A) refuses every address
 *     from 0x78000 up unless R8_GLOB_CFG_INFO's RB_BOOT_LOADER bit says the
 *     chip booted into it, which a jump can't set (the bit is read-only), so
 *     READ_CONFIG's UID (0x7F018) came back zero. Patched: that one read is
 *     two plain loads, which work after a jump. The UID's byte sum feeds the
 *     key (ISP_KEY reads it from 0x2000601A), so host and chip still agree.
 *     The settings words are left zero on purpose: WRITE_CONFIG erases the
 *     start of the code flash before it tries the info page, which a jumped
 *     bootloader is then refused (0xFE), and zero settings keep
 *     tools/wch_config.py from ever sending it.
 *  3. A request waits until its reply is read. A reply is armed on EP2 IN
 *     while EP2 OUT stays open, so a request sent ahead overwrote a reply not
 *     read yet (7 of 4005 lost at a window of 8, 2026-11-24). Patched: EP2
 *     OUT answers NAK while a reply waits (0x20004A96: TX NAK -> ACK and RX
 *     ACK -> NAK together) and ACK again once it is read (0x20004A26).
 *  4. Left (PA9) stays an input. In USB mode the bootloader also opens UART1,
 *     whose TX is PA9, driven high: pressing Left shorted it to ground through
 *     the button. Patched: PA9's direction store (0x20004DD0) is a nop.
 *  5. No serial ISP in USB mode. Its main loop also polls UART1, whose RX is
 *     PA8 = Right, and a 0x57 byte (one press's bounce can make one) starts
 *     a frame read that waits for every next byte with no timeout: USB, the
 *     tick and patch 1's exit all stop, until more bytes come or the power
 *     goes (with the cell in, the core runs on). Patched: the loop's read of
 *     UART1's LSR (0x20005362) jumps to ANIM (patch 7), which ends with
 *     "li x15,0": no byte ever waiting. The board has no serial port: PA8 and
 *     PA9 are buttons.
 *  6. WRITE_CONFIG (A8) refused, nothing touched. After a jump its settings
 *     words always differ from those read (zeros), so it erased the code
 *     flash from 0 (8 or 64 KB: our bootloader and the games' start) before
 *     trying the settings page, which is then refused (0xFE); and it left the
 *     sent words in its RAM copy, which READ_CONFIG answers from. WCH's own
 *     tools and other flashers can send it. Patched: its first two instructions
 *     (0x2000418C) are "li x8,0xFE" and a jump to the common reply: the same
 *     0xFE, nothing erased, READ_CONFIG still zeros.
 *  7. The rescue light, a breathing bar on the middle row (details at
 *     BAR_FRAMES): the jump floats every matrix line, shows the first frame
 *     and starts SysTick; ANIM, on every pass of the main loop, steps a frame
 *     each 100 ms of SysTick, each 50 ms while the tick (patch 1's hook) has
 *     seen a request since the last one (the counter at 0). A frame stays
 *     while the loop waits on the flash (an erase): the bar pauses, it
 *     doesn't flicker.
 *
 * Every patched place is checked against the instruction 2.30 has there
 * before any is changed; if one differs, only the download pin's patch goes in
 * and the jump enters main at our 16 MHz, past the start-up (whose copy would
 * read our flash). The added code runs from 0x20003400, under the copy:
 * nothing uses that RAM once the bootloader runs (its .bss ends 0x2000621C,
 * its stack is the one it is handed, under 0x20006800).
 * The no-cell rescue (the ROM's own check of B at power-up) runs the ROM as
 * it is: none of this applies there.
 */
#ifndef KC_KCROM_H
#define KC_KCROM_H

#include <stddef.h>
#include <stdint.h>

#include "board.h"  // LINE_PINS: the rescue light's frames are the build's own pins

namespace kcrom {

/* ---- RV32 encoders (only what the patches use) ---- */
constexpr uint32_t X0 = 0, X1 = 1, X2 = 2, X8 = 8, X9 = 9, X10 = 10, X11 = 11, X12 = 12, X13 = 13, X14 = 14,
                   X15 = 15, X18 = 18, X23 = 23, X25 = 25;
constexpr uint32_t iType(uint32_t op, uint32_t f3, uint32_t rd, uint32_t rs1, int32_t imm) {
  return ((uint32_t)imm & 0xFFFu) << 20 | rs1 << 15 | f3 << 12 | rd << 7 | op;
}
constexpr uint32_t sType(uint32_t f3, uint32_t rs1, uint32_t rs2, int32_t imm) {
  return (((uint32_t)imm >> 5) & 0x7Fu) << 25 | rs2 << 20 | rs1 << 15 | f3 << 12 | ((uint32_t)imm & 0x1Fu) << 7 | 0x23u;
}
constexpr uint32_t bType(uint32_t f3, uint32_t rs1, uint32_t rs2, int32_t off) {
  return (((uint32_t)off >> 12) & 1u) << 31 | (((uint32_t)off >> 5) & 0x3Fu) << 25 | rs2 << 20 | rs1 << 15 | f3 << 12 |
         (((uint32_t)off >> 1) & 0xFu) << 8 | (((uint32_t)off >> 11) & 1u) << 7 | 0x63u;
}
constexpr uint32_t rType(uint32_t f7, uint32_t f3, uint32_t rd, uint32_t rs1, uint32_t rs2) {
  return f7 << 25 | rs2 << 20 | rs1 << 15 | f3 << 12 | rd << 7 | 0x33u;
}
constexpr uint32_t add(uint32_t rd, uint32_t a, uint32_t b) { return rType(0, 0, rd, a, b); }
constexpr uint32_t sub(uint32_t rd, uint32_t a, uint32_t b) { return rType(0x20, 0, rd, a, b); }
constexpr uint32_t srl(uint32_t rd, uint32_t a, uint32_t b) { return rType(0, 5, rd, a, b); }
constexpr uint32_t or_(uint32_t rd, uint32_t a, uint32_t b) { return rType(0, 6, rd, a, b); }
constexpr uint32_t and_(uint32_t rd, uint32_t a, uint32_t b) { return rType(0, 7, rd, a, b); }
constexpr uint32_t lw(uint32_t rd, uint32_t rs1, int32_t imm) { return iType(0x03, 2, rd, rs1, imm); }
constexpr uint32_t lbu(uint32_t rd, uint32_t rs1, int32_t imm) { return iType(0x03, 4, rd, rs1, imm); }
constexpr uint32_t sb(uint32_t rs2, uint32_t rs1, int32_t imm) { return sType(0, rs1, rs2, imm); }
constexpr uint32_t sw(uint32_t rs2, uint32_t rs1, int32_t imm) { return sType(2, rs1, rs2, imm); }
constexpr uint32_t addi(uint32_t rd, uint32_t rs1, int32_t imm) { return iType(0x13, 0, rd, rs1, imm); }
constexpr uint32_t xori(uint32_t rd, uint32_t rs1, int32_t imm) { return iType(0x13, 4, rd, rs1, imm); }
constexpr uint32_t ori(uint32_t rd, uint32_t rs1, int32_t imm) { return iType(0x13, 6, rd, rs1, imm); }
constexpr uint32_t sltiu(uint32_t rd, uint32_t rs1, int32_t imm) { return iType(0x13, 3, rd, rs1, imm); }
constexpr uint32_t slli(uint32_t rd, uint32_t rs1, uint32_t sh) { return iType(0x13, 1, rd, rs1, (int32_t)sh); }
constexpr uint32_t andi(uint32_t rd, uint32_t rs1, int32_t imm) { return iType(0x13, 7, rd, rs1, imm); }
constexpr uint32_t srli(uint32_t rd, uint32_t rs1, uint32_t sh) { return iType(0x13, 5, rd, rs1, (int32_t)sh); }
constexpr uint32_t beq(uint32_t a, uint32_t b, int32_t off) { return bType(0, a, b, off); }
constexpr uint32_t bne(uint32_t a, uint32_t b, int32_t off) { return bType(1, a, b, off); }
constexpr uint32_t blt(uint32_t a, uint32_t b, int32_t off) { return bType(4, a, b, off); }
constexpr uint32_t bltu(uint32_t a, uint32_t b, int32_t off) { return bType(6, a, b, off); }
constexpr uint32_t bgeu(uint32_t a, uint32_t b, int32_t off) { return bType(7, a, b, off); }
constexpr uint32_t jalr(uint32_t rd, uint32_t rs1, int32_t imm) { return iType(0x67, 0, rd, rs1, imm); }
constexpr uint32_t NOP = addi(X0, X0, 0);
constexpr uint32_t jal(uint32_t rd, int32_t off) {
  return (((uint32_t)off >> 20) & 1u) << 31 | (((uint32_t)off >> 1) & 0x3FFu) << 21 | (((uint32_t)off >> 11) & 1u) << 20 |
         (((uint32_t)off >> 12) & 0xFFu) << 12 | rd << 7 | 0x6Fu;
}
constexpr uint32_t hi(uint32_t a) { return (a + 0x800u) & 0xFFFFF000u; }  // lui's part of an address
constexpr int32_t lo(uint32_t a) { return (int32_t)(a - hi(a)); }        // the 12-bit rest, signed
constexpr uint32_t lui(uint32_t rd, uint32_t a) { return hi(a) | rd << 7 | 0x37u; }
constexpr uint32_t auipc(uint32_t rd, uint32_t upper) { return (upper & 0xFFFFF000u) | rd << 7 | 0x17u; }

/* ---- WCH's bootloader 2.30 in RAM (its reset's, read off the dump) ---- */
constexpr uint32_t ROM_COPY_FROM = 0x78094, ROM_RAM = 0x20003800, ROM_SIZE = 0x2500;  // also the fingerprint's span
constexpr uint32_t ROM_BSS = 0x20005CB8, ROM_BSS_SIZE = 0x564;
constexpr uint32_t ROM_GP = 0x200064B0, ROM_MAIN = 0x20004E8A;
constexpr uint32_t ROM_START = 0x20003880;     // its start-up: PLL, 48 MHz, flash timing; copy call; main
constexpr uint32_t AT_COPY_CALL = 0x200038E2;  // auipc ra,0 / jalr ra,-178(ra): copies code + data from 0x188
constexpr uint32_t AT_MAIN_CALL = AT_COPY_CALL + 8;  // auipc ra,1 / jalr ra,1440(ra): main (checked, kept)
constexpr uint32_t BUTTON_CHECK = 0x200039A2;  // the download pin's test (PB11): andi a0,a0,1 -> li a0,1
constexpr int32_t WINDOW = -818;               // the counter, 0x20005CCE, off x18 = 0x20006000
constexpr uint32_t AT_TICK = 0x2000533E;       // lbu x15,WINDOW(x18), in the main loop's TMR0 tick
constexpr uint32_t AFTER_TICK = AT_TICK + 4;
constexpr uint32_t AT_UID_CALL = 0x20004434;   // auipc ra / jalr: the flash routine, code 12, 0x7F018, 8 bytes
constexpr uint32_t AT_EP2_OUT = 0x20004A96;    // andi x15,x15,0xFC: EP2 TX -> ACK after a request
constexpr uint32_t AT_EP2_IN = 0x20004A26;     // andi x15,x15,0xFC (then ori 2): EP2 TX -> NAK after a reply
constexpr uint32_t AT_PA9_DIR = 0x20004DD0;    // sw x15,160(x14): R32_PA_DIR |= PA9 (UART1 TX)
constexpr uint32_t AT_UART1_POLL = 0x20005362; // lbu x15,1029(x23): R8_UART1_LSR, in the main loop
constexpr uint32_t AT_WRITE_CONFIG = 0x2000418C;  // A8's handler: addi x15,x9,248 ; lbu x15,3(x15)
constexpr uint32_t REPLY = 0x20003BD0;         // the handlers' common reply: status = x8 (x9, x18, x20 set)
constexpr int32_t REFUSED = 0xFE;              // the status the settings page's refusal gives after a jump

/* ---- our code, at PATCH_RAM (under the copy: 1 KB nothing uses once the bootloader runs) ---- */
constexpr uint32_t PATCH_RAM = 0x20003400;
constexpr uint32_t PB_PIN = 0x400010C4;  // R32_PB_PIN
constexpr uint32_t VBUS_BIT = 12;        // PB12, PIN_VBUS_SENSE (board.h)
constexpr uint32_t PA_DIR = 0x400010A0, PB_DIR = 0x400010C0;  // then PIN, OUT, CLR, PU, PD_DRV, a word each
constexpr uint32_t GPIO = 0x40001000;
constexpr uint32_t SYSTICK = 0xE000F000, SYSTICK_CNTL = SYSTICK + 8;  // CTLR, SR, CNTL, CNTH
constexpr uint32_t TICK = 0, VBUS = 4, UID = 21, ANIM = 27, CODE_WORDS = 82;  // word indexes
constexpr uint32_t at(uint32_t word) { return PATCH_RAM + 4 * word; }
constexpr int32_t to(uint32_t from, uint32_t target) { return (int32_t)(target - from); }

/* ---- the rescue light (patch 7): a breathing bar on the middle row ----
   The matrix is charlieplexed with no resistors, and WCH's bootloader has no
   interrupts to scan it from, so every frame is static: one cathode low (row
   6 = line L6 = PA15), the anodes of the lit columns high,
   every other line floating, all at the 5 mA drive class (the cathode's ~10
   mA shared by the lit LEDs). The bar grows from the two middle LEDs to the
   whole row and back, a step every 100 ms,
   every 50 ms while a tool talks. */
constexpr uint32_t LINES_A = 0xFC30, LINES_B = 0x8000D1;  // the 13 matrix lines (board.h LINE_MASK_*)
constexpr uint32_t BAR_CATHODE = 6, LIGHT_CATHODE = 1u << 15;  // L6, PA15 (hw_ch592.cpp checks)
constexpr unsigned BAR_FRAMES = 10;
constexpr uint8_t BAR_HALF[BAR_FRAMES] = {1, 2, 3, 4, 5, 6, 5, 4, 3, 2};  // half the lit columns
constexpr uint32_t STEP_TICKS = 600000;  // 100 ms of SysTick at HCLK / 8 = 6 MHz (the copy's 48 MHz)
/* Row 6's LED in column c (display.cpp LED_MAP: LED x*12+y has anode x+1 for y <= x, else x; the board's
   column is x, its row y): anode L(c) left of L6, L(c+1) from column 6 on. test_kcrom.cpp checks. */
constexpr uint32_t barAnode(uint32_t col) { return col < BAR_CATHODE ? col : col + 1; }

struct Frame {
  uint32_t a, b;  // the lit columns' anodes on PA, PB
};
/* After the code, at STATE; its offsets are in the ANIM code below (static_asserts). */
struct State {
  uint32_t next;                   // +0  SysTick's low word at the next step
  uint8_t frame, busy, seen, pad;  // +4  the frame shown; a request since the last tick; VBUS seen
  uint32_t step;                   // +8  STEP_TICKS
  uint32_t notA, cathA, notB;      // +12 ~LINES_A, the cathode, ~LINES_B
  Frame frames[BAR_FRAMES];        // +24
};
static_assert(offsetof(State, frame) == 4 && offsetof(State, busy) == 5 && offsetof(State, seen) == 6 &&
                  offsetof(State, step) == 8 && offsetof(State, notA) == 12 && offsetof(State, cathA) == 16 &&
                  offsetof(State, notB) == 20 && offsetof(State, frames) == 24 && sizeof(Frame) == 8,
              "the ANIM code's offsets");
constexpr uint32_t STATE = at(CODE_WORDS);
constexpr uint32_t BUSY = STATE + 5, SEEN = STATE + 6;
static_assert(STATE + sizeof(State) <= 0x20003800, "under the copy");

constexpr State stateFor(const uint32_t (&pins)[N_LINES]) {
  State st{};
  st.next = STEP_TICKS;  // the jump adds SysTick's count
  st.step = STEP_TICKS;
  st.notA = ~LINES_A;
  st.cathA = LIGHT_CATHODE;
  st.notB = ~LINES_B;
  for (unsigned f = 0; f < BAR_FRAMES; f++)
    for (uint32_t col = 6 - BAR_HALF[f]; col < 6u + BAR_HALF[f]; col++) {
      const uint32_t p = pins[barAnode(col)];
      if (p & 0x80000000u)
        st.frames[f].b |= 1u << (p & 31u);
      else
        st.frames[f].a |= 1u << (p & 31u);
    }
  return st;
}
constexpr uint32_t BUILD_PINS[N_LINES] = LINE_PINS;

/* The tables stay in flash (.rodata), never .srodata/.data, which live in RAM
   that the jump's copy overwrites before it is done with them. */
#ifdef KC_HOST
#define KCROM_FLASH
#else
#define KCROM_FLASH __attribute__((section(".rodata.kcrom")))
#endif

KCROM_FLASH constexpr uint32_t CODE[CODE_WORDS] = {
    /* TICK: replaces "lbu x15,WINDOW(x18)"; x14, x15 free; x25 == 1. First the light's busy flag: every tick
       leaves the counter at 1 (patch 1 sets 0, the ROM adds one) and every request sets it to 0. */
    lbu(X15, X18, WINDOW),                     // 0
    sltiu(X15, X15, 1),                        // 1  0 here = a request since the last tick
    lui(X14, BUSY),                            // 2
    sb(X15, X14, lo(BUSY)),                    // 3
    /* VBUS (patch 1) */
    lui(X15, PB_PIN),                          // 4
    lw(X15, X15, lo(PB_PIN)),                  // 5  R32_PB_PIN
    srli(X15, X15, VBUS_BIT),                  // 6
    andi(X15, X15, 1),                         // 7
    lui(X14, SEEN),                            // 8
    beq(X15, X0, to(at(9), at(13))),           // 9  no VBUS: to LOW
    sb(X25, X14, lo(SEEN)),                    // 10 VBUS seen
    sb(X0, X18, WINDOW),                       // 11 the window starts over
    jal(X0, to(at(12), at(19))),               // 12 to DONE
    lbu(X14, X14, lo(SEEN)),                   // 13 LOW
    beq(X14, X0, to(at(14), at(19))),          // 14 never seen: the ROM's own count
    lbu(X15, X18, WINDOW),                     // 15
    addi(X14, X0, 247),                        // 16
    bgeu(X15, X14, to(at(17), at(19))),        // 17 already counting out
    sb(X14, X18, WINDOW),                      // 18 USB gone: four periods left
    lbu(X15, X18, WINDOW),                     // 19 DONE: the instruction replaced
    jal(X0, to(at(20), AFTER_TICK)),           // 20
    /* UID: called with a1 = 0x7F018, a2 = the buffer (word aligned), a3 = 8 */
    lw(X15, X11, 0),                           // 21
    sw(X15, X12, 0),                           // 22
    lw(X15, X11, 4),                           // 23
    sw(X15, X12, 4),                           // 24
    addi(X10, X0, 0),                          // 25 a0 = 0, as the routine's success
    jalr(X0, X1, 0),                           // 26 ret
    /* ANIM: replaces the main loop's read of UART1's LSR (patch 5): every pass of the loop. x14, x15 free;
       x10-x13 kept on the stack. A step is due once SysTick passes `next` (a signed difference: it wraps). */
    addi(X2, X2, -16),                         // 27
    sw(X10, X2, 0),                            // 28
    sw(X11, X2, 4),                            // 29
    sw(X12, X2, 8),                            // 30
    sw(X13, X2, 12),                           // 31
    lui(X10, STATE),                           // 32
    addi(X10, X10, lo(STATE)),                 // 33 x10 = the state
    lui(X11, SYSTICK_CNTL),                    // 34
    lw(X11, X11, lo(SYSTICK_CNTL)),            // 35 now
    lw(X12, X10, 0),                           // 36 next
    sub(X13, X11, X12),                        // 37
    blt(X13, X0, to(at(38), at(75))),          // 38 not yet: to OUT
    lbu(X13, X10, 5),                          // 39 busy
    lw(X12, X10, 8),                           // 40
    srl(X12, X12, X13),                        // 41 the step, halved while busy
    add(X12, X11, X12),                        // 42
    sw(X12, X10, 0),                           // 43 next = now + step
    lbu(X13, X10, 4),                          // 44
    addi(X13, X13, 1),                         // 45
    addi(X12, X0, BAR_FRAMES),                 // 46
    bltu(X13, X12, to(at(47), at(49))),        // 47
    addi(X13, X0, 0),                          // 48 the last frame: back to the first
    sb(X13, X10, 4),                           // 49
    slli(X13, X13, 3),                         // 50
    add(X13, X13, X10),                        // 51
    lw(X14, X13, 24),                          // 52 the frame's PA anodes
    lw(X15, X13, 28),                          // 53 its PB anodes
    lui(X11, GPIO),                            // 54
    lw(X12, X10, 12),                          // 55 ~LINES_A
    lw(X13, X11, 0xA8),                        // 56 R32_PA_OUT: the anodes high, the other lines low
    and_(X13, X13, X12),                       // 57
    or_(X13, X13, X14),                        // 58
    sw(X13, X11, 0xA8),                        // 59
    lw(X13, X11, 0xA0),                        // 60 R32_PA_DIR: the anodes and the cathode out, the rest in
    and_(X13, X13, X12),                       // 61
    or_(X13, X13, X14),                        // 62
    lw(X12, X10, 16),                          // 63 the cathode
    or_(X13, X13, X12),                        // 64
    sw(X13, X11, 0xA0),                        // 65
    lw(X12, X10, 20),                          // 66 ~LINES_B
    lw(X13, X11, 0xC8),                        // 67 R32_PB_OUT
    and_(X13, X13, X12),                       // 68
    or_(X13, X13, X15),                        // 69
    sw(X13, X11, 0xC8),                        // 70
    lw(X13, X11, 0xC0),                        // 71 R32_PB_DIR
    and_(X13, X13, X12),                       // 72
    or_(X13, X13, X15),                        // 73
    sw(X13, X11, 0xC0),                        // 74
    lw(X10, X2, 0),                            // 75 OUT
    lw(X11, X2, 4),                            // 76
    lw(X12, X2, 8),                            // 77
    lw(X13, X2, 12),                           // 78
    addi(X2, X2, 16),                          // 79
    addi(X15, X0, 0),                          // 80 the read replaced: no byte waiting
    jal(X0, to(at(81), AT_UART1_POLL + 4)),    // 81
};
static_assert(sizeof(CODE) == 4 * CODE_WORDS, "CODE_WORDS");
KCROM_FLASH constexpr State STATE0 = stateFor(BUILD_PINS);

/* One patched place: the 32-bit instruction 2.30 has there, and ours. */
struct Patch {
  uint32_t at, was, now;
};
KCROM_FLASH constexpr Patch PATCHES[] = {
    {AT_TICK, lbu(X15, X18, WINDOW), jal(X0, to(AT_TICK, at(TICK)))},
    {AT_UID_CALL, auipc(X1, 0x1000), jal(X1, to(AT_UID_CALL, at(UID)))},
    {AT_UID_CALL + 4, jalr(X1, X1, 38), NOP},
    {AT_EP2_OUT, andi(X15, X15, 0xFC), xori(X15, X15, 0x0A)},
    {AT_EP2_IN, andi(X15, X15, 0xFC), andi(X15, X15, 0xF0)},
    {AT_PA9_DIR, sw(X15, X14, 160), NOP},
    {AT_COPY_CALL, auipc(X1, 0), NOP},
    {AT_COPY_CALL + 4, jalr(X1, X1, -178), NOP},
    {AT_UART1_POLL, lbu(X15, X23, 1029), jal(X0, to(AT_UART1_POLL, at(ANIM)))},
    {AT_WRITE_CONFIG, addi(X15, X9, 248), addi(X8, X0, REFUSED)},
    {AT_WRITE_CONFIG + 4, lbu(X15, X15, 3), jal(X0, to(AT_WRITE_CONFIG + 4, REPLY))},
};
constexpr unsigned PATCH_COUNT = sizeof(PATCHES) / sizeof(PATCHES[0]);

/* The RAM copy is 16-bit aligned only (compressed code): halves, low first. */
inline uint32_t read32(const volatile uint16_t* h) { return h[0] | (uint32_t)h[1] << 16; }
inline void write32(volatile uint16_t* h, uint32_t v) {
  h[0] = (uint16_t)v;
  h[1] = (uint16_t)(v >> 16);
}

/* Do the 2.30 instructions sit where the patches expect them? `copy` maps an
   address of the RAM copy to the halfword it is copied from (the ROM in
   flash, or a test's buffer). */
template <class Map>
bool patchesFit(Map copy) {
  for (unsigned i = 0; i < PATCH_COUNT; i++)
    if (read32(copy(PATCHES[i].at)) != PATCHES[i].was) return false;
  return read32(copy(AT_MAIN_CALL)) == auipc(X1, 0x1000) &&    // the start-up goes on into main
         read32(copy(AT_MAIN_CALL + 4)) == jalr(X1, X1, (int32_t)(ROM_MAIN - AT_MAIN_CALL - 0x1000)) &&
         read32(copy(BUTTON_CHECK - 2)) == 0x8905812Du;  // srli a0,a0,11 ; andi a0,a0,1
}

template <class Map>
void applyPatches(Map ram) {
  for (unsigned i = 0; i < PATCH_COUNT; i++) write32(ram(PATCHES[i].at), PATCHES[i].now);
}

#ifndef KC_HOST
/* The jump (the games' hw::enterRomBootloader(), the bootloader's
   bootrom::enter()): call it with interrupts and the watchdog off, after the
   fingerprint check. Never returns. In flash, inlined: it overwrites RAM from
   0x20003400 (our code) and 0x20003800 to 0x2000621C (the copy, its .bss), so
   no code or data of the caller may live there by then. */
[[noreturn]] inline __attribute__((always_inline)) void jump() {
  auto rom = [](uint32_t a) { return (const volatile uint16_t*)(a - ROM_RAM + ROM_COPY_FROM); };
  auto ram = [](uint32_t a) { return (volatile uint16_t*)a; };
  const bool ours = patchesFit(rom);  // read off the ROM, before any RAM changes
  volatile uint32_t* dst = (volatile uint32_t*)ROM_RAM;
  const volatile uint32_t* src = (const volatile uint32_t*)ROM_COPY_FROM;
  for (uint32_t i = 0; i < ROM_SIZE / 4; i++) dst[i] = src[i];
  *(volatile uint16_t*)BUTTON_CHECK = 0x4505;  // li a0,1: the download pin reads as held
  volatile uint32_t* systick = (volatile uint32_t*)SYSTICK;
  systick[0] = 1;  // CTLR: counting at HCLK / 8, no interrupt (the ROM has none), the bar's clock
  if (ours) {
    volatile uint32_t* code = (volatile uint32_t*)PATCH_RAM;
    for (uint32_t i = 0; i < CODE_WORDS; i++) code[i] = CODE[i];
    const uint32_t* st = (const uint32_t*)&STATE0;
    for (uint32_t i = 0; i < sizeof(State) / 4; i++) code[CODE_WORDS + i] = st[i];
    code[CODE_WORDS] += systick[2];  // the first step: STEP_TICKS from now
    applyPatches(ram);
  }
  volatile uint32_t* bss = (volatile uint32_t*)ROM_BSS;
  for (uint32_t i = 0; i < ROM_BSS_SIZE / 4; i++) bss[i] = 0;
  /* The rescue light: every matrix line floats (no pull-up; no pull-down, which on an input PD_DRV is, and the
     matrix's 20 mA drive left set), then the bar's first frame lights at the 5 mA drive class (no resistors
     on the matrix: the pins' own limit, ~10 mA through the cathode). ANIM (patch 5's hook) steps it; the ROM
     touches none of these pins. Without the patches (another bootloader build) the frame just stays. */
  volatile uint32_t* pa = (volatile uint32_t*)PA_DIR;
  volatile uint32_t* pb = (volatile uint32_t*)PB_DIR;
  pa[0] &= ~LINES_A;  // DIR: inputs
  pb[0] &= ~LINES_B;
  pa[4] &= ~LINES_A;  // PU
  pb[4] &= ~LINES_B;
  pa[5] &= ~LINES_A;  // PD_DRV
  pb[5] &= ~LINES_B;
  pa[2] = (pa[2] & ~LINES_A) | STATE0.frames[0].a;  // OUT, then DIR
  pb[2] = (pb[2] & ~LINES_B) | STATE0.frames[0].b;
  pa[0] |= STATE0.frames[0].a | LIGHT_CATHODE;
  pb[0] |= STATE0.frames[0].b;
  const uint32_t entry = ours ? ROM_START : ROM_MAIN;  // patched: its own start-up (48 MHz), then main
  asm volatile(
      ".option arch, +zicsr\n"
      "csrw mepc, %1\n"
      "li gp, %0\n"
      "mret\n" ::"i"(ROM_GP),
      "r"(entry));
  __builtin_unreachable();
}
#endif

}  // namespace kcrom

#endif
