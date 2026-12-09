# KeyChainino

KeyChainino is a keychain you can program: a tiny game console with an LED matrix, buttons and a coin cell. This
repository holds the open-source firmware of every KeyChainino.

More at [keychainino.com](https://www.keychainino.com).

## The boards

| Folder | Board |
|---|---|
| [`KC-USB/`](KC-USB/) | **KeyChainino KC-USB**: WCH CH592X (RISC-V), 12 × 12 LEDs, a D-pad with A and B, a piezo, USB-C and a CR2032. 27 games and tools inside; new games and firmware go on over USB, from [KC Studio](https://studio.keychainino.com/) or as a file dropped on the board's drive |
| [`KeyChainino-144/`](KeyChainino-144/) | **KeyChainino 144**: ATmega328P, 12 × 12 LEDs, two buttons. Arduino sketches, programmed over ISP |
| [`KeyChainino-THT/`](KeyChainino-THT/) | **KeyChainino THT**, the through-hole kit: ATtiny84, 5 × 6 LEDs, two buttons. Arduino sketches, the Walled tutorial and the kit's schematics. The same sketches run on the original KeyChainino |
| [`archive/`](archive/) | Older boards, kept as they were: the KeyChainino v3 (8 × 8 LEDs) and the original KeyChainino's schematic |

Each folder has its own README: how to build, how to put the firmware on the board, what each sketch or game is.

## Contributing

Issues and pull requests are welcome: see [CONTRIBUTING.md](CONTRIBUTING.md).

## License

Free software under the [GNU General Public License, version 3](LICENSE). Games written with the KC-USB's KC API
can carry any license their authors choose: see [`KC-USB/GAME-EXCEPTION.md`](KC-USB/GAME-EXCEPTION.md).

The LED driver bundled with the 144's pet and watch sketches derives from SparkFun's 8×7 Charlieplex LED Array
library, and the 144's scrolling text uses SparkFun's "Font 1": both are public domain (Beerware). The THT's dice
sketch bundles Walter Anderson's Entropy library (GPL, version 3 or later).

The KC-USB's hardware design (schematic, layout, production files) is not open and is not in this repository.
