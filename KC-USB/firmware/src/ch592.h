/*
 * ch592.h — the CH592's registers and core, as the firmware uses them. CH592 only,
 * and only the names the firmware uses, in the order of the datasheet (datasheets/CH592X_datasheet.md),
 * each block under the section it comes from.
 * The names are WCH's, as the datasheet and WCH's own headers give them; the few the datasheet lacks say so.
 * tools/check_ch592.py compares every address and bit here with the datasheet's tables and the simulator's
 * register map (simulator/src/ch592.mjs).
 *
 * Every change to it is proven: the same images byte for byte where nothing should change
 * (tools/image_shas.sh), measured where something should (NOTES).
 *
 * Included through chip.h, never directly. The host tests include it too (test/host_chip.h): they define
 * CH592_R8/16/32 first, which puts every register in memory of their own, and KC_HOST leaves out the
 * core's instructions (the PFIC's writes, interrupts on and off, WFI), which the tests fake.
 *
 * The radio's registers (the end of the file) are the one block the datasheet doesn't describe: named
 * by us, from what our driver (src/radio_phy.cpp) does with them.
 */
#ifndef KC_CH592_H
#define KC_CH592_H

#include <stdint.h>

#ifndef CH592_R8  /* a register at its address; the host tests' own first (test/host_chip.h) */
#define CH592_R8(a) (*((volatile uint8_t *)(a)))
#define CH592_R16(a) (*((volatile uint16_t *)(a)))
#define CH592_R32(a) (*((volatile uint32_t *)(a)))
#endif
/* A field of a register block at the offset the datasheet gives (the comments in each struct are checked
   by tools/check_ch592.py against the datasheet's tables; these make the compiler hold the struct to them). */
#ifdef __cplusplus
#define CH592_LAYOUT(type, field, off) static_assert(__builtin_offsetof(type, field) == (off), #type "." #field)
#else
#define CH592_LAYOUT(type, field, off) _Static_assert(__builtin_offsetof(type, field) == (off), #type "." #field)
#endif

/* ==== 3.3 Interrupt numbers (table 3-1) =============================================================
   The ones the firmware enables; the vector table itself is the start-up's. */
typedef enum IRQn {
  TMR0_IRQn = 16,
  GPIOA_IRQn = 17,
  GPIOB_IRQn = 18,
  LLE_IRQn = 21,  // the radio's link-layer engine (BLEL)
  USB_IRQn = 22,
  TMR1_IRQn = 24,
  RTC_IRQn = 28,
} IRQn_Type;

/* ==== 3.4.1 The interrupt controller (PFIC), at 0xE000E000 ==========================================
   Each array holds one bit per interrupt number: [0] numbers 0-31, [1] 32-63. ISR reads which are
   enabled; a 1 written to IENR enables, to IRER disables, to IPRR clears a pending one (0s do nothing).
   IPRIOR: a byte per interrupt number, its priority (bits 7:4; a larger value is a lower priority: of two
   pending, the smaller value goes first; nothing nests here, start.S). SCTLR bit 2 (SLEEPDEEP): WFI sleeps
   instead of idling. NVIC is its usual name. */
typedef struct {
  volatile uint32_t ISR[8];        // 0x000
  volatile uint32_t IPR[8];        // 0x020
  uint8_t RESERVED0[0x0C0];        // 0x040
  volatile uint32_t IENR[8];       // 0x100
  uint8_t RESERVED1[0x060];        // 0x120
  volatile uint32_t IRER[8];       // 0x180
  uint8_t RESERVED2[0x0E0];        // 0x1A0
  volatile uint32_t IPRR[8];       // 0x280
  uint8_t RESERVED3[0x160];        // 0x2A0
  volatile uint8_t IPRIOR[256];    // 0x400
  uint8_t RESERVED4[0x810];        // 0x500
  volatile uint32_t SCTLR;         // 0xD10
} PFIC_Type;
CH592_LAYOUT(PFIC_Type, IENR, 0x100);
CH592_LAYOUT(PFIC_Type, IRER, 0x180);
CH592_LAYOUT(PFIC_Type, IPRR, 0x280);
CH592_LAYOUT(PFIC_Type, IPRIOR, 0x400);
CH592_LAYOUT(PFIC_Type, SCTLR, 0xD10);
#define PFIC ((PFIC_Type *)((uint32_t)0xE000E000))
#define NVIC PFIC

