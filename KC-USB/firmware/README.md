# KC-USB firmware

The firmware of the KeyChainino KC-USB (WCH CH592X): our bootloader, the system, the stock games.

```sh
make          # build/kcusb.uf2 and build/kcusb.bin
make test     # the host tests
make flash    # kcusb.bin through WCH's ROM bootloader: hold B while you plug in USB
```

What `make` writes:

- `build/kcusb.uf2`: the system and the stock games, for the board's own drive (hold **Down**, plug in USB, drop the
  file on the drive).
- `build/kcusb.bin` (and `.hex`, `.elf`): the whole flash from address 0, our bootloader in front, for WCH's ROM
  bootloader (hold **B**, plug in USB: `make flash`, or KC Studio's rescue).

The Makefile's head lists every target and option. The toolchain is xPack's riscv-none-elf-gcc 14, found on the
`PATH` or given as `make TOOLCHAIN=/path/to/bin/riscv-none-elf-`.

## Where things are

| Folder | What |
|---|---|
| `src/` | The system: `main.cpp`, the engine, the menu, the screen's scan (`display.cpp`), the buttons, the sound, sleep and power, the saves, the USB link (`usblink.h`), the KC API's side (`kcapi.cpp`), the radio and the two-player link; the chip layer (`hw_ch592.cpp`, `start.S`, `ch592.ld`, `ch592.h`, `flashctl.cpp`, `usbdev.cpp`, `usbcdc.cpp`, `radio_phy.cpp`); `board.h`, the board's facts |
| `src/games/` | The stock games, one file each, and `registry.cpp` |
| `boot/` | Our bootloader: the USB drive, the made-up FAT, UF2, the flash writer, its pictures |
| `updater/` | The firmware update's program, run from RAM by the USB link |
| `pictures/` | Pictures, a firmware of its own (`make PICTURES=1`, into `build/pictures/`): a picture book for small children in place of the menu and the games, its drawings sent from the Kids drawing board; `art/` holds the pictures and their tunes, `gen.mjs` makes `pictures_data.*` from them |
| `stockgames/` | How the stock games become game files of the library (`games.txt`) |
| `test/` | The host tests: the whole system on your computer, against a model of the chip |
| `tools/` | Images and game files (`kc_image.py`, `kc_game.py`), the USB link (`kc_link.py`), WCH's ROM bootloader (`wch_flash.py`, `wch_config.py`), the build's helpers |

[`GAMES.md`](GAMES.md) is how a game is written and the rules every game keeps. The detailed guide
([`../guides/advanced-guide.md`](../guides/advanced-guide.md)) explains the system, the memory map, both
bootloaders, the link and the library.

Working with a coding agent (Claude Code, or another that reads the repository): it finds [`AGENTS.md`](AGENTS.md)
here, the rules and commands it needs.
