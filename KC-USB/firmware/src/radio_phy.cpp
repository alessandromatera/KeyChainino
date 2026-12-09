/*
 * radio_phy.cpp — radio_phy.h on the CH592's radio: our own driver.
 *
 * In the builds with the radio (RADIO=1, the default for the games, and the radio test builds); the factory
 * test and the photo firmware have none. The registers are in ch592.h, at its end: the datasheet doesn't
 * describe the radio, so what is written where, and in which order, is what the radio has been given since
 * the first boards ran (2026-11-12) and has worked with, two boards in a session at 0.1-0.3 % loss
 * .
 *
 * The radio in brief:
 *  - the link-layer engine (LL) runs one operation at a time, a send or a listen, started by a write to
 *    R32_LL_CMD and ended by an interrupt (R32_LL_STATUS: RB_LL_TX the send is out, RB_LL_RX a frame
 *    heard). Its DMA reads the PDU to send from R32_LL_TX_ADDR and writes a frame heard to R32_LL_RX_ADDR:
 *    the PDU (header, length, payload), 3 CRC bytes, then a status byte whose bit 4 is a bad CRC;
 *  - the baseband (BB) holds the channel, the phy and the access address; the RF block the synthesizer,
 *    calibrated once at start-up (tune());
 *  - the engine has a mode (R32_LL_MODE, MODE_* below) that the baseband and RF follow (setMode()).
 *
 * Timing, as the scan needs it ("Timing and the scan"): the scan's interrupt covers another one
 * holding it up by less than SCAN_WAKE_EARLY (25 us), so the radio's interrupt does only what can't wait
 * (acknowledge, the time, the RSSI, keep the frame, point the DMA at the next free slot) and wakes the main
 * loop; rphy_service() does the rest there: listening again after a frame, turning round after a send,
 * the radio idle after a send. Interrupts are held off only round a few RAM writes, never round register
 * work. What runs at every send and listen is in RAM (KC_RAM): from flash, the PLL wait's 202 reads would
 * take twice as long (sys.h).
 *
 * Times are SysTick's low word (HCLK/8: KC_SYSTICK_PER_US a microsecond).
 */
#include "radio_phy.h"

#include <string.h>

#include "chip.h"
#include "sys.h"  // KC_RAM

/* hw_ch592.cpp's: hw::idle() returns at once when set (hw.h, idleFor). */
extern "C" volatile uint8_t hw_idleWake;