#ifndef KC_HOST  /* the host tests have their own (test/host_chip.h) */
static inline void NVIC_EnableIRQ(IRQn_Type IRQn) {
  NVIC->IENR[((uint32_t)(IRQn) >> 5)] = (1 << ((uint32_t)(IRQn) & 0x1F));
}
static inline void NVIC_DisableIRQ(IRQn_Type IRQn) {
  NVIC->IRER[((uint32_t)(IRQn) >> 5)] = (1 << ((uint32_t)(IRQn) & 0x1F));
}
static inline void NVIC_ClearPendingIRQ(IRQn_Type IRQn) {
  NVIC->IPRR[((uint32_t)(IRQn) >> 5)] = (1 << ((uint32_t)(IRQn) & 0x1F));
}

/* ---- The core's own registers (mstatus: MIE bit 3, MPIE bit 7) and its sleep -----------------------
   Interrupts on and off: MIE and MPIE together, one instruction each (csrs/csrc, atomic). Always
   inline, so RAM code may use them (a call would land in flash), and a barrier: the compiler moves no
   memory access across them. */
__attribute__((always_inline)) static inline void __enable_irq(void) {
  __asm volatile("csrs mstatus, %0" ::"r"(0x88u) : "memory");
}
__attribute__((always_inline)) static inline void __disable_irq(void) {
  __asm volatile("csrc mstatus, %0" ::"r"(0x88u) : "memory");
}
__attribute__((always_inline)) static inline uint32_t __get_MSTATUS(void) {
  uint32_t m;
  __asm volatile("csrr %0, mstatus" : "=r"(m));
  return m;
}
__attribute__((always_inline)) static inline void __WFI(void) {
  NVIC->SCTLR &= ~(1 << 3);  // WFITOWFE off: WFI waits for an interrupt, not an event
  __asm volatile("wfi");
}
#endif /* !KC_HOST */

/* ==== 3.4.4 The system timer (SysTick), at 0xE000F000 ===============================================
   A 64-bit counter (CNTL low word, CNTH high), here at HCLK/8. */
typedef struct {
  volatile uint32_t CTLR;  // 0x00
  volatile uint32_t SR;    // 0x04
  union {
    struct {
      volatile uint32_t CNTL;  // 0x08
      volatile uint32_t CNTH;  // 0x0C
      volatile uint32_t CMPL;  // 0x10
      volatile uint32_t CMPH;  // 0x14
    };
    struct {
      volatile uint64_t CNT;   // 0x08
      volatile uint64_t CMP;   // 0x10
    };
  };
} SysTick_Type;
CH592_LAYOUT(SysTick_Type, CNTL, 0x08);
CH592_LAYOUT(SysTick_Type, CNTH, 0x0C);
CH592_LAYOUT(SysTick_Type, CMPH, 0x14);
#define SysTick ((SysTick_Type *)((uint32_t)0xE000F000))

/* ==== 4.2-4.3 System control: safe access, watchdog, reset, the flash ROM ===========================
   RWA registers take a write only inside safe access (SYS_SAFE_ACCESS, the end of this file). */
