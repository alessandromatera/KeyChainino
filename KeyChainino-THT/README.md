# KeyChainino THT

The sketches and the board files of the KeyChainino THT, the through-hole kit you solder yourself: an ATtiny84 at
8 MHz (internal oscillator), 30 LEDs in a 5 × 6 charlieplexed matrix, two buttons (A and B) and a CR2032. The same
sketches run on the original KeyChainino, which has the same circuit.

| Folder | What |
|---|---|
| `KeyChainino_THT_test` | The sketch already on the kit's chip, to test the board after soldering |
| `KeyChainino_arkanoid`, `KeyChainino_snake`, `KeyChainino_walled`, `KeyChainino_Jump`, `KeyChainino_Tap_In_Time` | Games |
| `KeyChainino_Dice`, `KeyChainino_dice2`, `KeyChainino_headsOrTails` | Dice and coin |
| `KeyChainino_scrolling_text`, `KeyChainino_S_Valentine`, `KeyChainino_Christmas` | Messages and greetings |
| `KeyChainino_flash_lamp`, `KeyChainino_lamp_button`, `KeyChainino_lamp_timer` | A small torch |
| `KeyChainino_basic`, `KeyChainino_analog`, `KeyChainino_heartbeat_pwm`, `KeyChainino_test_pwm`, `test_single_LED` | Starting points and LED tests |
| `Tutorial-WALLED/` | The Walled game built step by step, in four parts, as in the tutorial on keychainino.com |
| `Board/`, `Schematics/` | The kit's schematic and board (PDF, Eagle files) |

## Programming

The ATtiny84 is programmed over ISP, with an Arduino running the ArduinoISP example or an ISP programmer:

1. In the Arduino IDE, install **ATTinyCore** by Spence Konde from the Boards Manager (its URL:
   `http://drazzy.com/package_drazzy.com_index.json`).
2. Choose **ATtiny24/44/84** (not the optiboot one), Chip **ATtiny84**, Clock **8 MHz (internal)**, Pin Mapping
   **Clockwise (like damellis core)**, Programmer **Arduino as ISP**.
3. Remove the coin cell, then the first time only: **Burn Bootloader** (it sets the clock).
4. Open a sketch and **Upload**.

The full guide, with the wiring: [how to program KeyChainino via ISP](https://www.keychainino.com/how-to-program-keychainino-via-isp/).