namespace {

/* ---- the radio's registers, as the driver drives them ---- */

/* The engine's modes. (The driver before this one also ORed 0x30000 into them, but through a 16-bit
   argument, so the register never got it: the boards have always run on these values.) */
constexpr uint16_t MODE_IDLE = 0x0000, MODE_RX = 0x0158, MODE_TX = 0x0258, MODE_TUNE = 0x0558;
constexpr uint32_t RF_08_ACTIVE = 0x330000;  // R32_RF_08 while the radio works: set with a mode, cleared (but bit 16) with idle
constexpr uint32_t RF_08_IDLE_CLEAR = 0x320000;
constexpr uint32_t LL_MODE_RUN = 0x700;      // R32_LL_MODE bits 10:8, cleared to stop what runs
constexpr uint32_t LL_INT_ALL = 0x1F000F;    // every status bit the engine has raises the interrupt
constexpr uint32_t PLL_READY = 1u << 24;     // R32_RF_PLL: polled before a send (not seen set on the CH592)
constexpr int PLL_POLLS = 200;               // ... the poll's count: 202 reads at most, ~0.4 ms on the chip
constexpr uint32_t TX_CAL_DONE = 3u << 25;   // R32_RF_TX_CAL
constexpr uint32_t RX_CAL_BUSY = 1u << 8;    // R32_RF_RX_CAL
constexpr uint32_t TX_CAL_TIMEOUT = 8000;    // R32_LL_TIMER counts: 4 ms
constexpr uint32_t RX_CAL_TIMEOUT = 100;     // 50 us
constexpr uint8_t ADV_PDU_TYPE = 0x0F;       // the header's PDU type
constexpr uint32_t ADV_CRC_INIT = 0x555555;
constexpr uint8_t FRAME_CRC_BAD = 0x10;      // the status byte after a frame's CRC

/* The mode: the baseband's mode bits and the RF block go with it. */
KC_RAM void setMode(uint16_t mode) {
  if (mode != MODE_IDLE) {
    R32_BB_CFG = (R32_BB_CFG & ~RB_BB_MODE) | 0x200 | RB_BB_PHY_2M;  // the phy bit too: set again after
    R32_RF_08 |= RF_08_ACTIVE;
  } else {
    R32_BB_CFG = (R32_BB_CFG & ~RB_BB_MODE) | 0x100;
    R32_RF_08 &= ~RF_08_IDLE_CLEAR;
  }
  R32_LL_MODE = mode;
}

/* The engine idle, and whatever ran stopped. */
KC_RAM void halt() {
  setMode(MODE_IDLE);
  if (R32_LL_CMD & (RB_LL_RX | RB_LL_TX)) {
    R32_LL_MODE &= ~LL_MODE_RUN;
    R32_LL_CMD |= RB_LL_STOP;
  }
}

/* always_inline: from RAM code only, and a call would land in flash. */
__attribute__((always_inline)) inline void setPhy(bool twoM) { R32_BB_CFG = twoM ? (R32_BB_CFG | RB_BB_PHY_2M) : (R32_BB_CFG & ~RB_BB_PHY_2M); }

/* ---- the driver's state ---- */

volatile uint8_t phyState = RPHY_OFF;  // rphy_state(); its own name, for the simulator's tests
volatile uint8_t afterTx;  // listen once the packet is sent

/* Work the interrupt leaves to rphy_service(). */
enum : uint8_t { PEND_NONE, PEND_LISTEN, PEND_TURN, PEND_TX_END };
volatile uint8_t pend;

uint8_t curChannel;
bool cur2M;
uint16_t filterCompany;  // 0: hand over everything

/* What the radio's DMA reads while it sends: must stay put until the end. */
alignas(4) uint8_t txBuf[RPHY_PDU_MAX + 1];

/* The ring of frames heard: the DMA writes into rxSlot[head]; a frame kept moves head on, so rxSlot[head] is
   always free. A slot holds what the DMA may write for any length byte the air brings: header, up to 255
   bytes, CRC, the status byte (at length + 5); the DMA has no limit, so a slot can't be smaller, only the ring
   shorter. Three slots: two frames kept, the third the DMA's. The radio hears one frame a listen and listens
   again only when the main loop asks (rphy_service(), rphy_rx()), and every loop that listens (link::Core, the
   tree's Sync, the radio test) takes all the ring holds in the pass that listens again. So one frame waits; two
   when a second ends in the 0.3-0.4 ms between a pass's listen and its take (the scan's interrupt runs in
   between): about once in 10,000 HELLOs heard in a crowd of 12 boards searching, never in a session (its frames
   are 20 ms apart) or the tree's roll call (2 ms apart); never three with the five slots this ring had until
   Q18 step 7d (simulator/tools/tennis_pair.mjs). A third would be dropped and counted
   (overflow): a HELLO, which the next burst repeats. */
constexpr unsigned RX_SLOT = 272;
alignas(4) uint8_t rxSlot[RPHY_RING][RX_SLOT];
int8_t rxRssi[RPHY_RING];
uint8_t rxChannel[RPHY_RING];
uint32_t ringAt[RPHY_RING];  // SysTick when each ended
volatile uint8_t head, tail;

volatile uint8_t txDoneFlag;
volatile uint32_t txDoneAt;
rphy_stats st;
uint16_t txStartUs = 400;  // until measured: about 200 reads of an RF register
uint16_t llNs, rfNs;
uint16_t onUs;  // the last rphy_on()'s time

__attribute__((always_inline)) inline uint32_t now() { return SysTick->CNTL; }

__attribute__((always_inline)) inline uint16_t usSince(uint32_t t0) {
  uint32_t us = (now() - t0 + KC_SYSTICK_PER_US - 1) / KC_SYSTICK_PER_US;
  return us > 0xFFFF ? 0xFFFF : (uint16_t)us;
}

/* Is this frame a KC packet (with the filter on)? Our link's packets carry no name, so the manufacturer data
   is the first AD: f[8] its length, f[9] 0xFF, f[10..11] the company ID, then 'K', 'C'. RAM reads only. */
KC_RAM bool isKc(const uint8_t* f, uint8_t len) {
  return (f[0] & ADV_PDU_TYPE) == 0x02 && len >= 6 + 6 && f[9] == 0xFF && f[10] == (uint8_t)filterCompany &&
         f[11] == (uint8_t)(filterCompany >> 8) && f[12] == 'K' && f[13] == 'C';
}

/* Channel, access address and phy for the next send or listen; the DMA's source for a send. */
KC_RAM void configure(uint8_t channel, uint32_t aa, bool twoM, const uint8_t* tx) {
  curChannel = channel;  // first: a frame that ends meanwhile is the new channel's
  cur2M = twoM;
  R32_RF_2C &= ~0x2u;
  R32_BB_CFG = (R32_BB_CFG & ~(uint32_t)RB_BB_CHANNEL) | (channel & RB_BB_CHANNEL);
  if (tx) R32_LL_TX_ADDR = (uint32_t)tx;
  R32_BB_ACCESS = aa;
  R32_BB_CRC_INIT = ADV_CRC_INIT;
  setPhy(twoM);
  R32_BB_18 = (R32_BB_18 & ~0x3FFu) | (twoM ? 0x13A : 0x132);
  R32_BB_10 = (R32_BB_10 & 0x00FFFFFFu) | (twoM ? 0x78000000u : 0x7F000000u);
  R32_LL_CFG &= ~(uint32_t)RB_LL_AUTO;
}

/* Send the PDU configure() pointed at: the PLL's settle, then the engine goes. */
KC_RAM void sendNow() {
  halt();
  setMode(MODE_TX);
  for (int n = PLL_POLLS; !(R32_RF_PLL & PLL_READY) && n >= 0; n--) {
  }
  setPhy(cur2M);  // setMode() set the phy bit: put it back
  R32_BB_CFG |= RB_BB_TX_EN;
  R32_BB_TX_CTRL &= ~0x3u;
  R32_LL_CMD = RB_LL_TX;
}

/* Listen into the free slot, as configured. Main loop only. */
KC_RAM void listenNow() {
  uint32_t t0 = now();
  R32_LL_RX_ADDR = (uint32_t)rxSlot[head];
  halt();
  setMode(MODE_RX);
  setPhy(cur2M);
  R32_LL_CMD = RB_LL_RX;
  uint16_t us = usSince(t0);
  if (us > st.rxCallMaxUs) st.rxCallMaxUs = us;
}

/* ---- start-up: the radio's registers, then the synthesizer's calibration ---- */

/* The power amplifier's range for a TX power code. */
uint32_t paRange(uint8_t code) {
  return code < 29 ? 0x1000000 : code < 35 ? 0x3000000 : code < 59 ? 0x5000000 : 0x7000000;
}

void setUp(uint8_t txPower) {
  R32_LL_54 = 0;
  R32_LL_INT_EN = LL_INT_ALL;
  R32_LL_RX_ADDR = (uint32_t)rxSlot[0];
  R32_LL_STATUS = 0xFFFFFFFF;
  R32_RF_28 = 0x480;
  R32_BB_CFG |= RB_BB_TX_EN;
  R32_BB_38 = 0x3FF;
  R32_BB_34 = 0x50;
  R32_BB_TX_CTRL = (R32_BB_TX_CTRL & 0x81FFFFFFu) | (uint32_t)(txPower & 0x3F) << 25;
  R32_RF_5C = (R32_RF_5C & ~0x07000000u) | paRange(txPower);
  R32_BB_3C = 0x2020C;
  R32_BB_10 = (R32_BB_10 & ~0x3Fu) | 0x0E;
}

/* The TX calibration at one RF channel (2402 + 2 n MHz): the synthesizer's CO and GA there. */
struct Cal {
  uint8_t co, ga;
};
Cal calibrateAt(uint8_t n) {
  R32_RF_04 &= ~0x1u;
  R32_RF_TX_TUNE = (R32_RF_TX_TUNE & 0xFFFE00FFu) | (uint32_t)(0xBF + n) << 8;
  R32_RF_04 |= 0x1;
  R32_LL_TIMER = TX_CAL_TIMEOUT;
  while ((R32_RF_TX_CAL & TX_CAL_DONE) != TX_CAL_DONE && R32_LL_TIMER != 0) {
  }
  Cal c;
  c.co = (uint8_t)(R32_RF_TX_CAL & 0x3F);
  c.ga = (uint8_t)((R32_RF_TX_CAL_GA >> 10) & 0x7F);
  return c;
}

/* A correction table across the band: `half` entries from the low end's difference down to nothing, then
   `half` from nothing up the high end's (the last `skipLast` left 0, the first `from`), each a byte with
   the value in both nibbles, written a word at a time. The differences are unsigned: when a calibration
   reads lower at the middle than at an end, they wrap, as they always have. */
void writeTable(volatile uint32_t* to, unsigned words, uint32_t low, uint32_t high, unsigned from,
                unsigned skipLast) {
  const unsigned n = words * 4, half = n / 2;
  uint8_t t[40] = {};
  for (unsigned f = from; f < half; f++) {
    uint8_t v = (uint8_t)((low * (uint32_t)(half - f)) / half);
    t[f] = (uint8_t)(v | v << 4);
  }
  for (unsigned f = half; f < n - skipLast; f++) {
    uint8_t v = (uint8_t)((high * (uint32_t)(f - half)) / half);
    t[f] = (uint8_t)(v | v << 4);
  }
  for (unsigned i = 0; i < words; i++)
    to[i] = (uint32_t)t[4 * i] | (uint32_t)t[4 * i + 1] << 8 | (uint32_t)t[4 * i + 2] << 16 | (uint32_t)t[4 * i + 3] << 24;
}

void tuneTx() {
  R32_RF_04 &= ~0x100u;
  R32_RF_28 &= ~0x1000u;
  R32_RF_2C &= ~0x10u;
  R32_RF_08 |= 0x20000;
  R32_RF_04 |= 0x10;
  const Cal lo = calibrateAt(0), hi = calibrateAt(39), mid = calibrateAt(20);  // 2402, 2480, 2442 MHz
  writeTable(&R32_RF_CO_TABLE, 10, (uint32_t)(lo.co - mid.co), (uint32_t)(mid.co - hi.co), 0, 0);
  writeTable(&R32_RF_GA_TABLE, 3, (uint32_t)(lo.ga - mid.ga), (uint32_t)(mid.ga - hi.ga), 1, 1);
  R32_RF_04 &= ~0x10u;
  R32_RF_04 &= ~0x1u;
  R32_RF_28 |= 0x1000;
  R32_RF_2C |= 0x10;
  R32_RF_TX_TUNE = (R32_RF_TX_TUNE & ~0x3Fu) | mid.co;  // the middle of the band's
  R32_RF_TX_TUNE = (R32_RF_TX_TUNE & 0x80FFFFFFu) | (uint32_t)mid.ga << 24;
  R32_RF_04 |= 0x100;
}

void tuneRx() {
  R32_RF_50 &= ~0x10000u;
  R32_RF_08 |= 0x200000;
  R32_RF_0C = (R32_RF_0C & ~0x10u) | 0x10;
  R32_RF_04 |= 0x1000;
  R32_LL_TIMER = RX_CAL_TIMEOUT;
  while (R32_LL_TIMER != 0 && (R32_RF_RX_CAL & RX_CAL_BUSY)) {
  }
  const uint32_t filter = R32_RF_RX_CAL & 0x1F;
  R32_RF_50 |= 0x10000;
  R32_RF_50 = (R32_RF_50 & ~0x1Fu) | filter;
  R32_RF_08 &= ~0x200000u;
  R32_RF_58 &= ~0x10000u;  // the RX ADC
  R32_RF_08 |= 0x10000;
  R32_RF_0C = (R32_RF_0C & ~0x100u) | 0x100;
  R32_RF_04 = (R32_RF_04 & ~0x10000u) | 0x100000;
}

/* One register read, in ns: the least of a few rounds of 32. */
uint16_t readNs(volatile uint32_t* r) {
  uint32_t best = 0xFFFFFFFF;
  for (uint8_t k = 0; k < 4; k++) {
    uint32_t t0 = now();
    for (uint8_t i = 0; i < 32; i++) (void)*r;
    uint32_t d = now() - t0;
    if (d < best) best = d;
  }
  return (uint16_t)(best * (1000 / KC_SYSTICK_PER_US) / 32);  // the loop's own few cycles included
}

}  // namespace