#define R8_SAFE_ACCESS_SIG CH592_R8(0x40001040)  // WO; read: the safe access status
#define SAFE_ACCESS_SIG1 0x57                    // these three: not the datasheet's names (4.2 gives the values)
#define SAFE_ACCESS_SIG2 0xA8
#define SAFE_ACCESS_SIG0 0x00
#define R8_WDOG_COUNT CH592_R8(0x40001043)       // counts Fsys/131072
#define R8_RESET_STATUS CH592_R8(0x40001044)     // RO: the last reset's cause
#define RB_RESET_FLAG 0x07
#define RST_FLAG_WTR 0x02                        // the watchdog (not the datasheet's name: 4.3 gives 010b)
#define R8_GLOB_ROM_CFG R8_RESET_STATUS          // RWA: the same address, written
#define RB_ROM_CTRL_EN 0x20
#define RB_ROM_DATA_WE 0x40
#define RB_ROM_CODE_WE 0xC0
#define R8_GLOB_CFG_INFO CH592_R8(0x40001045)    // RO
#define RB_CFG_RESET_EN 0x04
#define RB_CFG_DEBUG_EN 0x10
#define R8_RST_WDOG_CTRL CH592_R8(0x40001046)    // RWA
#define RB_SOFTWARE_RESET 0x01
#define RB_WDOG_RST_EN 0x02
#define R8_GLOB_RESET_KEEP CH592_R8(0x40001047)  // kept through a reset that isn't a power-on
/* The flash controller (4.3's table; its use is "refer to subprograms", 4.4: boot/flash.cpp). */
#define R32_FLASH_DATA CH592_R32(0x40001800)
#define R8_FLASH_DATA CH592_R8(0x40001804)
#define R8_FLASH_CTRL CH592_R8(0x40001806)
#define R8_FLASH_CFG CH592_R8(0x40001807)        // RWA

/* ==== 5.2 Power ======================================================================================= */
#define R8_SLP_CLK_OFF1 CH592_R8(0x4000100D)     // RWA
#define RB_SLP_CLK_BLE 0x80
#define R8_SLP_WAKE_CTRL CH592_R8(0x4000100E)    // RWA
#define RB_SLP_RTC_WAKE 0x08
#define RB_SLP_GPIO_WAKE 0x10
#define RB_WAKE_EV_MODE 0x40
#define R8_SLP_POWER_CTRL CH592_R8(0x4000100F)   // RWA
#define RB_RAM_RET_LV 0x40
#define R16_POWER_PLAN CH592_R16(0x40001020)     // RWA
#define RB_PWR_RAM2K 0x02
#define RB_PWR_CORE 0x04
#define RB_PWR_RAM24K 0x10
#define RB_PWR_DCDC_EN 0x0200
#define RB_PWR_DCDC_PRE 0x0400
#define RB_XT_PRE_EN 0x4000
#define RB_PWR_PLAN_EN 0x8000
#define R8_BAT_DET_CTRL CH592_R8(0x40001024)     // RWA

/* ==== 6.3 Clock and RTC ================================================================================ */
#define R32_CLK_SYS_CFG CH592_R32(0x40001008)    // RWA
#define RB_CLK_PLL_DIV 0x1F                      // Fsys = the source / this (2..31; 0 = 32)
#define RB_CLK_SYS_MOD 0xC0
#define RB_CLK_SYS_MOD_CK32M 0x00                // the source: the 32 MHz crystal (not the datasheet's name: 6.3 gives 00b)
#define RB_XT_32M_PWR_EN 0x00040000
#define RB_PLL_PWR_EN 0x00100000
/* Byte 2 of R32_CLK_SYS_CFG (0x40001008), as a byte: WCH's name in its CH58x headers; the
   datasheet and WCH's CH592SFR.h have only the word. Bit 4 is the word's bit 20, RB_PLL_PWR_EN. */
