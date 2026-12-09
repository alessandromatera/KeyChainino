# KC-USB simulator

A web page (`index.html`) that runs the KC-USB firmware **binary** on an emulated WCH CH592X, instruction by
instruction, on a model of the KC-USB board: the matrix's wiring and every LED, the buttons, the piezo, the cell and
USB. Open `index.html` in a browser (no server needed). KC Studio's simulator is this page.

```sh
make -C ../firmware    # the firmware first
make                   # index.html, with ../firmware/build/kcusb.bin built in
make test              # the firmware on the simulated chip, then the page in headless Chrome
make test-kcapi        # game files from the library, every KC API example, built with GCC
make riscv-tests       # the official RISC-V ISA tests on the CPU core
```

Power the board on with **Left + A** held for 0.3 s, as the real one. Drop a `.uf2`, `.bin` or `.kcg` on the page to
run it.

| File | What |
|---|---|
| `src/rv32.mjs` | The CPU: RV32IMAC with the CH592's timing (code in flash waits for the flash) |
| `src/ch592.mjs` | The chip: GPIO, timers, the RTC, sleep, the flash controller, the interrupt controller, the radio |
| `src/usb.mjs` | The USB device and a computer on the cable |
| `src/board.mjs` | The board: the charlieplexed matrix's currents and light, the buttons, the supply |
| `src/loader.mjs` | Firmware files: ELF, .bin, .uf2, game files |
| `src/sim.mjs`, `src/ui.mjs` | The simulator and the page |
| `board.json` | The board's wiring, LEDs, outline and capacitance |
| `tools/build.mjs` | Builds `index.html` |
| `tools/human/` | Plays a game like a person: `node tools/human/play.mjs GAME 'script'` or `--bot NAME --runs 10` |
| `test/` | The tests |