/* The radio's interrupt: lower priority than the timers (rphy_on()), nothing nests. */
KC_ISR __attribute__((section(".highcode"))) void LLE_IRQHandler(void) {
  uint32_t t0 = now();
  uint32_t status = R32_LL_STATUS;
  R32_LL_STATUS = status;  // acknowledge
  asm volatile("fence" ::: "memory");
  if (status & RB_LL_TX) {
    txDoneAt = t0;
    txDoneFlag = 1;
    st.sent++;
    if (phyState == RPHY_TX) {  // not stopped or redirected meanwhile
      if (afterTx) {
        phyState = RPHY_RX;
        pend = PEND_TURN;
      } else {
        phyState = RPHY_IDLE;
        pend = PEND_TX_END;
      }
    }
  } else if (status & RB_LL_RX) {
    const uint8_t* f = rxSlot[head];
    uint8_t len = f[1];
    int8_t rssi = (int8_t)(R32_BB_RSSI >> 15);
    if (f[len + 5] & FRAME_CRC_BAD) {
      st.crcBad++;
    } else if (len > RPHY_PDU_MAX - 2) {
      st.tooLong++;
    } else if (filterCompany && !isKc(f, len)) {
      st.filtered++;
    } else {
      uint8_t next = (uint8_t)(head + 1);
      if (next == RPHY_RING) next = 0;  // not %: a divide costs cycles the scan may be waiting for
      if (next == tail) {
        st.overflow++;  // it stays in this slot, overwritten by the next one
      } else {
        rxRssi[head] = rssi;
        rxChannel[head] = curChannel;
        ringAt[head] = t0;
        head = next;
        R32_LL_RX_ADDR = (uint32_t)rxSlot[next];  // anything more goes to the free slot
        st.frames++;
      }
    }
    if (phyState == RPHY_RX) pend = PEND_LISTEN;
  }
  hw_idleWake = 1;  // the loop at once: listen again, turn round, take the frame
  uint16_t us = usSince(t0);
  if (us > st.isrMaxUs) st.isrMaxUs = us;
}