#define R8_HFCK_PWR_CTRL CH592_R8(0x4000100A)    // RWA
#define RB_CLK_PLL_PON 0x10
#define R8_CK32K_CONFIG CH592_R8(0x4000102F)     // RWA
#define RB_CLK_XT32K_PON 0x01
#define RB_CLK_INT32K_PON 0x02
#define RB_CLK_OSC32K_XT 0x04
#define R8_RTC_FLAG_CTRL CH592_R8(0x40001030)
#define RB_RTC_TRIG_CLR 0x20
#define RB_RTC_TRIG_FLAG 0x80
#define R8_RTC_MODE_CTRL CH592_R8(0x40001031)    // RWA
#define RB_RTC_TMR_MODE 0x07
#define RB_RTC_TMR_EN 0x10
#define RB_RTC_TRIG_EN 0x20
#define R32_RTC_TRIG CH592_R32(0x40001034)       // RWA
#define R16_RTC_CNT_32K CH592_R16(0x40001038)
#define R32_RTC_CNT_32K CH592_R32(0x40001038)    // with R16_RTC_CNT_2S as its high half (6.4.3)
#define RTC_MAX_COUNT 0xA8C00000                 // a day at 32768 Hz: where the count wraps (not the datasheet's name)
#define R8_PLL_CONFIG CH592_R8(0x4000104B)       // RWA
#define R8_XT32M_TUNE CH592_R8(0x4000104E)       // RWA
#define RB_XT32M_C_LOAD 0x70

/* ==== 7.4 GPIO ======================================================================================== */
#define R16_PIN_ANALOG_IE CH592_R16(0x4000101A)
#define RB_UDP_PU_EN 0x40                       // D+'s pull-up (WCH's headers: RB_PIN_USB_DP_PU)
#define RB_PIN_USB_IE 0x80
#define R16_PA_INT_EN CH592_R16(0x40001090)
#define R16_PB_INT_EN CH592_R16(0x40001092)
#define R16_PA_INT_MODE CH592_R16(0x40001094)
#define R16_PB_INT_MODE CH592_R16(0x40001096)
#define R16_PA_INT_IF CH592_R16(0x4000109C)
#define R16_PB_INT_IF CH592_R16(0x4000109E)
/* CLR and SET (WZ): a 1 clears or sets that bit of OUT, a 0 leaves it. One store changes only the pins
   it names, so it can't undo what an interrupt wrote to the port's other pins, as a read-modify-write of
   OUT can (the scan's lines and the piezo share port B). */
#define R32_PA_DIR CH592_R32(0x400010A0)
#define R32_PA_PIN CH592_R32(0x400010A4)
#define R32_PA_OUT CH592_R32(0x400010A8)
#define R32_PA_CLR CH592_R32(0x400010AC)
#define R32_PA_PU CH592_R32(0x400010B0)
#define R32_PA_PD_DRV CH592_R32(0x400010B4)
#define R32_PA_SET CH592_R32(0x400010B8)
#define R32_PB_DIR CH592_R32(0x400010C0)
#define R32_PB_PIN CH592_R32(0x400010C4)
#define R32_PB_OUT CH592_R32(0x400010C8)
#define R32_PB_CLR CH592_R32(0x400010CC)
#define R32_PB_PU CH592_R32(0x400010D0)
#define R32_PB_PD_DRV CH592_R32(0x400010D4)
#define R32_PB_SET CH592_R32(0x400010D8)
/* A pin as the firmware names it: PAx = x, PBx = PB | x (chip.h's PIN_IS_B and PIN_BIT read them). */
#define PB (0x80000000)
#define PA4 (4)
#define PA5 (5)
#define PA6 (6)
#define PA7 (7)
#define PA8 (8)
#define PA9 (9)
#define PA10 (10)
#define PA11 (11)
#define PA12 (12)
#define PA13 (13)
#define PA14 (14)
#define PA15 (15)
#define PB0 (PB | 0)
#define PB4 (PB | 4)
#define PB6 (PB | 6)
#define PB7 (PB | 7)
#define PB10 (PB | 10)
#define PB11 (PB | 11)
#define PB12 (PB | 12)
#define PB13 (PB | 13)
#define PB14 (PB | 14)
#define PB15 (PB | 15)
#define PB22 (PB | 22)
#define PB23 (PB | 23)

