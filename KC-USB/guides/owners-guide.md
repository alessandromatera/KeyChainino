# Your KC-USB: the owner's guide

A keyring-sized game console: 144 red lights, six buttons, a small speaker, a coin cell, and a USB-C plug. It plays 19 games
and has 8 tools. You can put more games on it, including ones you write.

![The KC-USB and its parts](img/01-board.svg)

## The first minute

![The buttons, and what to hold when you plug it in](img/02-buttons.svg)

- **Switch on:** hold **Left + A** together for a moment (a third of a second). A smiling face greets you, then the menu.
- **Pick a game:** **Left / Right** step through the cards. Hold one to run through them. The name scrolls under the card and
  the best score after it. **A** plays.
- **Switch off:** hold **B** for a second and a half. A ring fills round the edge; let go before it is full and nothing happens.
  The board also sleeps by itself when you leave it alone (15 seconds in the menu, longer in a game).
- **The sound:** tap **B** in the menu to mute or unmute. In a game, hold **B + A** a moment, let go, and use **Up** and **Down**.
- **Leave a game:** hold **B + A** together for a second: a ring closes in on the middle and you are back in the menu. Let go
  sooner and the game is only paused; any button carries on.
- **Put it down in the middle of a game:** after a minute it pauses and switches off. **Left + A** brings the game back, still
  paused.

On USB the board never sleeps, and left alone the menu turns into a little show of the games.

## The cards

After the games comes **TOOLS** (press A: **CLOCK, TIMER, ALARM, MUSIC, DRAW, BADGE, DICE, LIFE**; B goes back), and last a
**gear**: A opens the settings. Left / Right move between them: **SOUND**, **SLEEP**, **SCORES** and **VERSION**. Up / Down
change the value. To clear every record (and the level reached in LEAP), hold A for two seconds on SCORES. B goes back.

**The games:** BRICKS, TENNIS, TENNIS FOR TWO (two boards, held next to each other), SNAKE, MUNCHER, FROG, BLOCKS, TOWER,
FLAP, INVADERS, STEROIDS, PINBALL, ARENA, ECHO, WHACK, LEAP, RALLY, LANTERN and PALACE. The D-pad moves; **A** is the main
action and **B** the second. Hold **B + A** to leave: no game ever needs both at once.

[How to play every game](https://keychainino.com/docs/kc-usb/how-to-play/)

**Records:** every game keeps your best score on the board. It says RECORD! when you beat it.

## The battery

![Sleep and wake](img/09-sleep.svg)

One CR2032 coin cell, in the holder on the back. Replace it when the board won't start or the games come up dim. There is
nothing to charge: the USB plug powers the board, and charges nothing. With the cable in, the board does not use the cell.

## Putting games on it: KC Studio

![Three ways to put firmware or games on it](img/05-three-ways.svg)

**KC Studio** is a web page, at **studio.keychainino.com**: open it in **Chrome or Edge** on a computer.

1. Plug the board in with a USB data cable. (Some cables only charge: try another if nothing shows up.)
2. In KC Studio open the **Board** tab and click **Connect the board** (top right). Pick **KC-USB** in the list.
   KC Studio lets go of the board when you leave the page, so it asks again on your next visit.
   While the page is open, unplug the board and plug it in again: it reconnects by itself.
3. The **Board** tab shows what is on the board:
   - **Games on the board** lists every game with a **Remove** button. Removing a game deletes its record.
     **Add a game file…** puts on a game someone sent you (a `.kcg` file).
   - **Back up and restore** saves everything the board keeps (records, your DRAW pictures, your BADGE text) in a file, and puts it back.
   - **Clock:** the board gets this computer's time each time you connect.
   - **BADGE** and **DRAW pictures** are written here and shown on the board. Draw with the mouse, a finger, or the arrow keys and Space.
4. The **Firmware** tab keeps the board up to date:
   - **Update to the stock firmware** gives you the latest system and all the games the board came with. Your games, records and
     pictures stay. It takes a few seconds; the board shows a pile of falling dots, then restarts. Keep the cable in until it has.
   - **Choose a file…** puts on a firmware file someone made (`.uf2` or `.bin`), or one game (`.kcg`).

**With another browser, or no link:** the **Firmware** tab, section **Without the link**, gives you one file to download. Hold **Down**,
plug the USB cable in, and a drive called **KC-USB** appears; drag the file onto it. The board fills with falling dots, shows a
tick and restarts. This works in any browser on any computer, with nothing to install. The file puts every stock game back in its
place: a game of your own that lies there (because you had removed a stock one) is written over. The update over the link keeps it.

## Games and firmware from other people

A game file (`.kcg`) or a firmware file (`.uf2`, `.bin`) is a program. It can do anything the board can: erase your
records, or even act as a keyboard and type on your computer while the board is plugged in. The board checks that a file
is whole, not who made it. So **only put on files from people you trust**; KC Studio reminds you before it installs one.
The stock firmware, and the games you write yourself in KC Studio, need no such care.

## Make your own games

The **Code** tab of KC Studio is an editor with a simulated board next to it: write a game, press **Run ▶**, play it, press
**Upload to the board**. You don't need to know much: [the code guide](code-guide.md) starts from a game of one pixel. An
AI assistant can also write one from a description: the code guide's last part says how.

## If something goes wrong

![When nothing works: the order to try](img/12-nothing-works.svg)

| What you see | What to do |
|---|---|
| The board doesn't switch on | Hold **Left + A** a little longer. If still nothing, replace the cell, or plug in USB. |
| The page can't find the board | Use a USB cable that carries data, plug straight into the computer, and use Chrome or Edge. Click **Connect the board** again. |
| The page says the board is "in a game" | Hold **B + A** on the board to leave the game, then connect again. |
| No **KC-USB** drive appears (Without the link) | Hold **Down** *before* plugging the cable in. Try another cable or port. |
| A cross on the board after a file | That file isn't a firmware for the KC-USB, or it is damaged. The drive stays: drag the right file. |
| Nothing else works | The rescue: on KC Studio's **Firmware** tab, *The drive never shows up?* Take the cell out, hold **B**, plug in USB, and follow the page. It works whatever is on the board; on Windows it needs a one-time driver step the page explains. |

The board restarts itself if a game hangs. An upload that goes wrong can't break it for good: the rescue uses the upload
mode built into the chip, which nothing on the board can erase, and writes everything back.
