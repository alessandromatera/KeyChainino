# The KC API (`kc.h`)

The simple API for writing your own KC-USB games, in the spirit of Arduino: `setup()`, `loop()`, a few calls for the
screen, the buttons, sound, saving and the radio. [The code guide](../../guides/code-guide.md) teaches it from the
first pixel; `kc.h` is commented for the person writing a game.

A game is compiled and linked on its own into a **game file** (`.kcg`), which runs from the board's library beside
the stock games. KC Studio builds game files in the browser; this folder builds them on a computer.

```sh
make GAME=examples/09.Complete/1.Catch.cpp              # with GCC: build/gcc/1.Catch.kcg
make all-examples                                       # every example
sh check.sh                                             # every example checked by the compilers found, then played
                                                        # on the computer against a stand-in for the system
```

Put a game file on a board with KC Studio, or `python3 ../../firmware/tools/kc_link.py --game build/gcc/1.Catch.kcg`.

| File | What |
|---|---|
| `kc.h` | The API |
| `examples/` | 45 examples, from `01.Basics` to `09.Complete`, one idea each |
| `Makefile`, `kc_game.ld.in` | How a game file is built: linked three times, so the board can move it (its fix-ups) |
| `check.sh`, `test/kc_host.cpp` | The quick check, and the stand-in for the system it plays against |

The system's side is in the firmware: `firmware/src/kcabi.h` (what the system and a game file agree on) and
`firmware/src/kcapi.cpp`.