/* ==== 8.2 The timers: TMR0 (the scan) and TMR1 (the sound) ============================================ */
#define R8_TMR0_CTRL_MOD CH592_R8(0x40002000)
#define R8_TMR0_INTER_EN CH592_R8(0x40002002)
#define R8_TMR0_INT_FLAG CH592_R8(0x40002006)
#define R32_TMR0_COUNT CH592_R32(0x40002008)
#define R32_TMR0_CNT_END CH592_R32(0x4000200C)
#define R8_TMR1_CTRL_MOD CH592_R8(0x40002400)
#define R8_TMR1_INTER_EN CH592_R8(0x40002402)
#define R8_TMR1_INT_FLAG CH592_R8(0x40002406)
#define R32_TMR1_COUNT CH592_R32(0x40002408)    // the tree's early edge: how far the sound's count has run
#define R32_TMR1_CNT_END CH592_R32(0x4000240C)
#define RB_TMR_ALL_CLEAR 0x02                    // R8_TMRx_CTRL_MOD
#define RB_TMR_COUNT_EN 0x04
#define RB_TMR_IE_CYC_END 0x01                   // R8_TMRx_INTER_EN
#define RB_TMR_IF_CYC_END 0x01                   // R8_TMRx_INT_FLAG

/* ==== 15.2 The ADC ===================================================================================== */
#define R8_ADC_CHANNEL CH592_R8(0x40001058)
#define R8_ADC_CFG CH592_R8(0x40001059)
#define RB_ADC_POWER_ON 0x01
#define RB_ADC_BUF_EN 0x02
#define R8_ADC_CONVERT CH592_R8(0x4000105A)
#define RB_ADC_START 0x01
#define RB_ADC_PGA_GAIN2 0x02                    // the gain's direction (not the datasheet's name)
#define R16_ADC_DATA CH592_R16(0x4000105C)
#define RB_ADC_DATA 0x0FFF

/* ==== 17.2 The USB controller (device) ================================================================= */
#define R8_USB_CTRL CH592_R8(0x40008000)
#define RB_UC_DMA_EN 0x01
#define RB_UC_CLR_ALL 0x02
#define RB_UC_RESET_SIE 0x04
#define RB_UC_INT_BUSY 0x08
#define RB_UC_DEV_PU_EN 0x20
#define R8_UDEV_CTRL CH592_R8(0x40008001)
#define RB_UD_PORT_EN 0x01
#define R8_USB_INT_EN CH592_R8(0x40008002)
#define RB_UIE_BUS_RST 0x01
#define RB_UIE_TRANSFER 0x02
#define RB_UIE_SUSPEND 0x04
#define R8_USB_DEV_AD CH592_R8(0x40008003)
#define RB_UDA_GP_BIT 0x80
#define R8_USB_INT_FG CH592_R8(0x40008006)
#define RB_UIF_BUS_RST 0x01
#define RB_UIF_TRANSFER 0x02
#define R8_USB_INT_ST CH592_R8(0x40008007)       // RO
#define MASK_UIS_ENDP 0x0F
#define MASK_UIS_TOKEN 0x30
#define UIS_TOKEN_OUT 0x00                       // the token's values: not the datasheet's names
#define UIS_TOKEN_IN 0x20
#define UIS_TOKEN_SETUP 0x30
#define RB_UIS_TOG_OK 0x40
#define RB_UIS_SETUP_ACT 0x80
#define R8_USB_RX_LEN CH592_R8(0x40008008)
#define R8_UEP4_1_MOD CH592_R8(0x4000800C)
#define RB_UEP1_TX_EN 0x40
#define R8_UEP2_3_MOD CH592_R8(0x4000800D)
#define RB_UEP2_RX_EN 0x08
#define RB_UEP3_TX_EN 0x40
#define R16_UEP0_DMA CH592_R16(0x40008010)
#define R16_UEP1_DMA CH592_R16(0x40008014)
#define R16_UEP2_DMA CH592_R16(0x40008018)
#define R16_UEP3_DMA CH592_R16(0x4000801C)
#define R8_UEP0_T_LEN CH592_R8(0x40008020)
#define R8_UEP0_CTRL CH592_R8(0x40008022)
#define R8_UEP1_T_LEN CH592_R8(0x40008024)
#define R8_UEP1_CTRL CH592_R8(0x40008026)
#define R8_UEP2_CTRL CH592_R8(0x4000802A)
#define R8_UEP3_T_LEN CH592_R8(0x4000802C)
#define R8_UEP3_CTRL CH592_R8(0x4000802E)
/* R8_UEPn_CTRL's bits, the same for every endpoint. The handshake's values: not the datasheet's names. */
#define MASK_UEP_T_RES 0x03
#define UEP_T_RES_ACK 0x00
#define UEP_T_RES_NAK 0x02
#define UEP_T_RES_STALL 0x03
#define MASK_UEP_R_RES 0x0C
#define UEP_R_RES_ACK 0x00
#define UEP_R_RES_NAK 0x08
#define UEP_R_RES_STALL 0x0C
#define RB_UEP_T_TOG 0x40
#define RB_UEP_R_TOG 0x80

