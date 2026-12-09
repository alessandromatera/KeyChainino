/*
 * flashctl.cpp — the flash's commands (flashctl.h), from RAM.
 *
 * The CH592's flash is a SPI NOR behind a small controller, which the datasheet leaves out (4.4: "refer
 * to subprograms"). How it is driven here, as it works on the chip and as the simulator models it
 * (simulator/src/ch592.mjs, "flash controller"):
 *   R8_FLASH_CTRL  bit 0 selects the flash (its chip select), bit 2 is set whenever the controller is
 *                  driven, bit 4 shifts R32_FLASH_DATA's low byte out (the register moves down a byte),
 *                  bit 7 reads 1 while a byte is still moving;
 *   R8_FLASH_DATA  a write sends a byte; a read gives the byte that came back and clocks in the next;
 *   R8_GLOB_ROM_CFG  RB_ROM_CTRL_EN lets the controller be driven at all, RB_ROM_DATA_WE / RB_ROM_CODE_WE
 *                  open an area for erase and program (a safe-access register).
 * Between the CPU's own reads the flash sits in a continuous-read mode: two FFs with it selected end
 * that, and from then on it takes the usual commands: 06 write enable, 05 status (bit 0 busy), 02 page
 * program, 81 page erase, 20 sector erase. Each erase and program is its own write enable, the command,
 * three address bytes (high first), then status reads until busy clears. When the area is closed again,
 * the CPU reads the flash as before.
 *
 * Built into the games (all of src/), the bootloader and the updater (the Makefile); in the host builds
 * there is nothing here (their flash is test/'s model behind hw.h and uf2::Flash).
 */
#ifndef KC_HOST

#include "flashctl.h"

#include "chip.h"

#if KC_BOOTLOADER || KC_UPDATER
#include "leds.h"  // boot/leds.h: the drive's and the updater's matrix, its line due drawn from the waits
#else
#include "display.h"  // the games' scan: its slot due shown from the waits
#endif

#define FLASHCTL_RAM __attribute__((section(".highcode"), noinline, used))
#define FLASHCTL_INLINE static inline __attribute__((always_inline))

