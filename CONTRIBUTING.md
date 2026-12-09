# Contributing

Issues and pull requests are welcome: a bug, an idea, a new game, a fix to a guide.

Most of what follows is about the KC-USB (`KC-USB/`). The KeyChainino 144 and THT sketches are plain Arduino
sketches: say which board and which sketch, and keep each sketch folder self-contained.

## Reporting a problem

Say what you did, what you expected and what happened. If it is about a board, add what the board says about
itself: KC Studio's **Board** tab, or `python3 KC-USB/firmware/tools/kc_link.py INFO`, and the drive's `INFO_UF2.TXT` if
the drive was involved. The detailed guide's chapter 15 lists what to try first.

## Changing the code

1. Build and test before and after your change:

   ```sh
   make -C KC-USB/firmware && make -C KC-USB/firmware test      # the firmware and its host tests
   make -C KC-USB/simulator && make -C KC-USB/simulator test    # the firmware on the simulated chip (needs Node.js)
   ```

2. **A test for every fix**, in `KC-USB/firmware/test/` (host) or `KC-USB/simulator/test/` (the real binary on the simulated chip).
3. **A game added or changed is played**, not only tested: on the simulator by hand, then with its bot for ten
   rounds or so (`KC-USB/simulator/tools/human/play.mjs`; `KC-USB/firmware/GAMES.md`, "Testing"). Say in the pull request what you
   found.
4. Keep to what is there: the comments say *why*, the names say *what*; no new dependencies without a reason.
5. The KC-USB's bootloader (`KC-USB/firmware/boot/`) is in every board's flash and can't be replaced by an upload, so a change to
   it, or to what the games and the bootloader agree on (`KC-USB/firmware/src/kcboot.h`), needs a very good reason.

Games written with the KC API (`KC-USB/studio/api/`) are best shared as game files (`.kcg`) or source on your own: they
don't need to be in this repository, and they can carry any license (see [GAME-EXCEPTION.md](KC-USB/GAME-EXCEPTION.md)).

## License of contributions

What you contribute is licensed under the same terms as the repository: the GPL, version 3 (see
[LICENSE](LICENSE)), with the KC-USB's game exception where it applies. You keep your copyright.