void rphy_service(void) {
  if (!pend) return;
  __disable_irq();
  uint8_t p = pend, s = phyState;
  pend = PEND_NONE;
  __enable_irq();
  /* The radio is between operations here (a frame or a send has ended), so no interrupt can come while
     its registers are set. */
  if (p == PEND_LISTEN && s == RPHY_RX) {
    R32_BB_TX_CTRL |= 0x1;  // after a frame, before listening again
    listenNow();
  } else if (p == PEND_TURN && s == RPHY_RX) {
    listenNow();
  } else if (p == PEND_TX_END && s == RPHY_IDLE) {
    halt();
  }
}

int rphy_on(uint8_t txPower) {
  if (phyState != RPHY_OFF) rphy_off();
  uint32_t t0 = now();
  SYS_SAFE_ACCESS(R8_SLP_CLK_OFF1 &= ~RB_SLP_CLK_BLE;);  // the BLE block's clock (rphy_off() stops it)
  head = tail = 0;
  txDoneFlag = 0;
  afterTx = 0;
  pend = PEND_NONE;
  setUp(txPower);
  setMode(MODE_TUNE);  // up to ~12 ms of calibration waits, interrupts on
  tuneTx();
  tuneRx();
  setMode(MODE_IDLE);
  NVIC->IPRIOR[LLE_IRQn] |= 0x80;  // under the timers (0): the scan first when both are pending
  NVIC_EnableIRQ(LLE_IRQn);
  onUs = usSince(t0);
  /* Once: 256 reads of slow registers, about 0.5 ms, which every start of the radio would otherwise pay. */
  if (!llNs) {
    llNs = readNs(&R32_LL_STATUS);
    rfNs = readNs(&R32_RF_PLL);
  }
  phyState = RPHY_IDLE;
  return 1;
}

