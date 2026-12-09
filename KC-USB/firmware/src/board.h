/*
 * board.h — KC-USB hardware facts, shared by every module.
 *
 * WCH CH592X (QFN32) with the KC144's 12x12 charlieplexed matrix on 13
 * GPIOs, a D-pad plus A/B, a piezo and USB-C. Every GPIO is used.
 */
#ifndef KC_BOARD_H
#define KC_BOARD_H

#include "sys.h"
#include "chip.h"
#include "board_id.h"

#define MATRIX_W 12
#define MATRIX_H 12

/* Matrix line Lk -> GPIO. Lk is the KC144's line k (its Arduino pins
   D4..D10, A0..A5), so LED_MAP in display.cpp is the classic table.
   8 lines on port A and 5 on port B.
 */
#define N_LINES 13
#define LINE_PINS { PB7, PB4, PB23, PA12, PA10, PA11, PA15, PA5, PA4, PA14, PA13, PB6, PB0 }
/* what display.cpp must work out from the table: PA4, 5, 10..15 and PB0, 4, 6, 7, 23 */
#define LINE_MASK_A_EXPECTED 0xFC30
#define LINE_MASK_B_EXPECTED 0x8000D1

/* Buttons: to GND, internal pull-ups, active low. */
#define PIN_BTN_UP PB13
#define PIN_BTN_DOWN PA7
#define PIN_BTN_LEFT PA9
#define PIN_BTN_RIGHT PA8
#define PIN_BTN_A PA6
#define PIN_BTN_B PB22  // also the ROM bootloader's default download pin

#define PIN_VBUS_SENSE PB12  // high while USB powers the board (R4/R3 divider from VBUS)
#define PIN_PIEZO_A PB14     // TIO while debug is enabled
#define PIN_PIEZO_B PB15     // TCK while debug is enabled
#define PIN_USB_DM PB10
#define PIN_USB_DP PB11

/* input::buttons() bits */
#define BTN_UP 0x01
#define BTN_DOWN 0x02
#define BTN_LEFT 0x04
#define BTN_RIGHT 0x08
#define BTN_A 0x10
#define BTN_B 0x20
#define BTN_ALL 0x3F

/* The power-on gesture: two buttons under opposite thumbs, so it doesn't
   happen in a pocket. Every CH592 GPIO can wake the chip (datasheet V1.9,
   7.1), PB22 included, but B is the upload button. */
#define WAKE_BUTTONS (BTN_LEFT | BTN_A)

/* Held to leave a game. Stick and fire are used together in arcade play,
   so Left + A happens all the time; B + A is the pair no game gives a
   meaning to (it would mean left + right, or rotate both ways), and it
   takes one thumb. */
#define EXIT_BUTTONS (BTN_B | BTN_A)

/* Pixel levels: 0 (off) to 7 (full). Set by eye on real LEDs: a 2x step
   in light is never seen, 4x steps are (clearly at the dim end), a lone LED
   looks fully bright from about 80 us a frame. That gave five lights, 1, 4,
   16, 80 and 512 units of 1.31 us; on a cell the 1-unit light was barely
   visible, so it went: **four lights**, 4, 16, 80 and 512 units, i.e.
   5.25, 21, 105 and 673 us a frame for a lone LED (LEVEL_UNITS). Levels 1
   and 2 (once FAINT and DIM) have no names now and show BR_LOW's light
   (a stored DRAW picture may hold them); HIGH and BRIGHT share a light, by
   role. The scan (display.cpp) shows a level in LEVEL_PLANES slots a
   line, weighted 1, 2, 4 ... 512 (80 is 64 + 16), and evens out the
   current shared on a line, so a level looks the same wherever it is
   drawn. Any table up to 1023 units works. Use the names: */
#define LEVEL_UNITS {0, 4, 4, 4, 16, 80, 80, 512}
#define LEVEL_FULL_UNITS 512  // BR_MAX's
#define LEVEL_PLANES 10
#define BR_OFF 0
#define BR_LOW 3     // the dimmest light: borders, ground, status pips (lives), decoration
#define BR_MID 4     // walls, the stack, pipes, big areas
#define BR_HIGH 5    // what you hit, catch or avoid: bricks, enemies, food, shots
#define BR_BRIGHT 6  // the light of BR_HIGH (shots, the ball once)
#define BR_MAX 7     // the player and the action
#define BR_LEVELS 8

/* Matrix drive strength: 1 = 20 mA class (the one used), 0 = 5 mA class. */
#ifndef MATRIX_DRIVE_20MA
#define MATRIX_DRIVE_20MA 1
#endif

/* The current each LED gets when n LEDs share an anode line (n = 1..12),
   as on-time multipliers in 1/256: a slot with n cathodes is lengthened by
   LED_LOAD_Q8[n-1] / 256, so its LEDs give the light of a lone LED. From
   the simulator's model (simulator/src/board.mjs: pins 15 ohm at 20 mA
   drive, 60 ohm at 5 mA, the anode limited to 35 or 10 mA, LEDs 1.75 V +
   12 ohm, cell 3.0 V with 12 ohm): the anode saturates from 3-4 LEDs on.
   Estimates from that model. */
#if MATRIX_DRIVE_20MA
#define LED_LOAD_Q8 {256, 384, 512, 669, 837, 1004, 1172, 1339, 1506, 1674, 1841, 2008}
#define LED_ANODE_MA10 {229, 305, 343, 350, 350, 350, 350, 350, 350, 350, 350, 350}
#else
#define LED_LOAD_Q8 {256, 439, 659, 879, 1098, 1318, 1538, 1757, 1977, 2197, 2416, 2636}
#define LED_ANODE_MA10 {86, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100, 100}
#endif

/* The brightness: one, fixed (there is no setting). The share of its
   line's time a lone full pixel gets (in 1/256; 256 = the whole line,
   the KC144's brightness for a pixel alone on its line). A lone full
   pixel draws about 1.55 mA (simulator model). Nothing caps the matrix's
   current (a cap made every picture clearly dimmer): a picture
   draws what its levels make it, up to about 34 mA for a full screen at
   BR_MAX, where each line's window (display.cpp LINE_TICKS) stops it. */
#define BRIGHT_SHARE 224

/* BR_MAX's light while the radio is on and the board runs from the cell
   (engine_two.cpp, display::setTop; 2026-11-20), in units: 128 = 168 us a
   frame for a lone LED instead of 673. Still above BR_HIGH's 80 and, for a
   lone LED, past the ~80 us where it already looks full; the slot is a
   quarter as long, which the supply's capacitors carry. On USB BR_MAX is
   as drawn. LEVEL_FULL_UNITS turns it off. */
#ifndef RADIO_TOP_UNITS
#define RADIO_TOP_UNITS 128
#endif

/* The supply read while the board plays (battery::watch(), every
   BATT_WATCH_MS): under this at any reading, the goodbye ends with an empty
   battery. A warning only: nothing switches the board off or keeps it from
   starting on the cell's voltage (battery.h). An ESTIMATE from the
   simulator's cell.
 */
#define BATT_WATCH_MS 500
#define BATT_LOW_SEEN_MV 2050

/* Sound cues from the engine and menu (launch, win, lose, record). */
#ifndef KC_SOUND_CUES
#define KC_SOUND_CUES 1
#endif

#endif