/* ==== The radio: not in the datasheet ==================================================================
   Three blocks of 32-bit registers, which the datasheet doesn't list (WCH's closed BLE library drives
   them): the baseband (BB, 0x4000C100), the link-layer engine (LL, 0x4000C200, interrupt LLE_IRQn) and
   the RF front end (RF, 0x4000D000). The names are ours, from what src/radio_phy.cpp does with them and
   how the chip answered on our boards; a register we only write a set value to is
   named by its offset. tools/check_ch592.py checks each lies in its block, at the offset its name says;
   the simulator models them in its radio tool (simulator/tools/radio_air.mjs). The BLE block's clock:
   R8_SLP_CLK_OFF1's RB_SLP_CLK_BLE (5.2). */
#define R32_BB_CFG CH592_R32(0x4000C100)        // the channel, the phy, the mode, the sender's enable
#define RB_BB_CHANNEL 0x7F                      // the BLE channel index, 0..39
#define RB_BB_PHY_2M 0x80                       // 2 Mbit/s (0: 1 Mbit/s)
#define RB_BB_MODE 0x0300                       // 0x100 idle; 0x200, with bit 7, while the radio works
#define RB_BB_TX_EN 0x800000                    // set at start-up and before every send
#define R32_BB_CRC_INIT CH592_R32(0x4000C104)   // BLE's CRC preset, 0x555555 for advertising
#define R32_BB_ACCESS CH592_R32(0x4000C108)     // the access address
#define R32_BB_10 CH592_R32(0x4000C110)         // bits 5:0 0x0E at start-up; bits 31:24 0x7F at 1M, 0x78 at 2M
#define R32_BB_18 CH592_R32(0x4000C118)         // bits 9:0 0x132 at 1M, 0x13A at 2M
#define R32_BB_TX_CTRL CH592_R32(0x4000C12C)    // the TX power code in bits 30:25; bits 1:0 cleared before a send
#define R32_BB_RSSI CH592_R32(0x4000C130)       // the last frame's RSSI, dBm, signed, in bits 22:15
#define R32_BB_34 CH592_R32(0x4000C134)         // 0x50 at start-up
#define R32_BB_38 CH592_R32(0x4000C138)         // 0x3FF at start-up
#define R32_BB_3C CH592_R32(0x4000C13C)         // 0x2020C at start-up
#define R32_LL_CMD CH592_R32(0x4000C200)        // write: listen, send or stop; read: what runs
#define RB_LL_RX 0x01
#define RB_LL_TX 0x02
#define RB_LL_STOP 0x08
#define R32_LL_CFG CH592_R32(0x4000C204)
#define RB_LL_AUTO 0x01                         // turn round between sending and listening by itself (unused: off)
#define R32_LL_STATUS CH592_R32(0x4000C208)     // what ended (RB_LL_RX a frame heard, RB_LL_TX a send); a 1 written clears it
#define R32_LL_INT_EN CH592_R32(0x4000C20C)     // the status bits that raise LLE_IRQn
#define R32_LL_MODE CH592_R32(0x4000C250)       // the engine's mode (radio_phy.cpp's MODE_*); bits 10:8 cleared to stop
#define R32_LL_54 CH592_R32(0x4000C254)         // 0 at start-up
#define R32_LL_TIMER CH592_R32(0x4000C264)      // counts down at 2 MHz from what is written, to 0
#define R32_LL_TX_ADDR CH592_R32(0x4000C278)    // where a send's PDU is read from (RAM, word aligned)
#define R32_LL_RX_ADDR CH592_R32(0x4000C27C)    // where a frame heard is written (RAM, word aligned)
#define R32_RF_04 CH592_R32(0x4000D004)         // the tuning's enables
#define R32_RF_08 CH592_R32(0x4000D008)
#define R32_RF_0C CH592_R32(0x4000D00C)
#define R32_RF_28 CH592_R32(0x4000D028)
#define R32_RF_2C CH592_R32(0x4000D02C)
#define R32_RF_TX_TUNE CH592_R32(0x4000D038)    // the TX synthesizer: CO bits 5:0, the channel bits 16:8, GA bits 30:24
#define R32_RF_50 CH592_R32(0x4000D050)         // the RX filter's calibration in bits 4:0
#define R32_RF_58 CH592_R32(0x4000D058)
#define R32_RF_5C CH592_R32(0x4000D05C)         // the power amplifier's range in bits 26:24
#define R32_RF_PLL CH592_R32(0x4000D068)        // bit 24 polled before a send
#define R32_RF_TX_CAL CH592_R32(0x4000D090)     // the TX calibration: CO bits 5:0, done bits 25 and 26
#define R32_RF_TX_CAL_GA CH592_R32(0x4000D094)  // its GA, bits 16:10
#define R32_RF_RX_CAL CH592_R32(0x4000D09C)     // the RX calibration: the filter bits 4:0, bit 8 while it runs
#define R32_RF_CO_TABLE CH592_R32(0x4000D0A0)   // 10 words: CO corrections across the band (a byte each, 40)
#define R32_RF_GA_TABLE CH592_R32(0x4000D0C8)   // 3 words: GA corrections (12 bytes)

