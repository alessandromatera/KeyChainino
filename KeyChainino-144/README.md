# KeyChainino 144

The sketches of the [KeyChainino 144](https://www.keychainino.com/product/keychainino-144/): an ATmega328P at
8 MHz (internal oscillator), a 12 × 12 charlieplexed LED matrix, two buttons (A and B) and a CR2032.

Every sketch folder is self-contained, with no library to install.

| Sketch | What it is |
|---|---|
| `KeyChainino_v144_multigame` | The 17-game firmware with a menu: Bricks, Snake, Blocks, Invaders, Tennis, Tower, Frog, Flap, Racer, Echo, Jump, Catch, Whack, Dice, Life, Muncher and Steroids |
| `KeyChainino_v144_bubble` | Bubble shooter |
| `KeyChainino_v144_snake` | Snake, standalone |
| `KeyChainino_v144_quest` | An adventure across 16 rooms: find the sword and two keys, then beat the dungeon boss |
| `KeyChainino_v144_pictures` | A picture book for small children, with a web page where they draw their own pictures and send them to the KeyChainino |
| `KeyChainino_v4_conta_punti` | Stitch and row counter for knitting and sewing |
| `KeyChainino_pet` | A virtual pet to feed, clean and play with |
| `KeyChainino_watch` | A clock: A+B shows the time |
| `test_charlie` | LED matrix test |

## Building and flashing

The 144 has no bootloader: it is programmed over ISP (a USBasp, for example). With
[arduino-cli](https://arduino.github.io/arduino-cli/), from the repository's root:

```sh
arduino-cli compile --fqbn arduino:avr:pro:cpu=8MHzatmega328 \
  --output-dir build KeyChainino-144/KeyChainino_v144_multigame

avrdude -patmega328p -cusbasp -Pusb \
  -U lfuse:w:0xe2:m -U hfuse:w:0xd7:m -U efuse:w:0xff:m \
  -U flash:w:build/KeyChainino_v144_multigame.ino.hex:i
```

Remove the coin cell while you program the board. The fuses set the internal 8 MHz oscillator; with no bootloader the
whole 32 KB of flash is the sketch's (arduino-cli reports 30 KB). A sketch's own README may name a different board
package (the quest uses MiniCore): follow it.