void rphy_off(void) {
  if (phyState == RPHY_OFF) return;
  __disable_irq();
  phyState = RPHY_OFF;
  afterTx = 0;
  pend = PEND_NONE;
  __enable_irq();
  NVIC_DisableIRQ(LLE_IRQn);
  halt();
  R32_LL_STATUS = 0xFFFFFFFF;
  NVIC_ClearPendingIRQ(LLE_IRQn);
  SYS_SAFE_ACCESS(R8_SLP_CLK_OFF1 |= RB_SLP_CLK_BLE;);
}

uint8_t rphy_state(void) { return phyState; }

void rphy_tx(const uint8_t* pdu, uint8_t len, uint8_t channel, uint32_t aa, uint8_t phy, int listenAfter) {
  if (phyState == RPHY_OFF || len < 2) return;
  if (len > RPHY_PDU_MAX) len = RPHY_PDU_MAX;
  uint32_t t0 = now();
  /* The state says TX (and nothing pending) before anything else, so a frame that ends meanwhile is kept
     but doesn't ask to listen again. */
  __disable_irq();
  phyState = RPHY_TX;
  pend = PEND_NONE;
  afterTx = listenAfter ? 1 : 0;
  __enable_irq();
  for (uint8_t i = 0; i < len; i++) txBuf[i] = pdu[i];
  txBuf[1] = (uint8_t)(len - 2);
  configure(channel, aa, phy == RPHY_2M, txBuf);
  sendNow();  // stops what ran, waits for the PLL (interrupts on), then the radio sends
  uint16_t us = usSince(t0);
  if (us > st.txCallMaxUs) st.txCallMaxUs = us;
  txStartUs = (uint16_t)((txStartUs * 7u + us) / 8);
}

