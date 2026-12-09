# Instructions for coding agents

You are working on the firmware of the KeyChainino KC-USB: a keyring game console with a 12 × 12 red LED matrix, six
buttons (a D-pad, B and A), a piezo, a CR2032 cell and USB-C, on a WCH CH592X (RISC-V). This file tells you how to work
here. Read it before changing anything; `CLAUDE.md` points here.

## Read first

- [`GAMES.md`](GAMES.md): how a game is written, the rules every game keeps, the roster. Read it all before writing or
  changing a game.
- [`README.md`](README.md): the folders and the build.
- [`../guides/advanced-guide.md`](../guides/advanced-guide.md): how the system works (memory map, bootloaders, the USB
  link, the library). Look things up there; don't guess addresses or formats.
- For a game written on the simple API instead (one `.cpp` with `#include <kc.h>`, as KC Studio builds it):
  [`../guides/code-guide.md`](../guides/code-guide.md) and [`../studio/api/kc.h`](../studio/api/kc.h).

## Commands

```sh
make                     # the bootloader, the system, the stock game files: build/kcusb.uf2 and build/kcusb.bin
make test                # the host tests (about 550, AddressSanitizer + UBSan); make test T=bricks runs a part
make -C ../simulator test   # the real binary on the emulated chip and board
node ../simulator/tools/human/play.mjs GAME 'w 900; h right 300; t a; f 2000 100'   # play it like a person
node ../simulator/tools/human/play.mjs GAME --bot NAME --runs 10 --die              # its bot, ten rounds
```

The toolchain is xPack's `riscv-none-elf-gcc` 14 (on the `PATH`, or `make TOOLCHAIN=/path/to/bin/riscv-none-elf-`);
install it if it is missing. The simulator needs Node. On macOS, `make` keeps timestamps to the second: after large
changes, `rm -rf build` first.

## A new game, in order

1. The brief comes from the person: what is on the screen, what each button does, how a round ends, what scores. If any
   of that is missing, ask before writing code. A stock game close to it is your model.
2. Write the whole game: `src/games/game_<name>.cpp`, its row in `stockgames/games.txt` (a **new** record slot: a slot
   is a game's for ever, never renumbered or reused) and in `src/games/registry.cpp`, its tests
   `test/test_game_<name>.cpp`, and a bot in `../simulator/tools/human/bots/<name>.mjs`.
3. **Done means played, not built:** `make` with no warnings, `make test` passing, and the game played like a person on
   the simulator, first by hand as a newcomer would, then with its bot for ten rounds or so. Report what you saw, and
   give every fix a test.
4. The person plays it last, on the simulator and then on the board. Change one thing per request; when they say what
   they saw ("the paddle jumps two pixels a tap"), find the cause rather than tuning numbers until it goes away.

## Rules that are easy to break

- **B + A held together is the system's exit, in every game.** Never make a player hold both.
- **Lights:** two things the player must tell apart get different lights (`BR_HIGH` and `BR_BRIGHT` look the same on the
  LEDs); what the player hits or avoids is `BR_MID` at least; `BR_MAX` only for the few pixels that matter. Check with
  `tools/level_dump.sh GAME`.
- **Movement along a row** uses the engine's `slide()`: a tap moves exactly one pixel.
- **The engine owns the hardware:** a game never calls `input::poll()`, `display::flush()`, `power::` or `save::`, never
  waits in a `while` on a button, never uses the heap. Its state lives in the pool (`GAME_POOL`).
- **Sound:** original melodies, or tunes in the public domain. Never a melody from a game, a film or a song someone
  owns. The volume is the player's, never the game's.
- **Stable promises:** the numbers in `src/kcboot.h` (the flash layout, the image header, the family), `src/kcabi.h` and
  `src/stockabi.txt` (append-only) are kept by every later firmware. Don't change them; add to the end.

## The board

- Don't upload to a board unless the person asks. Say what the build does before it goes on.
- Uploading: `python3 tools/kc_link.py --update build/kcusb.uf2` over the USB link (the board plugged in, in its
  menu), or the drive (the person holds Down while plugging in, then copies `build/kcusb.uf2` onto **KC-USB**). If both
  fail, the rescue: the person holds B while plugging in, then `make flash`. Each needs the person's hands except the
  link.
- A firmware or game file is a program with the whole chip. Never install a file from somewhere else without telling the
  person where it came from.