/* ==== 4.2 Safe access =====================================================================================
   0x57, 0xA8 open safe access for about 112 cycles (the datasheet's notes, CH592X_datasheet.md); an
   interrupt between them and the write (the scan's TMR0 handler is longer than that) closed it first and
   the write was ignored: on 2026-11-24 the simulator caught watchdogEnable(true) losing its write at a
   start-up, so that run had no watchdog. So SYS_SAFE_ACCESS holds interrupts off for its few
   instructions: mstatus is saved as MIE is cleared and written back after (nothing in between changes
   it). Inline asm only, so it stays in RAM code (KC_RAM). */
#define SYS_SAFE_ACCESS(a)                                                   \
  do {                                                                       \
    uint32_t kc_mstatus_;                                                    \
    __asm__ volatile("csrrci %0, mstatus, 8" : "=r"(kc_mstatus_)::"memory"); \
    SYS_SAFE_ACCESS_IRQ_OFF(a);                                              \
    __asm__ volatile("csrw mstatus, %0" ::"r"(kc_mstatus_) : "memory");     \
  } while (0)
/* The sequence alone, for code that already runs with interrupts off (an interrupt handler: no nesting
   here; deepSleep() outside the moment around its WFI): the masking would only cost RAM there. */
#define SYS_SAFE_ACCESS_IRQ_OFF(a)                \
  do {                                            \
    R8_SAFE_ACCESS_SIG = SAFE_ACCESS_SIG1;        \
    R8_SAFE_ACCESS_SIG = SAFE_ACCESS_SIG2;        \
    __asm__ volatile("nop\nnop");                 \
    {a} R8_SAFE_ACCESS_SIG = SAFE_ACCESS_SIG0;    \
    __asm__ volatile("nop\nnop");                 \
  } while (0)

#endif /* KC_CH592_H */
