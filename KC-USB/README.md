# KC-USB

The firmware of the **KeyChainino KC-USB**, a keychain game console: a 12 × 12 LED screen, a D-pad with A and B,
a piezo, USB-C and a CR2032 cell, run by a WCH CH592X (RISC-V, with a 2.4 GHz radio for two-player games).

This folder of the [KeyChainino repository](../README.md) holds everything that runs on the board, the API for writing games, and the simulator:

| Folder | What |
|---|---|
| [`firmware/`](firmware/) | The firmware: our USB-drive bootloader, the system, the 27 stock games, the host tests; and Pictures (`firmware/pictures/`), a picture book for small children that takes the games' place |
| [`studio/api/`](studio/api/) | The KC API (`kc.h`) for writing your own games, with 45 examples |
| [`simulator/`](simulator/) | The board in a web page: an emulated CH592X running the real firmware binary |
| [`guides/`](guides/) | The owner's guide, the code guide and the detailed guide |

**KC Studio** runs at [studio.keychainino.com](https://studio.keychainino.com/), the **Kids drawing board** at
[kids.keychainino.com](https://kids.keychainino.com/). You don't need anything from this
folder to write games or update your board: start with [the owner's guide](guides/owners-guide.md) and
[the code guide](guides/code-guide.md). [The detailed guide](guides/advanced-guide.md) explains how everything works.

## Building the firmware

You need xPack's [riscv-none-elf-gcc 14](https://xpack-dev-tools.github.io/riscv-none-elf-gcc-xpack/), Python 3,
GNU make and, for the host tests, a C++ compiler (clang or GCC).

```sh
cd KC-USB/firmware
make          # build/kcusb.uf2 (for the board's drive) and build/kcusb.bin (the whole flash)
make test     # the host tests, on your computer
```

The toolchain is found on the `PATH`, or give its prefix: `make TOOLCHAIN=/path/to/bin/riscv-none-elf-`.

To put the firmware on a board: hold **Down** while you plug in USB, and drop `build/kcusb.uf2` on the drive that
appears. If that doesn't work, hold **B** while you plug in USB and run `make flash`. The detailed guide, chapter 14,
has every way and every operating system.

The simulator needs [Node.js](https://nodejs.org/) too: `make` and `make test` in `simulator/`. It uses two
modules from `web/src/` (the board's drawing and the game file format).

## Contributing

Issues and pull requests are welcome: see [CONTRIBUTING.md](../CONTRIBUTING.md).

## License

The firmware, the KC API, the simulator and the guides are free software under the
[GNU General Public License, version 3](../LICENSE), with [an added permission](GAME-EXCEPTION.md) for games: a game
that uses only the KC API can carry any license its author chooses.

The KC-USB's hardware design (schematic, layout, production files) is not open and is not in this repository.