void rphy_rx(uint8_t channel, uint32_t aa, uint8_t phy) {
  if (phyState == RPHY_OFF) return;
  __disable_irq();
  phyState = RPHY_IDLE;  // an interrupt meanwhile (the last operation's end) asks for nothing
  pend = PEND_NONE;
  afterTx = 0;
  __enable_irq();
  configure(channel, aa, phy == RPHY_2M, nullptr);
  phyState = RPHY_RX;  // before the radio listens: nothing can end before it does
  listenNow();
}

void rphy_stop(void) {
  if (phyState == RPHY_OFF) return;
  __disable_irq();
  afterTx = 0;
  phyState = RPHY_IDLE;
  pend = PEND_NONE;
  __enable_irq();
  halt();
}

int rphy_txDone(uint32_t* ageUs) {
  if (!txDoneFlag) return 0;
  __disable_irq();
  uint32_t at = txDoneAt;
  txDoneFlag = 0;
  __enable_irq();
  if (ageUs) *ageUs = (now() - at) / KC_SYSTICK_PER_US;
  return 1;
}

int rphy_take(rphy_frame* f) {
  if (tail == head) return 0;
  uint8_t t = tail;
  const uint8_t* s = rxSlot[t];
  uint8_t n = (uint8_t)(s[1] + 2);  // at most RPHY_PDU_MAX: longer ones weren't kept
  for (uint8_t i = 0; i < n; i++) f->pdu[i] = s[i];
  f->len = n;
  f->rssi = rxRssi[t];
  f->channel = rxChannel[t];
  f->ageUs = (now() - ringAt[t]) / KC_SYSTICK_PER_US;
  tail = (uint8_t)((t + 1) % RPHY_RING);  // the interrupt only moves head
  return 1;
}

void rphy_setFilter(uint16_t companyId) { filterCompany = companyId; }

uint16_t rphy_txStartUs(void) { return txStartUs; }
uint16_t rphy_onUs(void) { return onUs; }

void rphy_regNs(uint16_t* ll, uint16_t* rf) {
  *ll = llNs;
  *rf = rfNs;
}

/* InfoFlash is in the code area's map (datasheet 2.3.1) and WCH's own header reads its word at 0x7F010
   directly (ISP592.h, EEPROM_ERASE); WCH's GET_UNIQUE_ID() is this address's 6 bytes plus their 16-bit sum.
   Read right on the boards (2026-11-12). */
void rphy_mac(uint8_t out[6]) {
  const volatile uint8_t* p = (const volatile uint8_t*)0x0007F018;
  for (uint8_t i = 0; i < 6; i++) out[i] = p[i];
}

/* SysTick's 64-bit count, high word read again until it holds still (the low word rolls over every 36
   minutes), over 2: a us clock that wraps at 2^32 like micros(). */
uint32_t rphy_nowUs(void) {
  uint32_t hi, lo;
  do {
    hi = SysTick->CNTH;
    lo = SysTick->CNTL;
  } while (hi != SysTick->CNTH);
  return (uint32_t)((((uint64_t)hi << 32) | lo) / KC_SYSTICK_PER_US);
}

const rphy_stats* rphy_getStats(void) { return &st; }

void rphy_clearStats(void) {
  __disable_irq();
  memset(&st, 0, sizeof(st));
  __enable_irq();
}
