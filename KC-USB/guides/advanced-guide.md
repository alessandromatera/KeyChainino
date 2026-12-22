# The KC-USB in detail

Everything about how the KC-USB works: the board, the firmware inside it, its two bootloaders, the USB link, the game
library, the API, how to build and test the firmware, how to upload from every kind of computer, and how to get out of
trouble. It is for makers and the curious.

Two shorter guides come first: **[the owner's guide](owners-guide.md)** (switching on, the games, KC Studio) and **[the code
guide](code-guide.md)** (writing a game with `kc.h`, example by example). This guide is the reference behind both.

File names are paths in the firmware's repository (`firmware/src/board.h`). Addresses are hexadecimal. "The system" is the
firmware without its games; "a game file" is one game, installed on its own.

## Contents

1. [The board at a glance](#1-the-board-at-a-glance)
2. [The hardware](#2-the-hardware)
3. [The memory map](#3-the-memory-map)
4. [From power to the menu](#4-from-power-to-the-menu)
5. [The system: how the firmware works](#5-the-system-how-the-firmware-works)
6. [The two bootloaders](#6-the-two-bootloaders)
7. [The USB link](#7-the-usb-link)
8. [Updating the firmware over the link](#8-updating-the-firmware-over-the-link)
9. [The library and game files](#9-the-library-and-game-files)
10. [The KC API (`kc.h`), every call](#10-the-kc-api-kch-every-call)
11. [Writing a game on the engine, as the stock games are](#11-writing-a-game-on-the-engine-as-the-stock-games-are)
12. [Making a game with an AI](#12-making-a-game-with-an-ai)
13. [Building and testing](#13-building-and-testing)
14. [Uploading, for every kind of computer](#14-uploading-for-every-kind-of-computer)
15. [Troubleshooting](#15-troubleshooting)
16. [The repository](#16-the-repository)

---

## 1. The board at a glance

![The KC-USB and its parts](img/01-board.svg)

| Part | What |
|---|---|
| Chip | WCH **CH592X** (QFN32, 4 × 4 mm): a 32-bit RISC-V core (QingKe V4C, RV32IMAC: hardware multiply and divide, no floating point), run at 16 MHz from a 32 MHz crystal; 448 KB of code flash, 32 KB of data flash, 26 KB of RAM; a Bluetooth LE radio and a full-speed USB device in the chip |
| Screen | 144 red LEDs, 12 × 12 at a 2 mm pitch, charlieplexed on 13 of the chip's pins |
| Buttons | Six small tact switches: the D-pad (Up, Down, Left, Right) under the left thumb, B and A under the right |
| Sound | A 9 × 9 mm piezo on two pins driven in opposite phase (about 6 V peak to peak), loudest near 4 kHz |
| USB | A USB-C socket centred on the bottom edge: power and data, a USB 2.0 device. It charges nothing |
| Power | One CR2032 coin cell. With USB in, a 3.3 V regulator powers the board and the cell is cut off |
| Radio | 2.4 GHz Bluetooth LE through an antenna printed in the keyring tab. On only in two-board games |
| Size | 25 × 48.5 mm: a 25 × 40 mm body and the keyring tab with its 5 mm hole |
| Asleep | The chip sleeps at about 0.7 µA; the board's target is 2 µA in all (1.8 µA simulated; not yet measured) |

---

## 2. The hardware

### 2.1 Front and back

- **Front:** the matrix, and under it the D-pad on the left, B and A on the right (A upright by the edge, B lower and to
  its left).
- **Back:** the coin cell's holder behind the matrix (the arrow printed beside it shows the way in), the piezo, the USB-C
  socket at the bottom edge, and the chip with its crystal.

This guide explains the hardware as blocks: what powers what, which pin drives what, and the parts that matter by job
and value. The board's design files (schematic and layout) are not published.

### 2.2 The pin map

All 24 of the chip's GPIO are used.

| Function | Pin | Notes |
|---|---|---|
| Matrix line L0 | PB7 | |
| L1 | PB4 | |
| L2 | PB23 | Also the chip's RST pin: the reset function must stay off (2.9), or the matrix resets the chip |
| L3 | PA12 | |
| L4 | PA10 | |
| L5 | PA11 | |
| L6 | PA15 | |
| L7 | PA5 | |
| L8 | PA4 | |
| L9 | PA14 | |
| L10 | PA13 | |
| L11 | PB6 | |
| L12 | PB0 | |
| Up | PB13 | |
| Down | PA7 | Held while USB goes in: our drive |
| Left | PA9 | Half of the wake chord |
| Right | PA8 | |
| A | PA6 | The other half of the wake chord |
| B | PB22 | Also the ROM bootloader's download pin: held while USB goes in, the rescue |
| Piezo | PB14, PB15 | Also the debug pins (TIO, TCK): debug must stay off (2.9), or the piezo is silent |
| VBUS sense | PB12 | High while USB powers the board (a 10 kΩ / 100 kΩ divider from VBUS: 4.55 V at 5 V, inside the pin's 5 V tolerance) |
| USB D− / D+ | PB10 / PB11 | |

Eight matrix lines are on port A, five on port B, so each scan slot writes both ports' direction and output registers with
the button pins masked out. The firmware takes the pins from `firmware/src/board.h` (`LINE_PINS`).

### 2.3 The matrix

![How 144 LEDs are lit from 13 pins](img/04-matrix.svg)

The matrix is the KC144's: 13 lines, and an LED between every two of them, each way round. 13 × 12 = 156 pairs, of which
144 are used. To light one LED its anode's line is driven high, its cathode's line low, and every other line is left
floating (an input with no pull-up or pull-down), so no other LED sees a voltage. `LED_MAP` in `display.cpp` says which
pair each pixel is; it is the KC144's classic table, line k being the KC144's line k.

There are no resistors: the pins' own resistance (about 15 Ω at the 20 mA drive setting) and the LEDs' set the current. The
scan lights one anode line at a time with any of its 12 cathodes, so up to 12 LEDs share one pin's current. The more share
it, the less each gets; the firmware lengthens the slot by the number lit (`LED_LOAD_Q8`, from a model of the pins and
LEDs) so that a level looks the same wherever it is drawn. How the scan does it is in 5.2.

### 2.4 The power path

![Where the power goes](img/03-power.svg)

```
 CR2032 + ──── P-MOSFET (AO3401A) ────┐
              gate on VBUS             ├──── VCC (the chip, the LEDs, the piezo)
 USB VBUS ──── LDO 3.3 V (TPS70933) ──┘
```

- **On the cell:** the MOSFET's gate sits on the VBUS net, pulled to ground through the sense divider (110 kΩ), so with no
  USB the MOSFET is on and the cell powers VCC directly. No regulator in the cell's path: the chip runs down to 1.75 V.
- **On USB:** VBUS goes up, the gate with it, and the MOSFET turns off: the cell is isolated and never charged. The LDO
  powers VCC. It blocks reverse current itself (about 100 nA typical from the cell when USB is out), so there is no diode.
- **The LDO's enable pin is left open** (it has a pull-up inside).
- **USB-C:** 5.1 kΩ from each CC pin to ground: a device that asks for 5 V and nothing more.
- **The chip:** its own DC-DC converter isn't used (VCC feeds it directly), and its 32 MHz crystal uses the chip's own
  load capacitors.
- **Bulk capacitance on VCC, about 40 µF at 3 V:** a 47 µF ceramic, a 4.7 µF, and the rest. A scan
  slot can draw about 35 mA for 0.8 ms; behind a tired cell (30-50 Ω inside) that would pull the supply towards the chip's
  limit without them. 47 µF effective is the most the LDO is stable with, so it isn't bigger.

One side effect: with the cell out, those capacitors keep a sleeping chip powered for a while (about a minute, worked out,
not measured). That is why the last-resort rescue (6.4) says to wait.

### 2.5 The buttons and the wake

Each switch connects its pin to ground; the pins have their internal pull-ups on, so a pressed button reads 0. Every
CH592 pin can wake the chip; the firmware arms only **Left and A** (both on port A) and VBUS sense. Left and A sit under
opposite thumbs, so a pocket doesn't wake the board, and the chord must stay down for 0.3 s, so a squeeze doesn't either.
B could wake it too, but B is the rescue's button.

### 2.6 The piezo

PB14 and PB15 drive the piezo's two ends in opposite phase from a timer interrupt, about 6 V peak to peak from a 3 V
supply. It is loudest near its 4 kHz resonance; tunes sit in octaves 6 and 7 (about 1 to 4.5 kHz), and lower notes are
quiet. The two pins are also the chip's debug interface: while debug is on they belong to it and the piezo is silent.

### 2.7 USB

A USB 2.0 full-speed device on PB10 / PB11. There is no reset line from USB: the chip's reset pin is PB23, a matrix line.
Plugging in doesn't reset the chip when the cell is in; the firmware sees VBUS on PB12 (it wakes the chip) and decides
what to do from the buttons held (4.2).

### 2.8 The radio and its antenna

The chip's radio feeds an antenna printed in the keyring tab, through a matching network. Simulated with the board's
real shape, its total efficiency is about −2.7 to −3.6 dB across the BLE band; it has not been measured on a board yet.

The radio is off except inside a two-board game (TENNIS FOR TWO, or an owner's `GAME_FOR_TWO`). It sends BLE advertising
packets that nothing can connect to; 5.10 has the link between two boards.

### 2.9 The chip's settings

The CH592 keeps a few settings in its information flash (`USER_CFG` and two more words). The board needs:

| Setting | Value | Why |
|---|---|---|
| Reset pin (`CFG_RESET_EN`) | off | PB23 is matrix line L2 |
| Debug (`CFG_DEBUG_EN`) | off | PB14 / PB15 are the piezo |
| Code read-out protection (`CFG_ROM_READ`) | off | When on, WCH's bootloader refuses every write to the code flash |
| ROM bootloader (`CFG_BOOT_EN`) | on, as from the factory | The rescue needs it |
| Download pin | PB22 (B) | Set by the two extra words at 0xFFFFFFFF; otherwise it is PB11, a USB pin |

New chips have been seen with read-out protection on and the download pin on PB11, so the factory writes `USER_CFG`
**0x4FFF0F45** and both words **0xFFFFFFFF** at the board's first plug-in, while the chip is blank. Nothing changes them
afterwards: the firmware never writes them, and WCH's bootloader refuses to when it was entered by the firmware (6.5).
`firmware/tools/wch_config.py` reads and decodes them (in WCH's bootloader, the chip blank or entered with no cell) and
changes only the reset and debug bits.

---

## 3. The memory map

![The flash map](img/07-flash.svg)

### 3.1 The flash

| From | To | Size | What |
|---|---|---|---|
| 0x00000 | 0x03FFF | 16 KB | **Our bootloader**, the KC-USB drive (about 14 KB used). Uploads never touch it; only a rescue rewrites it |
| 0x04000 | 0x1FFFF | 112 KB | **The system**: start-up, menu, engine, drivers, the link, the KC API's table. Its 32-byte header is at 0x4100, the table's address at 0x4120 |
| 0x20000 | 0x6FFFF | 320 KB | **The library**: game files, each from a 4 KB boundary. The 27 stock games come first, in menu order, up to about 0x57000; after them, about 100 KB for owners' games |
| 0x70000 | 0x77FFF | 32 KB | **DataFlash**: the saves (3.2). No upload touches it |
| 0x78000 | | | **WCH's own**: the ROM bootloader (24 KB, protected) and the chip's information (its factory address at 0x7F018). Nothing an upload or the firmware does can write it |

**Erased flash doesn't read 0xFF.** The CH592 reads its flash through a scrambler: an erased DataFlash word reads
**0xF3F9BDA9**, and erased code flash a pattern that varies; a word written as 0xFFFFFFFF reads 0xFFFFFFFF but has had
bits written. So no code on the board ever reads flash to see whether it is blank: an erase counts when the flash
controller reported busy after it, and every written page is read back. Files are padded with explicit 0xFF to 256
bytes for the same reason.

### 3.2 The DataFlash (the saves)

Pages are 256 bytes. Each area is a log (5.7): a change appends a record, and a power cut loses at most the change being
written.

| From | Size | What |
|---|---|---|
| 0x70000 | 4 KB | The settings and the stock games' records: 128-byte records, the newest one valid wins |
| 0x71000 | 4 KB | One game's saved state, up to 112 bytes (LANTERN's progress) |
| 0x72000 | 8 KB | 16 **items**, 2 pages each, up to 116 bytes: 0-7 DRAW's pictures, 8 BADGE's text, 9 the clock's and alarm's settings, 10 PALACE's progress, 11-15 free |
| 0x74000 | 12 KB | 24 logs for the library's games: each game's record and up to 100 bytes it saves |
| 0x77000 | 4 KB | Not used by the games |

The items keep the owner's things: they are not cleared with the scores, and survive sleep, a cell change and every
upload. A DRAW picture is 72 bytes: the 144 pixels row by row from the top left, two to a byte, the even one in the low
nibble, each a level 0-7. BADGE's text is 1 to 32 bytes of printable ASCII (0x7F is the font's heart).

### 3.3 The RAM

| From | Size | What |
|---|---|---|
| 0x20000000 | 1,248 B | **The game pool**: the running game's variables (1,152 B for a `kc.h` game), then the system's state for it (96 B) |
| 0x200004E0 | 156 B | What the stock games reach directly: the framebuffer (144 B, one byte a pixel), the score, `keepAwake`, `onLeave`, TENNIS FOR TWO's draw flag |
| 0x2000057C | 304 B | The keep area: the few stock-game variables that outlive another card (MUSIC's recording) |
| 0x200006AC | 1,792 B | The code area: the selected stock game's hot functions, copied from its file (code in flash runs several times slower) |
| then | | The system's variables and its code in RAM (the scan's and the sound's interrupts, the redraw, the flash's commands), then the stack, growing down from 0x200067C0 |
| 0x200067C0 | 64 B | **The keep area** (`keep.h`): what a watchdog reset or an update leaves alone (why the watchdog fired, the clock). The start-up neither clears nor paints it |

The stack must keep at least 3 KB that it never reaches. At power-on the free RAM is painted, so the deepest the stack ever
went can be read back (`stack.h`; the simulator's `sim.stack()`): about 2 KB on every card, of 8.7 KB, so 6.7 KB are never
reached.

---

## 4. From power to the menu

![From power to the menu](img/08-start.svg)

### 4.1 A real power-on (the cell goes in, or USB with no cell)

1. **WCH's ROM runs first**, at every power-on, before anything in the code flash. If B is held it stays in its own
   bootloader (the rescue with no cell, 6.4). Otherwise it jumps to address 0.
2. **Our bootloader** (`firmware/boot/main.cpp`) looks, and only reads, at the reset clock:
   - **B held and USB there** (after a reset the ROM didn't catch it at, such as the watchdog's): it jumps into WCH's
     bootloader, patched (6.5).
   - **The drive asked for** (the system set a register a software reset keeps, `R8_GLOB_RESET_KEEP` = 0xD5), **Down
     held and USB there**, or **no complete system** in the flash: it opens the drive (6.2).
   - Otherwise it starts the system at 0x4000, about 8 ms after the reset.
   - No USB and no system: an arrow for 3 s, then asleep until USB or a button.
3. **The system** (`firmware/src/main.cpp`) clears its shared RAM, paints the stack, reads the saves and finds the
   library's games.
   - **Up held alone:** the factory self-test (4.4).
   - **On a cell:** it goes to sleep (about 0.1 s after the cell went in). **Left + A** wakes it.
   - **On USB:** the menu at once; the board never sleeps on USB.

### 4.2 Plugging in with the cell in

The chip isn't reset (2.7). VBUS on PB12 wakes it if it was asleep, and the system reads the buttons:

| Held as the cable goes in | What happens |
|---|---|
| **Down** (not with Up) | The system sets `R8_GLOB_RESET_KEEP` and resets the chip; the bootloader sees it and opens the drive |
| **B** | The system checks WCH's bootloader's fingerprint (`C493D19A` = version 2.30) and jumps into it, patched (6.5). Another version: a cross for 1.5 s, and the board carries on |
| nothing | The board stays as it was and runs on USB: the serial link is up (7), it never sleeps |

So no button ever has to be held at a power-on with the cell in: Down + USB and B + USB work asleep, awake, in the menu
or in a game.

### 4.3 Waking

**Left + A**, held 0.3 s. The KC face greets you (a dot fades in, winks, the smile draws itself, twinkles rising, about
0.9 s; any press skips it), then the menu, on the card last played. A wake that no button follows sleeps again after the
usual sleep time.

### 4.4 The factory self-test

Hold **Up alone** while the chip starts (slide the cell in, or plug in USB with no cell), for about half a second. With
the cell in, plugging in USB doesn't restart the chip, so it doesn't start the test: take the cell out first. First a
line scrolls once with the board's IDs, as the link's INFO gives them: `FW` and the firmware image's sum (`image=`), then
`ID` and the chip's 16-digit unique ID in fours (`uid=`), for example `FW 7982F5E2 ID 1A06 CA50 6C54 50AB`; a button
press skips it. Then, while
any button is down all 144 LEDs light at full; with none down, all are off. So every button is checked by pressing it, and
every LED by eye each time they light: a dead or dim one is a gap. It ends 60 s after the last button is let go, then the
board carries on as from a normal start. Nothing is stored; a watchdog reset never enters it.

---

## 5. The system: how the firmware works

The system is about 92 KB of C++, in `firmware/src/`, all of it ours down to the chip: its register header (`ch592.h`),
the start-up and linker script (`start.S`, `ch592.ld`), the flash's commands (`flashctl.cpp`), the USB core (`usbdev.cpp`)
and the radio's driver (`radio_phy.cpp`). Each part below names its file.

### 5.1 Time (`sys.cpp`, `wall.cpp`, `timers.cpp`)

- The core runs at 16 MHz from the 32 MHz crystal.
- The games run at **50 frames a second** (20 ms); the screen is scanned at **100 Hz** (10 ms).
- **The wall clock** keeps time while the board sleeps: the chip's RTC counts its internal 32 kHz oscillator, whose rate is
  measured against the crystal (over minutes while awake; asleep, a 12 ms count at a timed wake every 10 minutes). A trim
  is learnt from the owner's corrections and kept in flash. The time itself is lost when the cell comes out.
- **The alarm and the timer** ring whatever the board is doing, waking it from sleep. Nothing armed and the clock not set:
  the board makes no timed wakes at all. The alarm can keep to Monday to Friday. The stopwatch (TIMER, B) counts on asleep too,
  up to 99:59. A restart keeps the clock and the alarm, but loses a running timer or stopwatch.
- **KC Studio sets the clock every time it connects** to the computer's time, also when the board comes back after a restart.

### 5.2 The scan and the lights (`display.cpp`)

- **Frames and windows:** each of the 13 lines is the anode for a fixed window of 769 µs; 13 windows make the 10 ms frame.
- **Levels:** a pixel is a level 0 to 7, shown as one of **four lights**: 4, 16, 80 and 512 units of 1.31 µs a frame
  (`LEVEL_UNITS`): 5.3, 21, 105 and 673 µs for a lone LED. Each light is at least four times the one below, because a 2×
  step can't be seen on these LEDs and a lone LED looks fully bright from about 80 µs a frame.

  | Level | Name (`board.h`) | `kc.h` | Light | Use |
  |---|---|---|---|---|
  | 7 | `BR_MAX` | `FULL` | 512 | The player, the ball |
  | 6, 5 | `BR_BRIGHT`, `BR_HIGH` | `BRIGHT` | 80 | What you hit, catch or avoid |
  | 4 | `BR_MID` | `MEDIUM` | 16 | Walls, big areas |
  | 3 | `BR_LOW` | `DIM` | 4 | Borders, ground, status pips |
  | 2, 1 | | | 4 | Old DRAW pictures may hold them; never drawn |
  | 0 | `BR_OFF` | `OFF` | 0 | |

- **Planes:** in a line's window each light is made of up to 10 slots weighted 1, 2, 4 … 512 units (80 = 64 + 16); each
  slot is lengthened for the number of LEDs it lights (2.3).
- **Timing:** TMR0's interrupt, running from RAM, times each slot to a few µs. Another interrupt may hold it up by up to
  25 µs: it is woken that much early and waits out the rest.
- **Pictures:** the framebuffer is compiled into scan lists by `display::flush()`; a new picture shows from the next frame,
  whole.
- **Current:** nothing caps it. The levels are the brightness control: about 8 pixels at `FULL` draw 12 mA; a full screen
  at `MEDIUM` about 7 mA; a full screen at `BRIGHT` or `FULL` about 34 mA, the most, where each line's window cuts a too
  busy line's bright slots. A menu card draws about 27 mA, 15 mA once dimmed (simulated).
- **Flash writes keep the picture lit.** The chip can't read its flash while writing it, so the flash's commands run from
  RAM with the interrupts off (`flashctl.cpp`); while they wait for the flash they run the scan themselves
  (`display::service()`), so every lit LED keeps its light through erases and writes. Saves, game installs and the drive's
  writes all go through that one chain.

### 5.3 The buttons (`input.cpp`)

- Both ports are read each poll; contact bounce is filtered.
- Each button has **presses, releases, repeats** (after 300 ms, every 120 ms) and **hold times**. A press shorter than a
  frame is latched, never lost.
- **B + A is the exit, in every game:** held 0.2 s the game freezes and a ring fills round the screen's edge; at 1.2 s
  the round ends (the ring closes in like an iris). Let go before: the round is paused (5.9).
- **Idle time** runs from the last touch: a press, a release, a button held (for at most 60 s), the wake chord. A round
  ending by itself isn't a touch.

### 5.4 Sound (`sound.cpp`)

- **Two channels:** the music (tunes, jingles) and the effects (beeps, sweeps, noise). An effect silences the music while
  it plays; the music keeps time underneath. A **held tone** (MUSIC's instrument, `kc.h`'s `noteOn()`) sounds over both.
- **The volume is the owner's:** OFF, **EFFECTS** (the music silent but timed; effects at LOW's drive), LOW, HIGH. Set in
  the settings, in a game's pause (Up / Down), or with a tap of B in the menu. A game never changes it. The alarm rings at
  HIGH whatever it is set to.
- **Tunes:** the stock games use byte tables; `kc.h` games give melodies as text, which the sound interrupt reads note by
  note as it plays (10.5). The sound's interrupt runs from RAM.
- **Even edges:** each half period's interrupt is armed a little early and waits out the rest, so a scan interrupt in the
  way doesn't make the tone rough (`sound.h`, `KC_EARLY_EDGE`).

### 5.5 Power, sleep and wake (`power.cpp`)

![Sleep and wake](img/09-sleep.svg)

- **Awake,** the core idles (WFI) between interrupts.
- **On the cell:**
  - the menu dims to half after 5 s untouched;
  - it sleeps after the **SLEEP** setting (15, 30, 60 or 120 s; 15 from the factory) from the last touch; a round waits
    at least 60 s, a patient one (LIFE) four times the setting;
  - a game left alone pauses by itself; paused, it saves (`onLeave`), sleeps, and wakes back into the pause with its tune
    held. A tool wakes to the menu;
  - **B held 1.5 s** switches off on any card (a ring fills; let go before it is full and nothing happens). It works on
    USB too.
- **Asleep:** the RAM the system needs is kept, the RTC runs, the wake pins and VBUS are armed. About 1.8 µA for the whole
  board in the simulator.
- **On USB** the board never sleeps: the menu left alone turns into a demo of the games (any press stops it); a round left
  alone goes back to the menu (a paused one waits). Unplugged, the cell's rules apply at once.
- **The cell's voltage never switches the board off.** While a round plays the supply is read every 0.5 s; if it was seen
  under 2.05 V, the goodbye ends with an empty battery. The lowest reading since the wake shows on the VERSION card. A
  flat cell simply browns out.

### 5.6 The watchdog

- It resets the chip within about **2.1 s** if the firmware stops polling.
- `input::poll()` and `delay()` feed it, so every loop does; a stray loop or a fault doesn't, so those reset. Flash waits
  are bounded (1 s) and feed it themselves.
- It is off while asleep and costs no energy (it counts the core's clock).
- After a watchdog reset the board skips the sleep and the greeting, goes straight to the menu, and counts it: the VERSION
  card then scrolls `RESETS n` and where the last one happened (`H 1A2B4`: hung at that address; `F5 1A2B4`: exception 5
  there; an `R` before an address in RAM). Look the address up in the build's `kcusb.lst`. Clearing the scores clears it.

### 5.7 The saves (`save.cpp`)

Flash can't change a byte in place, so each area is a log: a change appends a whole record (128 bytes for the settings, 4
records in 2 pages for an item), and the start-up takes the newest record whose checksum holds. A page is erased only
when the log comes round to it, so a power cut mid-write loses at most that change, never the one before. The host tests
cut the power at every flash operation. The picture stays lit while it writes (5.2).

### 5.8 The menu (`menu.cpp`)

- **A carousel of cards:** the games (in the library's order: the stock games, TENNIS FOR TWO, then owners' games), then
  **TOOLS**, then a **gear**. Left / Right step; held, they run through the cards (the whole carousel in about 2 s). A
  plays. The name scrolls under the card with the record after it (`BRICKS  BEST 1240`). A tap of B mutes or unmutes.
- **TOOLS** opens its own carousel: CLOCK, TIMER, ALARM, MUSIC, DRAW, BADGE, DICE, LIFE, then owners' `TOOL`s. B goes back.
- **The gear** opens the settings, a carousel too: **SOUND** (Up / Down: OFF, EFFECTS, LOW, HIGH), **SLEEP** (15, 30, 60,
  120 s), **SCORES** (hold A 2 s to clear every record and the watchdog count), **VERSION** (the firmware's version, and
  what the board has to report, 5.5 and 5.6). Saved when the settings are left.

### 5.9 The engine: a round (`engine.cpp`)

- A game has a `reset()` and a `frame()`. The engine fades the round in with the game's intro jingle, then calls
  `frame()` every 20 ms; `frame()` draws the whole picture and says whether the round goes on, is lost or is won.
- **The pause:** B + A let go before 1.2 s. The picture stays, dimmed, with a pause mark; the music holds where it was;
  Up / Down change the volume; any other button resumes (that press doesn't reach the game). Game time stops: a game sees
  only that its frames stop and start.
- **The end:** the score scrolls; a new record is saved and shown as RECORD!; the KC face smiles on a win and is sad on a
  loss, with the game's tune. A round left with B + A or by idle submits no score.
- **The pool:** one RAM area (3.3) holds the running game's variables. The engine zeroes it when a card starts that isn't
  the one whose variables are there, so a round starts from zeros, as at power-on.
- **Kept progress:** one game's saved state (112 bytes, LANTERN), the items (PALACE's level, DRAW, BADGE), LEAP's level (a mark among the records, cleared with them), and an
  `onLeave` hook the engine calls before the board leaves a round in any way (B + A, sleep, idle on USB).

### 5.10 Two boards: the radio link (`radio_phy.cpp`, `radio.cpp`, `link.cpp`, `engine_two.cpp`)

![Two boards over the radio](img/10-two-boards.svg)

- **Pairing:** both owners open the same two-board game and hold the boards together. The boards announce themselves
  (HELLO) on the advertising channels 37, 38 and 39 and pick the strongest neighbour, so two boards held together pair with
  each other and not with a pair across the room. Boards pair only for the same game.
- **The session:** a frame each way 50 times a second, on a different channel each frame among six BLE data channels in the
  gaps between Wi-Fi channels 1, 6 and 11 (2424, 2448, 2450, 2474, 2476, 2478 MHz), with an access address of the pair's
  own, so no phone decodes them and two pairs side by side don't hear each other. 1M PHY. Each frame has 16 bytes of game
  data each way (`kc.h` gives a game one 32-bit number each way, 10.7).
- **Player 1 is the referee:** where the boards could see things differently, player 1 decides and tells player 2.
- **On air** every packet is a legal BLE advertisement nobody can connect to: manufacturer data under company ID 0xFFFF
  (the Bluetooth SIG's value for tests), "KC" and a protocol number. The board's address is worked out from the chip's
  factory address, the same at every start.
- **While the radio is on:** no sleep, no pause and no saves; on the cell `FULL` shines at 128 units instead of 512 (the
  supply carries the radio and the matrix together).

---

## 6. The two bootloaders

### 6.1 Why two

The chip has **WCH's bootloader** in ROM: it can't be erased, so it is the rescue that always works. But it needs a driver
on Windows, quits when nobody talks to it, scrambles its packets, and needs a tool or a page to talk to it. So the board
also has **our bootloader**, at the start of the flash: it shows up as a USB drive, needs no driver and no browser, and
takes a file dragged onto it.

| | Our drive | WCH's bootloader |
|---|---|---|
| How in | Hold **Down**, plug in USB | Hold **B**, plug in USB |
| Shows as | A drive called **KC-USB** | A USB device (4348:55E0) only a tool can talk to |
| Driver | None on any system | None on macOS and Linux; a one-time WinUSB step on Windows |
| Takes | A `.uf2`: the system and games | A `.bin`: the whole flash from address 0, our bootloader included |
| Writes | 0x4000-0x6FFFF only | From 0 |
| Can be broken | By a rescue cut half way (then the rescue again) | Never |

### 6.2 Our bootloader: the KC-USB drive (`firmware/boot/`)

**What the computer sees:** a USB mass-storage device with a FAT16 disk of about 4 MB, called **KC-USB**, holding two
files: `INFO_UF2.TXT` (the board's model, `KeyChainino KC-USB`, the `Board-ID: KC-USB` that UF2 tools read, and a
status line) and `INDEX.HTM` (a link to keychainino.com). The disk is
made up as the computer reads it; nothing of it is stored. A file copied onto it is never kept as a file: the bootloader
looks at every 512-byte sector written for UF2 blocks and ignores everything else. So other files seem to copy and then
vanish.

**What the board shows:** an arrow pointing at the cable while it waits; a pile of dots falling from the top into the next
free place as blocks arrive; a tick when the file is in and checked, and the board restarts into it; a cross when a file is
refused (the drive stays for another). **B** pressed and let go leaves the drive without a file, when the flash holds a
complete system. Unplugging restarts the board.

**A UF2 block** (Microsoft's format, as on the Raspberry Pi Pico) is one 512-byte sector: two start magics, flags, the
target address, the payload's size, the block's number and the file's total, a family ID, 476 bytes of which the first 256
are the payload, and an end magic. The drive takes a block only if:

- its flags say it has a family ID and the family is this board's, **0xEA6C72DB** (a file for another board gets "refused,
  it is for another board");
- its payload is 256 bytes, at an address inside 0x4000-0x6FFFF.

**How it writes:** the system's header sector (4 KB from 0x4000) is erased first, so the old image stops counting the
moment a new one starts; each 4 KB sector is erased the first time a block for it arrives; every page is read back; no
word is written twice. Blocks may come in any order and repeat. When every block of the file has arrived, it checks the
system's header and sum (6.3), and only then writes the **commit word**. Then the tick and a restart.

**Why it can't be bricked by a bad file:** until the commit word is written, the start-up doesn't run the system: it opens
the drive. A file cut short, damaged, for another board, or built for address 0 (no header) never starts.

**`INFO_UF2.TXT`'s last line** says what happened to the last file: `Last file: written and checked, 1039 blocks.`, or
`refused at block n of m,` and why (outside the games' area, blocks not 256 bytes, too big, the flash did not take it, no
KC-USB header for this board, the sum is wrong). macOS keeps its first copy of the file even after the drive is unmounted:
to see a new status, read it on another system, or before copying anything.

**It runs from RAM:** the drive's code copies itself into RAM before it starts (from flash a USB packet took 930 µs and the
matrix flickered; from RAM about 20 µs). TMR0 keeps scanning the matrix, even while the flash is busy.

**It is frozen once boards ship:** uploads can't replace it, only a rescue can. Every number in `firmware/src/kcboot.h`
(the layout, the header, the family) is a promise every later firmware keeps.

### 6.3 The image header and its checks (`firmware/src/kcboot.h`)

The system carries a 32-byte header at **0x4100**, right after its vector table:

| Word | Name | Value |
|---|---|---|
| 0 | `magic` | 0x3150414B ("KAP1") |
| 1 | `family` | 0xEA6C72DB, the board's UF2 family |
| 2 | `base` | 0x4000, where it is linked (an image linked at 0 has no header, so it never counts) |
| 3 | `length` | Bytes from `base`, a multiple of 256: the system alone, not the game files after it |
| 4 | `sum` | The image's fingerprint (below) |
| 5 | `commit` | `~sum` once the image is in and checked; erased in a file. The drive writes it last |
| 6 | `version` | |
| 7 | `spare` | |

The **end word**, the image's last word (`base + length − 4`), is `~sum` too, in every file. A rescue writes the whole flash
from 0 in order with the commit already in it: an upload cut short then has the commit but not the end word, so it doesn't
start either.

**The sum:** start from the length in words; add each 32-bit word times an odd weight (2i + 1, i its index from `base`),
modulo 2³²; the sum word, the commit word and the end word count as 0. Any word changed changes it (odd weights are
invertible), and so do two words swapped or an erased page. It is a check that what was written is the image, not a
defence against anyone. `firmware/tools/kc_image.py check FILE` checks a `.uf2`, a `.bin` from 0x4000 or a whole image.

The start-up runs the system only when the header fits this board, the commit is `~sum` and so is the end word. It doesn't
recompute the sum at every start (the drive and the updater did when they wrote it).

The sum covers **the system only**. The game files in the library are checked one by one by the menu (9.3), so taking a
game out never makes the bootloader refuse the image.

### 6.4 WCH's ROM bootloader: the rescue

It lives in the chip's protected area from 0x78000, runs first at every power-on (4.1), and can't be overwritten by
anything: so the rescue works whatever is in the flash, an empty or broken bootloader included.

**Two ways in:**

1. **B + USB with the cell in** (the board running anything that still starts: our bootloader, or a system): the firmware
   jumps into it, patched (6.5). The rescue light shows (below). It stays until the cable comes out.
2. **The last resort, the cell out:** take the cell out, **wait about a minute** (2.4: the capacitors keep a sleeping chip
   powered; plugging in before then isn't a power-on and the ROM doesn't look at B), hold B, plug in. The ROM runs as WCH
   made it: no light, and it gives up after about 10 s if nothing talks to it (about a minute once a tool has said hello;
   each packet starts the count again; both worked out from its clock, not measured).

**What it speaks:** USB vendor 4348, product 55E0 (some WCH chips 1A86:55E0), bulk transfers of up to 64 bytes, its
commands identify (0xA1), the key (0xA3), erase (0xA4), program (0xA5), verify (0xA6), read the settings (0xA7), write the
settings (0xA8) and end (0xA2), the data scrambled with a key worked out from the chip's unique ID. It erases from address
0 and writes from 0, so a rescue always writes **the whole flash image**: our bootloader, the system and the stock games
(`kcusb.bin`, about 355 KB), and also puts the drive back.

**The tools:**

- KC Studio's **Firmware** tab ▸ Rescue (WebUSB: Chrome or Edge on a computer), with the stock image inside;
- `firmware/tools/wch_flash.py` (`make flash`): waits up to 180 s for the board, writes and verifies, and never writes
  the settings;
- `firmware/tools/wch_config.py`: reads and decodes the settings (2.9).

Other tools for WCH's bootloader work with the ROM entered at power-up. Behind the jump (6.5) the settings read as zeros,
and writing them is refused.

### 6.5 Our patch of WCH's bootloader (`firmware/src/kcrom.h`)

With the cell in, plugging in doesn't reset the chip, so the ROM never sees B. The firmware therefore copies WCH's
bootloader (version 2.30) into RAM, patches the copy, and enters it as the ROM's own start-up would:

| # | Patch | Why |
|---|---|---|
| 0 | It runs at its own 48 MHz | The copy otherwise ran at our 16 MHz |
| 1 | It stays while VBUS is high, and leaves within a moment of the cable coming out | Unpatched it left after ~27 s untouched, often in the middle of a Windows driver step |
| 2 | It gives the chip's real unique ID | A jumped bootloader can't read the information flash the normal way and gave zeros |
| 3 | A request waits until the previous reply is read | So tools can keep 8 packets in flight (much faster through a VM) without losing a reply |
| 4 | Left (PA9) stays an input | Its serial port's TX is PA9: pressing Left shorted it to ground |
| 5 | Its serial programming is off | Its RX is PA8, Right: a press could start a frame read that waits forever |
| 6 | Writing the settings (0xA8) is refused, nothing touched | Behind a jump it erased the start of the code flash (our bootloader) before failing |
| 7 | **The rescue light** | The matrix's middle row breathes: a bar grows from the two middle LEDs to the whole row and back, about once a second, twice as fast while a tool writes; it pauses while the flash is erased |

Each patched place is checked against what version 2.30 has there; if any differs, only the download pin's patch goes in
(the bootloader then stays, at 16 MHz, with none of the rest). The facts come from a dump of the ROM. The jump itself is made only when the ROM's fingerprint is 2.30's (`C493D19A`); for any other version the board shows a cross
for 1.5 s and carries on. INFO's `boot=` (7.3) gives the fingerprint of the chip's bootloader.

When the cable comes out, the jumped bootloader restarts the board, which then sleeps (Left + A).

---

## 7. The USB link

### 7.1 What it is

On USB the system is also a **serial port** (USB CDC ACM, `firmware/src/usbcdc.cpp`, on the USB core `usbdev.cpp` that the
drive and the updater share): every desktop system has its driver.
A web page opens it with **Web Serial** (Chrome, Edge, Opera; not Firefox or Safari, not phones), and so does
`firmware/tools/kc_link.py`. The serial number is the chip's unique ID. A charger or a power bank never talks to it, so
nothing changes there.

The board answers **from the menu** (the carousels, TOOLS, the settings). The first command brings up the connected
picture: a computer on the board's screen, with a light that blinks at each command. The board stays there until the page
says BYE, the browser closes the port, the cable comes out, or the owner presses **B**. In a game or a tool every command is
answered `err busy`: a round is never ended from the computer (leave it with B + A). An alarm rings over the picture as over
a game.

### 7.2 The protocol (`firmware/src/usblink.h`)

- Lines of ASCII ended by LF (or CR), at most 255 characters; empty lines are ignored.
- Each command gets zero or more data lines, then one line starting `ok` or `err <why>`. One command at a time: wait for
  that line before sending the next.
- Numbers are decimal unless called hex; hex is two digits a byte, either case.

### 7.3 The commands

| Command | Answer |
|---|---|
| `INFO` | `ok fw=kcusb proto=3 ver=1.1 family=EA6C72DB uid=<16 hex> image=<8 hex> boot=<8 hex> saves=<bytes> items=16 item_max=116 clock=<0/1> api=1`: the link's protocol, the firmware's version, the board's UF2 family (the one in every image's header, 6.3), the chip's ID, the system's sum, WCH's bootloader's fingerprint, the save area's size, the clock set or not, the KC API's version |
| `GAMES` | One line a card, `g <index> <save slot> <flags hex> <record> <NAME>`, then `ok n=<cards>` |
| `SAVES` | The whole save area, one line per 64 bytes, `s <offset hex> <128 hex>`, then `ok n=<bytes>`: a backup |
| `ERASE` | The whole save area erased (a restore's first step); from here the board restarts when the session ends |
| `WRITE <offset hex> <hex>` | Up to 64 bytes into the save area, offset and length multiples of 4, onto erased flash only: `ok`, `err not_erased`, `err argument`, `err flash`. A backup's erased stretches read F3F9BDA9 (3.1) and needn't be written |
| `RESTART` | `ok`, then the port goes and the board starts again as from a reset |
| `ITEM <id>` | `ok <hex>`, or `ok` when empty |
| `ITEM <id> <hex>` | Stores one of the owner's items: 0-7 a DRAW picture (72 bytes exactly), 8 BADGE's text (1-32 bytes, 0x20-0x7F). The others are the firmware's: read-only here |
| `TIME` | `ok t=<seconds since 2000-01-01 00:00, local time>`, or `ok t=-` when the clock isn't set |
| `TIME <seconds>` | Sets the clock, as the CLOCK card does (the trim learns from it) |
| `DRIVE` | `ok`, then the port goes and the drive opens, as Down + USB |
| `UPDATE <length hex> <sum hex> <family hex>` | The firmware update (8) |
| `LIB` | The library's game files in flash order, `l <address hex> <length hex> <kind> <record> <NAME>` (kind 0 a GAME, 1 a TOOL, 2 a GAME_FOR_TWO), then `ok n=<games> base=<hex> end=<hex> align=<hex>` |
| `LIB ERASE <address hex> <length hex>` | Erases the library's pages from that address (a multiple of 256) as far as length needs: `ok`, `err argument` (outside the library), `err used` (it meets a game: remove it first), `err flash` |
| `LIB WRITE <address hex> <hex>` | Up to 64 bytes of a game file onto erased flash, address and length multiples of 4, read back: `ok`, `err argument`, `err used`, `err flash` |
| `LIB REMOVE <address hex> [KEEP]` | Takes the game file there out: its header's page first (from then on it is no game), then the rest, and its record and save, unless `KEEP` (a new version is going in) |
| `BYE` | `ok`: back to the menu |
| anything else | `err command`; too long `err length`; in a game or a tool `err busy` |

A session, from a terminal program or a script:

```
> INFO
< ok fw=kcusb proto=3 ver=1.1 … clock=1 api=1
> TIME
< ok t=849038400
> ITEM 8 48454C4C4F
< ok
> BYE
< ok
```

### 7.4 What it costs

About 100 bytes of RAM all the time (the port's buffers); the line, the replies and their parsing use the game pool during
a session, when no game runs. Each USB packet's interrupt holds the scan off about 40 µs; the connected picture uses bright
levels, where that is a few per cent of a frame's light.

---

### 7.5 Who can talk to the board

The link has no password. Whoever opens the board's serial port gets every answer above: `SAVES` gives the records,
the DRAW pictures, the BADGE text, the alarm's settings and the chip's ID, and the commands that write (`UPDATE`, `LIB`,
`ERASE`, `WRITE`, `ITEM`, `DRIVE`) change the board without a press on it. Nothing the board keeps is a secret, and on
your own computer the one who opens the port is you. What keeps others out is the browser and the computer:

- **A web page** reaches the board only through Web Serial, and only after you pick the board in the browser's own
  list, for that site. KC Studio lets go of the board when you press Disconnect or leave the page, so it asks again on
  your next visit and no page keeps your board between visits. Until then it takes back the same board (by its chip's
  ID) when you plug it in again.
- **A program on the computer** can open the port like any serial port. A board is as safe as the computer it is
  plugged into.

## 8. Updating the firmware over the link

The system can't rewrite the flash it runs from. So on `UPDATE` it stops everything, copies **the updater** (a small
program of its own, 9 KB, `firmware/updater/`, carried inside every image) into RAM over its own RAM code and data, and
jumps to it. The updater keeps the same USB port open (the computer sees no unplug), takes the image raw, and writes it
with the bootloader's own writer and flash code: the header's sector erased first, the commit word last, the drive's
falling pile on the matrix.

1. The page sends `UPDATE <length> <sum> <family>`: `length` is everything it will send (the system and the stock game
   files after it, as the `.uf2` carries them), `sum` the system's header's.
2. The board checks before touching anything: the family is this board's (`err family`), the length a multiple of 256 that
   fits (`err argument`), the updater whole (`err updater`). Then `ok`.
3. The page sends the bytes, raw. The chip holds each 64-byte USB packet back until the flash has taken the one before, so
   nothing is lost and nothing needs to be resent. The flash writes (about 58 KB/s) set the pace: **about 6 s** for the
   whole stock image.
4. One line: `ok` (written, checked, committed), or `err header`, `err flash`, `err sum`, `err timeout` (no byte for 3 s,
   5 s before the first). Then the board restarts: into the new firmware after `ok`; into the old one after `err header` or
   a stop before the first 512 bytes; otherwise into the drive, because there is no commit.

**Your own games.** The stream is written over whatever lies in its way, and a game can lie there: where a stock game was
taken out, or where the stock games of an older firmware ended. So KC Studio lists the library first (`LIB`, and `GAMES`, whose
flag 0x10 marks a game that isn't a stock one), ends the stream before the first of yours, and installs the remaining stock
games one at a time around it (9.6). A stock game with no room, or with the name of one of yours, stays out, and the page says so. `kc_link.py`
does the same, but has the stock games only as the `.uf2` places them: one whose place yours has taken stays out. The drive and the
rescue don't look: they write the whole image.

If anything cuts it half way (the cable, a closed tab), the board opens the drive: drag the `.uf2` onto it. **The bootloader
and the saves are never touched by an update**, so records, pictures and the clock's settings stay.

`python3 firmware/tools/kc_link.py --update FILE` does the same from a terminal (a `.uf2` or a `.bin`): it compares the
file's family with INFO's `family=` first, keeps your own games, and checks the library afterwards.

The board checks that an image is whole and made for the KC-USB, not who made it: a firmware file is a program (9.9).

---

## 9. The library and game files

![A game file inside](img/11-game-file.svg)

### 9.1 What a game file is

Every game is a **game file**: its code, its constants and its variables' starting values, linked on its own, not with the
system. It calls the system only through **one table of C functions** whose address the system keeps at **0x4120**. So a
game file doesn't depend on which build of the system it lands on: only on the table's version and the addresses in
`firmware/src/kcabi.h`. The stock games are game files too, so the owner can take any of them out and put it back.

### 9.2 The header (`struct KcGame`)

The file's first bytes, pointers only, so that both compilers that meet here (GCC for the system and the stock games,
clang in KC Studio) lay it out the same way:

| Field | What |
|---|---|
| `magic` | 0x4147434B ("KCGA") |
| `api` | The table's version it was built for (1) |
| `kind` | 0 a GAME, 1 a TOOL, 2 a GAME_FOR_TWO |
| `format` | 1 for a `kc.h` game; 2 for a stock game, which has a second part (its engine `GameDef`, its record slot in the stock saves, its saved-state tag and item, its RAM code) |
| `base`, `end` | Where it lies, and the end of its flash |
| `name` | Capitals, digits and spaces, 1 to 16. The game's identity: its record and save go by it |
| `icon` | 11 rows of 12 characters, or none (the menu then shows the name's first letter) |
| `intro`, `win`, `lose` | Its melodies, or none |
| `score` | Where its score is |
| `setup`, `loop`, `leave` | Its functions (`leave` may be none) |
| `dataLoad`, `dataStart`, `dataEnd`, `bssEnd` | Its variables: starting values copied in, then zeros |
| `initStart`, `initEnd` | Its constructors |

### 9.3 Where game files go, and how the menu finds them

The library runs from **0x20000 to 0x6FFFF**. A game file starts on a 4 KB boundary and is at most 128 KB (LANTERN, the
biggest, is 68 KB); its space runs to the next boundary after its end, and the rest of the library is free. The system
looks at each 4 KB boundary for a valid header and skips a game's space. Before showing a card it checks the header: it
lies where it says, every pointer is inside the file or the pool, the name is valid, the `api` isn't newer than the
system's. A damaged or half-written file is simply no card. These checks catch damage, not intent (9.9).

**The menu's order is the flash's order:** the library's GAMEs and GAME_FOR_TWOs are cards before TOOLS, its TOOLs are in
the TOOLS carousel, both in the order they lie. Owners' games go after the stock games.

### 9.4 Moving a game: the fix-ups

A game is linked at 0x60000 but may be installed on any 4 KB boundary. The build links it **three times**: at 0x60000,
4 KB higher and 56 KB lower. The words that moved by 4 KB between the first two links are exactly the ones that hold an
address inside the game (the header's pointers, a table of pointers, an instruction's upper 20 bits, a `lui`); the third
link checks that rule word for word. Their offsets are listed after the game in the `.kcg` file. **Moving a game by d, a
multiple of 4 KB, is adding d to each of those words**: an address's lower 12 bits never change, so neither does the
instruction that adds them. The pool's addresses and the table's are the same wherever a game lies (the compilers are told
`-mcmodel=medlow`: addresses as `lui` + `addi`, never relative to the code). The installer applies the fix-ups for the
place it picked; the board only checks the header. A game has 10 to 15 of them.

### 9.5 The `.kcg` file

The game file's bytes (from its `base` to its `end`), then the fix-ups, which the installer reads and never writes to the
flash: the word `KCFX`, the count (32-bit), then that many 16-bit offsets from the file's start, rising, padded with zeros
to 4 bytes. A file over 64 KB uses `KCFY` and 32-bit offsets. `firmware/tools/kc_game.py check FILE.kcg` checks one and
tries it at the library's first and last place.

### 9.6 Installing and removing

Over the link (7.3): find free space on a 4 KB boundary (`LIB`), `LIB ERASE` it, `LIB WRITE` the file with its fix-ups
applied, **the first 64 bytes (with the magic) last**, so a cut install leaves no game; then `RESTART`. A new version of a
game (the same name) goes in after `LIB REMOVE <old> KEEP`, so it keeps its record and save; look for its room first, counting
the old one's, or a version that doesn't fit costs the one that was there. A game's space can't be written
over (`err used`). Installing takes under a second; KC Studio does it all with **Upload to the board** or **Choose a file**,
`kc_link.py --game FILE.kcg` and `--remove NAME` from a terminal.

Taking a game out is done from KC Studio or `kc_link.py` only, not from the board itself. A stock game taken out comes
back with the next stock update.

### 9.7 Records and saves of the library's games

Each game's record and its save (up to 100 bytes) are in one of 24 logs (3.2), under the game's id: its name's FNV-1a
hash. Another game finds neither; renaming a game makes it a new game; a new version, wherever it lies, finds both. Taking
a game out empties its log (not with `KEEP`). With all 24 logs in use, a game no longer in the library gives its log up;
if all 24 are of games still there, a 25th keeps no record (KC Studio says so as it goes on).
The stock games keep their records in the stock slots, as before they were game files. The `SAVES` backup carries
everything.

### 9.8 The table's version

The table only grows: a new version adds entries at the end and never changes one, so a game built for version n runs on
every system of version n or later, and a system refuses a game whose `api` is newer than its own. The stock games use a
second list of about 90 system functions (`firmware/src/stockabi.txt`, append-only: the line number is the entry), reached
through small stubs; they are updated together with the system, so only `kc.h`'s part is a promise to owners.

### 9.9 Game and firmware files from someone else

**A game file or a firmware file is a program, and it runs with the whole chip.** A game file's code runs in the chip's
machine mode like the system's own; nothing walls it off. Every check in this guide (the image's header, family and
sum, 6.3; a game file's header, 9.3) is there to catch a damaged or wrong file, not a file made to do harm. Such a file
could erase the saves, overwrite the bootloader, or make the board a USB keyboard that types on your computer.

So:

- **Install files only from people you trust.** KC Studio says so before it installs a game or firmware file that was not
  built in the page; a game you build in the Code tab installs with no warning.
- **Your own games are safe to try** (12): they do only what your code says, and a mistake is caught by the watchdog, the
  drive or the rescue.
- **A firmware someone else built** from the public sources is as trustworthy as the person who built it. Build it
  yourself from the repository when you can.
- If a file did something wrong, the rescue (6.4) writes the whole flash back: the bootloader, the system and the stock
  games.

---

## 10. The KC API (`kc.h`), every call

`kc.h` is the one header a game includes. The code guide teaches it with examples; this is the list. Lights are `OFF`,
`DIM`, `MEDIUM`, `BRIGHT`, `FULL` (0-4); buttons are `BUTTON_UP`, `BUTTON_DOWN`, `BUTTON_LEFT`, `BUTTON_RIGHT`,
`BUTTON_A`, `BUTTON_B`, joined with `|`, or `BUTTON_ANY`.

### 10.1 The game

| Call | What |
|---|---|
| `GAME("NAME")`, `TOOL("NAME")`, `GAME_FOR_TWO("NAME")` | What it is and its name (capitals, digits, spaces; 1 to 16). A TOOL has no score and sits in TOOLS |
| `ICON(picture)` | Its menu icon: 11 rows of 12 characters, as `drawImage()` reads them |
| `INTRO_TUNE(m)`, `WIN_TUNE(m)`, `LOSE_TUNE(m)` | Its melodies (10.5) |
| `void setup()` | A round starts: the screen is clear, the variables are as written in the file |
| `void loop()` | 50 times a second: move things, then draw the whole picture |
| `void leave()` | Optional: the player is leaving (B + A, sleep): save what must be kept |
| `score` | The round's score, 0-65535 |
| `win()`, `lose()` | The round ends when this `loop()` returns |
| `record()` | The best score of this game on this board (0 if none) |
| `keepAwake(on)` | While on, the round never sleeps or leaves for want of a press (something to be watched) |

### 10.2 The screen

12 × 12, x 0-11 left to right, y 0-11 top to bottom. Anything outside is left out. Nothing shows until `loop()` returns (or
`delay()`, `scroll()`), and the picture stays from one `loop()` to the next until cleared or drawn over.

| Call | What |
|---|---|
| `clear()`, `fillScreen(light)` | Every light off, or at one step |
| `drawPixel(x, y, light = FULL)`, `getPixel(x, y)` | One light; its step (OFF outside the screen) |
| `drawLine(x0, y0, x1, y1, light)` | |
| `drawRect(x, y, w, h, light)`, `fillRect(…)` | The outline, or filled |
| `drawCircle(x, y, r, light)`, `fillCircle(…)` | |
| `drawImage(x, y, width, picture [, light])` | A picture as text, a character a light: `.` or space left as it is, `0` OFF, `1`-`4` DIM to FULL, `#` FULL; given a light, every lit character at that light |
| `drawChar(x, c, light)`, `drawText(x, text, light)` | Letters 7 rows tall in rows 2-8, standing still; `drawText()` returns the column after the last |
| `drawNumber(xRight, y, n, light)` | Digits 3 wide and 5 tall, the last ending at column `xRight`, the top row at `y`; three fit across; 0-65535 |
| `scroll(text)`, `scrollNumber(n)` | Scrolls it across and returns when it has gone by (any button skips it; counted as game time) |
| `invertScreen()` | Bright for dark: a flash when hit |
| `shiftScreen(dx, dy)` | Moves the whole picture; what comes in is dark |
| `SCREEN_WIDTH`, `SCREEN_HEIGHT` | 12 |

### 10.3 The buttons

`pressed()` and `released()` are true in the one `loop()` after it happened, however often that `loop()` asks; a press
shorter than a `loop()` is never lost. **B + A held together is the KC's exit**: never ask the player to hold both.

| Call | What |
|---|---|
| `pressed(b)`, `released(b)` | Went down, came up |
| `held(b)` | Down now |
| `repeated(b)` | A press, then again while held: after 0.3 s, every 0.12 s |
| `heldTime(b)` | How long it has been down, ms (0 if up) |
| `dx()`, `dy()` | The D-pad as −1, 0, +1 (y grows downwards) |
| `slide(everyMs = 60)` | Left / Right for something on a row: a tap moves exactly one pixel; held, it carries on after 0.12 s, a pixel every `everyMs`. Call it once a `loop()` |

### 10.4 Time and chance

| Call | What |
|---|---|
| `millis()`, `frames()` | Game time since `setup()`, in ms and in `loop()`s; it stops in the pause |
| `every(ms)` | True once every `ms` of game time |
| `delay(ms)` | Shows the picture and waits, for short waits (up to half a second or so; counted as game time; B + A still leaves). Keep time with `millis()` or `every()` for anything longer |
| `random(max)`, `random(min, max)` | 0 to max − 1; min to max − 1 |
| `LOOP_MS` | 20 |
| `min`, `max`, `constrain`, `abs` | As in Arduino |

### 10.5 Sound

| Call | What |
|---|---|
| `tone(hz, ms)` | A beep, up to 2 s |
| `sweep(fromHz, toHz, ms)` | A slide: a jump, a laser, a fall |
| `noise(hz, ms)` | A rough sound: a crash |
| `play(melody)` | A melody, played while the game goes on; a new one replaces it |
| `playing()`, `stopSound()` | Still sounding; all of it, now |
| `noteOn(hz)`, `noteOff()` | A held note, over everything (call `noteOn()` every `loop()` while the button is down) |
| `NOTE_C4` … `NOTE_DS8` | Arduino's pitches |

A melody is text: `"C6 E6 G6 C7"` (a letter, `#` or `b`, the octave), `"C6:2"` two beats, `"R"` a rest, `"T180"` 180 beats
a minute from here (it starts at T240), an octave left out is the last one written. At the EFFECTS volume melodies are
silent and effects are heard: anything the player must hear is an effect. Original music only, or tunes in the public
domain.

### 10.6 Saving

| Call | What |
|---|---|
| `save(thing)`, `load(thing)` | Keeps a variable or a struct (up to 100 bytes); puts it back (false if nothing is kept) |
| `saveBytes(p, n)`, `loadBytes(p, n)` | The same with a pointer and a length |
| `forget()` | Deletes what this game kept |

A save takes a moment (a few ms; up to about 30 when a page must be erased), the picture staying lit: save when something
is done, never every `loop()`. Nothing is saved during a
two-board game.

### 10.7 Two boards

| Call | What |
|---|---|
| `player()` | 1 or 2; player 1 is the referee |
| `send(n)` | Tells the other board a 32-bit number; it keeps hearing it until it changes |
| `received()` | The other board's latest number (0 until it sends one) |

`setup()` and `loop()` run on both boards in step: `loop()` number 100 on one is number 100 on the other. `win()` and
`lose()` end the match on that board, with no score or record; player 1 works out who won and tells player 2. When a match
ends the link stays up 0.6 s so the other board hears it, then both offer a rematch (A on both) or the menu (B).

### 10.8 The clock

`clockIsSet()`, `hour()`, `minute()`, `second()`: the time of day once the owner has set it (the CLOCK tool, or KC Studio).

### 10.9 Limits

- **Variables: 1,152 bytes** in all (a `uint8_t` 1, an `int` 4). `const` data stays in flash and doesn't count.
- **Every round starts fresh:** the variables go back to the values written in the file, then constructors run, then
  `setup()`. Unlike Arduino, `setup()` runs at every round, not once per power-on; anything meant to last goes in the save.
- **No `Serial`, no pins, no heap.** `float` works, slowly and with a lot of room: whole numbers are better.
- **One file per game.** The name is its identity: renaming a game starts its record afresh.

---

## 11. Writing a game on the engine, as the stock games are

The 27 stock games are written in C++ against the engine's own headers (`gfx.h`, `input.h`, `sound.h`, `engine.h`), which
give more than `kc.h`: byte tunes, saved state, items, the radio's sessions, a scroller that never blocks. `firmware/GAMES.md`
is the full guide; here is the shape.

### 11.1 The files

- `firmware/src/games/game_<name>.cpp`: everything the game needs (state, logic, drawing, icon, name, tunes, effects),
  ending with its `GameDef`:

  ```cpp
  static const char NAME[] PROGMEM = "BRICKS";
  static const char LABEL[] PROGMEM = "SCORE ";      // before the score at the end
  static const uint16_t ICON[12] PROGMEM = {...};     // 12 rows, bit x = pixel x; row 11 empty
  extern const GameDef GAME_BRICKS = {bricks::reset, bricks::frame, NAME, LABEL, ICON,
                                      TUNE_INTRO, TUNE_LOSE, TUNE_WIN, 0};
  ```

- A row in `firmware/stockgames/games.txt` (name, source, `GameDef`, record slot, kind, keep-area offset, saved-state tag
  and item): its order is the menu's. A row in `firmware/src/games/registry.cpp` too, for the host tests.
- `firmware/test/test_game_<name>.cpp`: its tests. A bot in `simulator/tools/human/bots/<name>.mjs`.

**A record slot is the game's for ever:** never renumbered or reused. A game may call only the functions listed in
`firmware/src/stockabi.txt`; the build names a missing one, which is added at the end of the list. Variables never go in
that list.

### 11.2 The rules

- **`reset()`** sets up a round (the screen is already clear). **`frame()`** advances 20 ms, draws the whole picture
  (starting with `gfx::clear()`) and returns `GAME_ON`, `GAME_LOSE` or `GAME_WIN`. The score is `engine::score`.
- **State in the pool:** one struct, `GAME_POOL(Pool)`, reached as `P.name`; no initialisers (set values in `reset()`).
  Constant tables stay `static const … PROGMEM`. Nothing on the heap.
- **Pacing** with a millisecond accumulator; positions that move by fractions in 1/256 pixel.
- **Short blocking effects** with `engine::wait(ms)` (up to ~0.5 s): it keeps polling and feeding the watchdog. Never
  `while` on a button. Never call `input::poll()`, `display::flush()`, `power::` or `save::`: the engine owns them.
- **Lights:** two things the player must tell apart get different lights (`BR_HIGH` and `BR_BRIGHT` look the same); what
  you hit or avoid is at `BR_MID` at least; big areas at `BR_MID` or below, `BR_MAX` for the few pixels that matter.
  `tools/level_dump.sh GAME` prints a game's pictures as digits with the light and the current.
- **Controls:** the D-pad moves, A is the main action, B the second; never B + A held together; a game must be winnable or
  losable with only what its brief says.
- **Sound:** an intro jingle (0.5-1.5 s), a lose tune and a win tune where it can be won, short distinct effects pitched for
  the piezo (1-4.5 kHz); no music looping during play; original music or public domain only; the volume is never the
  game's. Use `sfx()` or `hold()` for what must be heard at EFFECTS.
- **Kept progress:** `engine::loadState` / `storeState` (112 bytes, one game on the board), or an item; set
  `engine::onLeave` to save the exact position.

### 11.3 Done means played

`make` with no warnings, `make test` passing (with the game's own tests: the controls do what the brief says, the round can
end, the score counts; and every game under random players), and **played like a person on the simulator**: by hand as a
newcomer, then with its bot for ten rounds or so (13.4). What was found is written down, and each fix gets a test. The tests prove the rules; playing finds what they can't: a paddle a tap moved three pixels, shots that hit before they
could be seen, a round that never ended.

---

## 12. Making a game with an AI

You can make a KC-USB game with an AI. Most of the stock games' rework and the newer games were made that way: a coding
agent (Claude Code) working in the repository, with a person saying what each game should be and playing it.

**Two ways, by what the AI can do:**

- **A chat** (one you paste code into): for a `kc.h` game in KC Studio. Give it `code-guide.md` and `kc.h`, and a brief.
  Paste what it writes into KC Studio and **Run**; paste the compiler's message back when it fails. It can't run the game,
  so your eyes on the simulated board are its only test.
- **A coding agent** (one that reads and edits the repository's files and runs commands): for anything, a stock-style game
  included. It can build, test and play the game on the simulator itself. Claude Code is the one used and tested; others
  should work the same way.

**With a coding agent, in order:**

1. Start it in `firmware/`. It finds `AGENTS.md` there (Claude Code reads `CLAUDE.md`, which points to it): the rules,
   the commands and what "done" means, so it needs no telling. Then it reads `GAMES.md` (or `code-guide.md` and `kc.h` for
   a `kc.h` game).
2. Give it a short brief: what is on the screen, what each button does, how a round ends, what scores. Name a game that is
   close ("like BRICKS, but …").
3. Ask for the whole game: the game's file, its rows (11.1), its tests and a bot.
4. It isn't done until it builds with no warnings, passes `make test` and has **played the game like a person** on the
   simulator (13.4). "It builds" is not done.
5. Play it yourself: in the simulator or KC Studio first, then on the board.
6. Ask for one change at a time, and say what you *saw* ("the paddle jumps two pixels a tap"), not how to fix it. Only a
   person can say whether it is fun.

**Why it is safe to try:** a game that hangs is restarted by the watchdog within about 2 s; a firmware that won't start
leaves the drive open; and the rescue writes the whole flash back. These guard against mistakes. They don't guard against a
file made to do harm, so an AI's code, like anyone's, is yours to read and test before it goes on a board.

**Sharing a game:** send the `.kcg` (or the `.uf2` for a whole firmware). Whoever gets it should know where it comes from
(9.9).

---

## 13. Building and testing

### 13.1 What you need

- **The toolchain:** the xPack `riscv-none-elf-gcc` 14.2.0-3 (`firmware/README.md` says where it goes); `make`; Python 3.
- **For the simulator:** Node.js; for its page check, Chrome (headless).
- A board and a USB data cable, for the real thing.

### 13.2 `make` in `firmware/`

| Command | What |
|---|---|
| `make` | The bootloader, the system, the 27 stock game files, and the files to upload, in `build/` |
| `make test` | The host tests (about 550), under AddressSanitizer and UBSan, a few seconds; `make test T=scan` runs those whose name has "scan" |
| `make flash` | `kcusb.bin` through B + USB (`tools/wch_flash.py`, waits up to 180 s) |
| `make bootloader`, `make updater` | Each alone |

**The files:**

| File | What | For |
|---|---|---|
| `kcusb.uf2` | The system and the stock game files, as UF2 blocks from 0x4000, the commit erased | The drive, the update |
| `kcusb.bin` | The whole flash from 0: the bootloader padded to 16 KB, the system sealed and committed, the game files | The rescue, the simulator |
| `kcusb.elf`, `.hex` | The same, with every symbol | Debugging, the simulator |
| `kcusb.map`, `.lst` | Where everything is; the disassembly | Looking up an address (5.6) |
| `stockgames/<NAME>.kcg` | Each stock game alone | Putting one back |

Apple's `make` keeps timestamps to the second: after big changes `rm -rf build` before building.

### 13.3 The host tests

`make test` builds the firmware's own sources for the Mac (or any computer) with only the hardware layer swapped for
`test/hw_host.cpp`: virtual time, scripted buttons and USB, and an emulated flash that can lose power at any operation.
They cover the scan (every LED's light over a whole frame), input, the saves (a power cut at every flash operation), power
and sleep, sound, the menu, the engine, the bootloaders' writers, the link's commands, the KC API, the radio link over a
simulated air, and every game (its own tests, and random players that must end or leave each round within 60 s of virtual
time with no memory error).

### 13.4 The simulator (`simulator/`)

A web page that runs the **real firmware binary** instruction by instruction on an emulated CH592X, wired to a model of the
board. `make` in `simulator/` builds `index.html`; open it in a browser, it needs no server. It models the QingKe core (RV32IMAC, WCH's interrupt
controller and hardware stacking), the flash (with its real timing: code in flash is several times slower than in RAM, and
erased flash reads as the chip's), the clocks, timers, sleep and wake, the watchdog, the GPIO, the ADC and the supply sagging
under the LEDs' current, the RTC, the USB device (a computer can be put on the cable), and every LED's current. It doesn't
model the radio in the page (the air is empty), so two-board games stop at the pairing screen there; the host tests (13.3)
play two boards over a simulated air.

- `cd simulator && make test`: about 80 tests on the chip and the board (start-up, sleep, the drive, the link, the update,
  every game, the stack's depth). `make test-kcapi`: every `kc.h` example from both compilers, played.
- **Playing like a person** (`simulator/tools/human/`): it gives a script or a bot only what a person gets: the matrix in its
  four lights, a reaction time late, the piezo as tones, presses no quicker than a finger.

  ```
  node tools/human/play.mjs BRICKS 'w 900; h right 300; t a; f 2000 100'   # by hand, as a newcomer
  node tools/human/play.mjs BRICKS --bot bricks --runs 10 --die             # its bot, ten rounds
  node tools/human/play.mjs --slot ../studio/api/build/gcc/1.Catch.kcg 'w 1500; s; h right 400; s; end 30000'
  ```


### 13.5 `kc.h` games outside KC Studio (`studio/api/`)

```
cd studio/api && make GAME=examples/09.Complete/1.Catch.cpp              # build/gcc/1.Catch.kcg, with GCC
cd studio/api && sh check.sh                                             # every example, every compiler found, played
python3 firmware/tools/kc_game.py uf2 firmware/build/kcusb.uf2 a.kcg b.kcg out.uf2   # a firmware with extra games
```

### 13.6 KC Studio inside

One page with three tabs, **Code**, **Board** and **Firmware**. Its compiler is **clang and lld built as WebAssembly**, run
in a worker: the code never leaves the computer. The first build downloads it (about 23 MB, once) and checks its SHA-256
before using it; a build takes a fraction
of a second, links the game three times and finds its fix-ups exactly as the Makefile does (the same bytes). The simulated
board is the simulator's page in a frame. The Board and Firmware tabs talk to the board over Web Serial (the link) and
WebUSB (the rescue).

At its own address, `https://studio.keychainino.com/`, the page tells that server when something is done with it: one
word (opened, a game built, a board connected, the firmware updated...), so we know whether KC Studio is used. Nothing
else goes with it: not the code, no cookie, no id, nothing kept in the browser. The Kids drawing board does the same at
`https://kids.keychainino.com/`.

---

## 14. Uploading, for every kind of computer

### 14.1 Three ways, in the order to try them

![Three ways to put firmware or games on it](img/05-three-ways.svg)

| Way | How | Needs | When |
|---|---|---|---|
| **The link** | KC Studio ▸ Firmware ▸ Update (or Board ▸ a game file); `kc_link.py` | Chrome or Edge on a computer; the board running its firmware | Every day: firmware updates, games, backups, the clock |
| **The drive** | Hold **Down**, plug in, drag the `.uf2` onto **KC-USB** | Any computer, any browser or none | Another browser, an old firmware, an update cut half way |
| **The rescue** | Hold **B**, plug in, KC Studio ▸ Firmware ▸ Rescue, or `make flash` | Chrome or Edge on a computer; a one-time driver step on Windows | The drive doesn't show up |

**USB ids**, as a system lists them: the drive **4B43:0001**, the board's serial port (the link) **4B43:0002**, WCH's
rescue bootloader **4348:55E0** (on some chips 1A86:55E0). The board's two are its own; the systems' built-in drivers
take both, nothing to install.

### 14.2 Per system

| System | The link | The drive | The rescue |
|---|---|---|---|
| **macOS** (Apple Silicon) | Works; nothing to install | Works (Finder or `cp`) | Works; nothing to install |
| **Windows 11 on x86** (a PC) | Expected to work as on ARM; not tried | Works | Works after **Zadig** or the Device Manager step (14.4) |
| **Windows 11 on ARM** | Works with Windows' own driver | Works | Works after the **Device Manager** step (Zadig doesn't run on ARM) |
| **Linux** | Not tried; your user may need the `dialout` group | Works (`cp`, then `sync`) | Not tried; may need a udev rule (14.5) |
| **ChromeOS** | Not tried | Not tried | Not tried |
| **Phones and tablets** | No (no Web Serial) | No | No |

### 14.3 Notes per system

- **macOS:** after the tick Finder says the disk wasn't ejected properly: normal, the board restarted. `cp` may end with
  "could not copy extended attributes": harmless (`cp -X` avoids it). macOS keeps its first copy of `INFO_UF2.TXT` (6.2).
- **Linux:** run `sync` after `cp`, or the data may wait in memory up to about 30 s before it reaches the board. After the
  tick the kernel logs a lost write and "unable to read boot sector to mark fs as dirty": harmless, the file is in.
- **Moving a file to another computer:** the KC-USB drive keeps nothing but uploads; use a USB stick, an email or a cloud
  folder.
- **In a virtual machine** (VMware Fusion tried): the drive and the link work; the rescue works but slowly, through the VM's
  USB pass-through, so use a real computer for it. Set the device's plug-in action to "Connect to" the guest (Virtual
  Machine ▸ Settings ▸ USB & Bluetooth) so no prompt holds it up.

### 14.4 The Windows driver for the rescue (once per computer)

Windows gives WCH's bootloader (4348:55E0, or 1A86:55E0) no driver Chrome can use. The drive and the link need none of this.

**Any Windows 10 or 11, Windows on ARM included: Device Manager.**

1. Open Device Manager (right-click Start). **View ▸ Show hidden devices.**
2. Hold **B** and plug the board in, and keep holding B. An entry **USB Module** appears under Other devices.
3. Right-click it ▸ **Update driver ▸ Browse my computer for drivers ▸ Let me pick from a list ▸ Universal Serial Bus
   devices ▸ WinUsb Device ▸ Next**, and accept the warning.
4. Unplug, hold B, plug in again: it is now **WinUsb Device** under Universal Serial Bus devices, with no yellow mark.

With the cell in, the patched bootloader stays until the cable comes out, so there is no hurry. With no cell (the ROM on its
own) it gives up after a few seconds: if Windows answers "This device cannot start. (Code 10)", it left meanwhile;
plug in again and repeat.

**On an Intel or AMD PC (not on ARM): Zadig** (zadig.akeo.ie). Put the board in the rescue (hold B, plug in), run Zadig,
**Options ▸ List All Devices**, pick the entry with USB ID 4348 55E0, choose **WinUSB**, **Replace Driver**. Zadig's
installer has no ARM64 support: on Windows on ARM it fails, use Device Manager.

### 14.5 Linux permissions (not tried yet)

Chrome on Linux opens the devices directly, so your user needs access. For the link, the serial port (`/dev/ttyACM*`):
add yourself to the `dialout` group (`sudo usermod -aG dialout $USER`, then log in again), or give it the first line
below. For the rescue, the other two, for WCH's bootloader. All in `/etc/udev/rules.d/70-kc-usb.rules`:

```
SUBSYSTEM=="tty", ATTRS{idVendor}=="4b43", ATTRS{idProduct}=="0002", TAG+="uaccess"
SUBSYSTEM=="usb", ATTRS{idVendor}=="4348", ATTRS{idProduct}=="55e0", TAG+="uaccess"
SUBSYSTEM=="usb", ATTRS{idVendor}=="1a86", ATTRS{idProduct}=="55e0", TAG+="uaccess"
```

then `sudo udevadm control --reload-rules` and plug in again.

---

## 15. Troubleshooting

### 15.1 Symptoms

| What you see | Why | What to do |
|---|---|---|
| The board doesn't switch on | Left + A not held long enough; a flat cell | Hold Left + A a moment longer; plug in USB (if it starts on USB, replace the cell) |
| Games look dim, or the board restarts in bright scenes | A tired cell dipping under the matrix's current | Replace the cell |
| The board restarts by itself, then shows the menu | The watchdog caught a hang | Look at the VERSION card: `RESETS n` and where (5.6). Report it with the game and the address |
| KC Studio can't find the board | A charge-only cable; a hub; a browser without Web Serial | A data cable straight into the computer, Chrome or Edge; click Connect again |
| KC Studio says the board is "busy" (in a game) | The link answers only from the menu | Hold B + A on the board to leave the game |
| The board shows a computer and won't take buttons | It is connected to a page | Press B to give it back, or close the page |
| An update ended with "the board opens its drive" | The update didn't finish (the cable, a closed tab) | The board shows the arrow and KC-USB appears: drag the `.uf2` onto it. Nothing is lost |
| No KC-USB drive | Down pressed after the cable; a charge-only cable; Up held too | Hold Down first, then plug in; another cable and port. No arrow on the board at all: the rescue |
| A cross after dragging a file | Not a firmware for this board, or damaged | Download it again; `INFO_UF2.TXT`'s last line says why (6.2) |
| A cross for 1.5 s at B + USB | This chip's WCH bootloader isn't the version the patch is for | Use the rescue with no cell (6.4), and report the chip's `boot=` (INFO) |
| The rescue: the board isn't in Chrome's list | B released before the cable went in; Windows without the driver; the ROM gave up (no cell) | Hold B before plugging in; 14.4; plug in again and connect at once |
| The rescue hangs half way | A tool stopped in the middle of a packet | Unplug and plug in again; with the cell in, take it out if unplugging doesn't end it |
| Upload to the board is grey in KC Studio | Not connected, or a firmware without the library | Connect; update to the stock firmware first |
| The board says it is full | The library is full | Remove a game you don't want (KC Studio ▸ Board) |
| A game's record is gone | It was removed, or renamed | Removing deletes it; a renamed game is a new game |
| Two boards don't pair | Different games, too far apart, or one in the menu | Both in the same game card, A on both, the boards held together |
| The simulator is silent | The page hasn't been touched | Click inside it once; check Sound |
| Chrome won't start the compiler | KC Studio opened from a file | Open it from its web address |

### 15.2 The order to try when nothing works

![When nothing works: the order to try](img/12-nothing-works.svg)

1. **Wait 2 s:** a hang restarts by itself.
2. **The drive:** hold Down, plug in, drag the stock `.uf2`.
3. **The rescue with the cell in:** hold B, plug in; the middle row breathes; KC Studio ▸ Firmware ▸ Rescue.
4. **The rescue with no cell:** take the cell out, wait about a minute, hold B, plug in, Rescue. This works whatever is in the
   flash: WCH's bootloader is in ROM.

Step 4 writes the whole flash back, whatever a cut upload or a bad file left there: WCH's bootloader is in the chip's ROM.
The saves (DataFlash) are only touched by the link's `ERASE` / `WRITE` (a restore) and by the games themselves; a backup
(15.3) brings them back.

### 15.3 Asking the board

- **`INFO`** over the link (or KC Studio's Board tab): the firmware's version, the system's sum (`image=`), the chip's ID,
  WCH's bootloader's fingerprint (`boot=`).
- **`INFO_UF2.TXT`** on the drive: what happened to the last file.
- **The VERSION card**: the lowest supply since the wake (`MIN 2.31V`) and the watchdog's resets.
- **A backup** (KC Studio ▸ Board ▸ Back up) before anything risky: everything the board keeps, in one file.

---

## 16. The repository

| Folder | What |
|---|---|
| `firmware/src/` | The system: `main.cpp`, `engine.cpp`, `menu.cpp`, `display.cpp`, `input.cpp`, `sound.cpp`, `power.cpp`, `save.cpp`, `usblink.cpp`, `kcapi.cpp`, `radio.cpp`, `link.cpp`; the chip layer: `hw_ch592.cpp`, `start.S`, `ch592.ld`, `ch592.h`, `flashctl.cpp`, `usbdev.cpp`, `usbcdc.cpp`, `radio_phy.cpp`; and the shared headers (`board.h`, `kcboot.h`, `kcabi.h`, `kcrom.h`) |
| `firmware/src/games/` | The stock games, one file each, and `registry.cpp` |
| `firmware/boot/` | Our bootloader: USB, mass storage, the made-up FAT, UF2, the flash writer, the pictures |
| `firmware/updater/` | The updater the link runs from RAM |
| `firmware/stockgames/` | How the stock games become game files (`games.txt`) |
| `firmware/test/` | The host tests |
| `firmware/tools/` | `wch_flash.py`, `wch_config.py`, `kc_link.py`, `kc_image.py`, `kc_game.py`, `pack_icon.py`, `level_dump.sh` |
| `firmware/build/` | What `make` writes: `kcusb.uf2` (the drive's file) and `kcusb.bin` (the whole flash, for B + USB) |
| `studio/api/` | `kc.h`, the 45 examples, the game file's linker script, `check.sh` |
| `simulator/` | The emulated chip and board, its tests, the playing tools |
| `web/src/` | Two modules the simulator shares with KC Studio: the board's drawing and the game file format |
| `guides/` | The owner's guide, the code guide and this one |

The firmware is open source under the **GPL-3.0** license. The hardware design is not.