namespace flashctl {

namespace {

constexpr uint8_t CTRL_SELECT = 0x01, CTRL_DRIVEN = 0x04, CTRL_SHIFT = 0x10;
constexpr uint8_t CMD_WRITE_ENABLE = 0x06, CMD_STATUS = 0x05, CMD_PROGRAM = 0x02, CMD_MODE_END = 0xFF;
constexpr uint8_t STATUS_BUSY = 0x01;
constexpr uint32_t IRQ_BITS = 0x88;  // mstatus MIE and MPIE, as __disable_irq() clears them
constexpr uint32_t WAIT_TICKS = 2000000u;  // a second of SysTick at HCLK / 8, 2 MHz in every build (chip.h)

/* Called at each status read and after each word programmed: the matrix's scan, whose timer can't
   interrupt now, is done from here. */
FLASHCTL_INLINE void idle() {
  R8_WDOG_COUNT = 0;
#if KC_BOOTLOADER || KC_UPDATER
  leds::service();
#else
  display::service();
#endif
}

FLASHCTL_INLINE bool inRange(uint32_t addr, uint32_t len) {
  if (addr < FLASHCTL_CODE_START || addr >= FLASHCTL_DATA_END || len > FLASHCTL_DATA_END - addr) return false;
  return addr >= FLASHCTL_DATA_START || len <= FLASHCTL_DATA_START - addr;  // one area only
}

/* Inline: the program loop waits on it four times a word (a call there made a whole-image update 1.3% slower). */
FLASHCTL_INLINE void settle() {
  while ((int8_t)R8_FLASH_CTRL < 0) {
  }
}

FLASHCTL_RAM void send(uint8_t b) {
  settle();
  R8_FLASH_DATA = b;
}

FLASHCTL_RAM uint8_t receive() {
  settle();
  return R8_FLASH_DATA;
}

/* The flash selected, a command's first byte on its way. */
FLASHCTL_RAM void select(uint8_t cmd) {
  R8_FLASH_CTRL = 0;
  R8_FLASH_CTRL = CTRL_SELECT | CTRL_DRIVEN;
  asm volatile("nop\nnop");
  R8_FLASH_DATA = cmd;
}

/* The command ends (an erase or program starts in the flash here). */
FLASHCTL_RAM void release() {
  settle();
  R8_FLASH_CTRL = 0;
}

FLASHCTL_RAM uint8_t readStatus() {
  select(CMD_STATUS);
  receive();  // what came back while the command went out
  const uint8_t s = receive();
  release();
  return s;
}

FLASHCTL_RAM void writeEnable() {
  select(CMD_WRITE_ENABLE);
  release();
}

FLASHCTL_RAM void commandAt(uint8_t cmd, uint32_t addr) {
  select(cmd);
  send((uint8_t)(addr >> 16));
  send((uint8_t)(addr >> 8));
  send((uint8_t)addr);
}

/* Interrupts off, addr's area open, the flash out of its read mode. -> what mstatus had, for close(). */
FLASHCTL_RAM uint32_t open(uint32_t addr) {
  uint32_t was;
  asm volatile("csrrc %0, mstatus, %1" : "=r"(was) : "r"(IRQ_BITS) : "memory");
  const uint8_t area = addr >= FLASHCTL_DATA_START ? RB_ROM_DATA_WE : RB_ROM_CODE_WE;
  SYS_SAFE_ACCESS_IRQ_OFF(R8_GLOB_ROM_CFG = RB_ROM_CTRL_EN | area;);
  R8_FLASH_CTRL = CTRL_DRIVEN;
  select(CMD_MODE_END);
  send(CMD_MODE_END);
  release();
  return was;
}

FLASHCTL_RAM void close(uint32_t was) {
  release();
  SYS_SAFE_ACCESS_IRQ_OFF(R8_GLOB_ROM_CFG &= RB_ROM_CTRL_EN;);
  asm volatile("csrs mstatus, %0" ::"r"(was & IRQ_BITS) : "memory");
}

/* Status reads until the flash is done: how many saw it busy, or -1 after a second. */
FLASHCTL_RAM int32_t waitDone() {
  release();
  const uint32_t t0 = SysTick->CNTL;
  int32_t busy = 0;
  while ((uint32_t)(SysTick->CNTL - t0) < WAIT_TICKS) {
    idle();
    if (!(readStatus() & STATUS_BUSY)) return busy;
    busy++;
  }
  return -1;
}

FLASHCTL_RAM int32_t eraseAt(uint32_t addr, uint8_t cmd, uint8_t* status) {
  const uint32_t was = open(addr);
  writeEnable();
  if (status) *status = readStatus();
  commandAt(cmd, addr);
  const int32_t busy = waitDone();
  close(was);
  return busy;
}

FLASHCTL_RAM bool programAt(uint32_t addr, const uint32_t* words, uint32_t n) {
  const uint32_t was = open(addr);
  bool ok = true;
  while (n && ok) {
    writeEnable();
    commandAt(CMD_PROGRAM, addr);  // to the next 256-byte boundary at most: the flash wraps within a page
    do {
      R32_FLASH_DATA = *words++;
      for (uint8_t i = 0; i < 4; i++) {
        settle();
        R8_FLASH_CTRL = CTRL_SELECT | CTRL_DRIVEN | CTRL_SHIFT;
      }
      idle();
      addr += 4;
      n--;
    } while (n && (addr & 0xFF));
    ok = waitDone() >= 0;
  }
  close(was);
  return ok;
}

}  // namespace

/* The checks run before anything is opened, so these two may lie in flash (the RAM is the games'
   scarcest: only what runs while the flash takes commands is there). */
int32_t erase(uint32_t addr, uint8_t cmd, uint8_t* status) {
  const uint32_t size = cmd == SECTOR_ERASE ? 4096u : cmd == PAGE_ERASE ? 256u : 0u;
  if (!size || (addr & (size - 1)) || !inRange(addr, size)) return -1;
  return eraseAt(addr, cmd, status);
}

bool program(uint32_t addr, const uint32_t* words, uint32_t n) {
  if ((addr & 3) || n > (FLASHCTL_DATA_END >> 2) || !inRange(addr, n * 4)) return false;
  return n == 0 || programAt(addr, words, n);
}

}  // namespace flashctl

#endif  // KC_HOST
