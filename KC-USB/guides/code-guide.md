# Make your own game for the KC-USB: the code guide

For anyone who has written an Arduino sketch. If you know `setup()` and `loop()`, you know most of it.
You need a computer and a web browser. The board is optional: KC Studio plays your game on a simulated one first.

**KC Studio** is one web page: an editor, a compiler, a simulated KC-USB, and the button that puts your game on the real
one. There is nothing to install and nothing is sent anywhere: your code is compiled inside the page.

![From your code to the board](img/06-code-to-board.svg)

## Five minutes to your first game

1. Open **KC Studio**. It opens on the **Code** tab.
2. Click **Examples** (top left) and pick **Basics ▸ One Pixel**. The code appears in the editor.
3. Click **Run ▶**. The first time, the page downloads the compiler (about 23 MB, once) and builds the game, which takes
   a fraction of a second. The simulated board on the right starts up, finds your game and plays it: one lit pixel.
4. Change the `drawPixel(5, 5)` to `drawPixel(2, 8)` and press **Run ▶** again (or **Ctrl/Cmd + Enter**).

That is the whole cycle: edit, **Run**, look. **Build** compiles without running. A mistake is shown on its line, in the
editor, with the compiler's own message.

Your projects are kept in this browser, and go if you clear its data. **File ▸ Export all your games** saves them all in
one file, **File ▸ Export as .cpp** only the open one, and **File ▸ Import a file…** brings either back, here or on another
computer, without writing over what is there. A project deleted by mistake comes back with **Undo**, until you close the
page. Opening an example makes a copy of it as a new project: change it freely.

### On the real board

1. Plug the KC-USB in with a USB data cable.
2. In KC Studio click **Connect the board** (top right) and choose **KC-USB** in the list. This needs Chrome or Edge on a
   computer; Firefox and Safari can write, build and simulate, but cannot talk to the board. KC Studio lets go of the
   board when you leave the page, so it asks again on your next visit. While the page is open, a board
   unplugged and plugged in again reconnects by itself.
3. Click **Upload to the board**. The game is written in under a second, the board restarts and KC Studio takes it
   back. On the board, the game is a card in the menu, after the games it came with and before TOOLS (a `TOOL`, below,
   goes inside the TOOLS card).

A game of the same name replaces the old one and **keeps its record**. To take a game off the board, use the **Board**
tab: **Games on the board ▸ Remove**. Removing a game deletes its record and anything it saved.

**File ▸ Download the game file** gives you the finished game as a `.kcg` file, to install later from the Board tab
(**Add a game file…**) or to give to a friend. A game file is a program that can do anything the board can, so KC Studio
asks before it installs one it didn't build: put on only those from people you trust.

## What is different from an Arduino

A KC-USB has no pins to drive, only a screen of 12 × 12 red lights, six buttons and a small speaker. The KC runs your game;
your game doesn't run the KC. Four things to know:

- **`loop()` runs 50 times a second** and you draw the *whole picture* every time: `clear()` first, then draw
  everything. When `loop()` returns, the KC shows it.
- **Every round starts fresh.** Your variables go back to the values you wrote in the file, then `setup()` runs, as if the
  board had just been switched on. Unlike an Arduino, `setup()` runs at the start of *every* round, not once. To keep
  something between rounds, `save()` it.
- **A round ends with `win()` or `lose()`.** The KC then plays the tune, shows the score and the record, and goes back
  to the menu. (A `TOOL` never ends.)
- **B + A held together leaves, in every game.** The KC does it for you, so never ask the player to hold both.

Also: there is no `Serial`, no `digitalWrite`. Numbers are best whole (`float` works, slowly and with a lot of room).
Your variables have **1,152 bytes** of RAM between them: a `uint8_t` takes 1 byte, an `int` 4. `const` data stays in
flash and doesn't count.

## The smallest game

<!-- check: file -->
```cpp
#include <kc.h>

GAME("DOT");          // its name: the menu scrolls it. Capitals, digits, spaces; up to 16.

int x = 6;            // your variables, as in any sketch

void setup() {        // a round starts
}

void loop() {         // 50 times a second
  clear();
  if (pressed(BUTTON_LEFT)) x = x - 1;
  if (pressed(BUTTON_RIGHT)) x = x + 1;
  drawPixel(x, 6);
}
```

The first line names it and says what it is. There are three kinds:

| | |
|---|---|
| `GAME("NAME");` | a game: it has a score, it ends with `win()` or `lose()`, the KC keeps its record |
| `TOOL("NAME");` | something to play with: no score, no end; it sits in the TOOLS card |
| `GAME_FOR_TWO("NAME");` | a game for two boards over the radio (below) |

The name is the game's identity: its record and what it saves are kept under it. Rename it and it is a new game.

Optionally, after the name: `ICON("...")` (its picture in the menu: 11 rows of 12 characters, `#` lit, `.` dark) and
`INTRO_TUNE("...")`, `WIN_TUNE("...")`, `LOSE_TUNE("...")` (melodies, below). Without them the KC uses the name's first
letter and its own short tunes.

## The screen

12 × 12 lights. `x` goes 0 to 11 left to right, `y` 0 to 11 top down. Each light has five steps:

`OFF`, `DIM`, `MEDIUM`, `BRIGHT`, `FULL` (0 to 4). Each is clearly brighter than the one before: use them to tell things
apart. Two things the player must tell apart get *different* steps. Light also costs battery: `FULL` for the few pixels
that matter (the player, the ball), `BRIGHT` for what you hit or catch, `MEDIUM` or `DIM` for big areas. A screen all at
`MEDIUM` uses a fifth of what all `FULL` does.

<!-- check: loop -->
```cpp
clear();                                  // everything off
fillScreen(DIM);                          // everything at one step
drawPixel(x, y, light);                   // light is optional: FULL
drawLine(x0, y0, x1, y1, light);
drawRect(x, y, width, height, light);     // the outline; fillRect() is filled
drawCircle(x, y, radius, light);          // fillCircle() is filled
getPixel(x, y);                           // what is there now, OFF to FULL
```

Anything outside the screen is left out, so drawing half off an edge is fine.

A **picture as text**, one character a light (`.` leaves what is behind, `0` off, `1` to `4` the steps, `#` full):

<!-- check: top -->
```cpp
const char HEART[] = "##.##"
                     "#####"
                     ".###."
                     "..#..";
```

<!-- check: loop -->
```cpp
drawImage(3, 4, 5, HEART);          // 5: the characters in a row
drawImage(3, 4, 5, HEART, DIM);     // every lit character at DIM: a sprite that dims
```

**Text** standing still: `drawChar(x, 'A')`, `drawText(x, "HI")`, and small digits with `drawNumber(xRight, y, 42)`.
**Text that scrolls** across the screen while the game waits: `scroll("GAME OVER")`, `scrollNumber(score)`. Any button skips it.

`invertScreen()` swaps bright and dark (a flash when hit); `shiftScreen(dx, dy)` moves the whole picture, for scrolling
(what comes in is dark; it works because you don't `clear()` first).

Examples: *Basics* 1 to 6 (one pixel, blink, the four lights, lines and boxes, text, numbers) and *Animation* 1 to 6.

## The buttons

The D-pad under the left thumb, **B** and **A** under the right (`BUTTON_UP`, `BUTTON_DOWN`, `BUTTON_LEFT`,
`BUTTON_RIGHT`, `BUTTON_A`, `BUTTON_B`). Join several with `|`: `pressed(BUTTON_LEFT | BUTTON_RIGHT)`.

<!-- check: listing -->
```cpp
pressed(b)    // went down: once per press (a jump, a shot, a step)
released(b)   // came up
held(b)       // is down now (run, steer, charge)
repeated(b)   // a press, then again and again while held: a cursor, a number to set
heldTime(b)   // how long it has been down, in ms (0 if up)
dx()  dy()    // the D-pad as -1, 0, +1 (y grows downwards)
slide()       // Left and Right for a paddle: a tap is exactly one pixel, held it runs
```

`pressed()` is true in *one* `loop()` after the press, however often you ask. A press shorter than a `loop()` is never lost.
Use `slide()` for anything that moves along a row; "while held, a pixel every 40 ms" moves a quick tap two or three
pixels, which the KC's own BRICKS taught us.

Examples: *Buttons* 1 to 6. The last one, **The Exit**, shows why B and A are never held together in a game.

## Time

`loop()` is 20 ms, so counting `loop()`s is counting time, but you can ask for milliseconds:

<!-- check: listing -->
```cpp
millis()        // ms of game time since setup(); a pause doesn't count
frames()        // loop()s since setup()
every(500)      // true once every 500 ms of game time (and the very first time)
delay(100)      // show what is drawn and wait: short flashes only (up to half a second)
```

Speeds are best whole numbers: positions in 1/256 of a pixel, so that `speed = 30` moves a pixel every 8.5 loops.
CATCH (*Complete*, 1) does exactly this.

`random(10)` gives 0 to 9; `random(5, 10)` gives 5 to 9, as in Arduino. `min()`, `max()`, `constrain()` and `abs()` are there.

## Sound

A small speaker that sounds best between 1,000 and 4,500 Hz. Two layers: **effects** play over a **melody**, which goes quiet
underneath and keeps its time.

<!-- check: loop -->
```cpp
tone(1760, 100);          // a beep: Hz, ms (up to 2 seconds)
sweep(500, 2000, 150);    // the pitch slides: a jump, a laser, a fall
noise(800, 200);          // a rough sound: a crash
play("T180 C6 E G C7:2"); // a melody, from a string
```

A melody string: notes `C D E F G A B`, `#` or `b`, then the octave (`C6`); `:2` two beats long; `R` a rest; `T180` the speed
(beats a minute; default 240); leave the octave out and the last one is used. `NOTE_A6` and the other names of Arduino's
`pitches.h` are there for `tone()`.

`noteOn(hz)` holds a note as long as you like (call it every `loop()` while a button is down) and `noteOff()` ends it:
that is a piano (*Music* 4). `playing()` says whether anything still sounds; `stopSound()` stops it.

**The volume is the player's**, never the game's: they set it to OFF, EFFECTS, LOW or HIGH on the board. At EFFECTS the melodies are
not heard, so anything the player must hear is an *effect*. Use original melodies or tunes old enough to belong to everyone
(folk songs, Beethoven's Ode to Joy). Never a melody from a game, a film or a song someone owns.

Examples: *Sound* 1 to 4, *Music* 1 to 4.

## Score, record, winning and losing

<!-- check: loop -->
```cpp
score = score + 10;       // 0 to 65535: add as the player earns
win();                    // the round ends when this loop() returns
lose();
record();                 // the best score so far on this board
```

At the end the KC shows the score, keeps it if it is the best on this board and says RECORD! when it is. Examples: *Games*
1 to 7 (a die, a score, lives, levels, collisions, game over and win, a record) and *Complete*: **CATCH**, **DODGE**,
**WORM** (a snake game built step by step, read in order), **REACTION**, **WATCH** (a watch face).

If the player leaves with B + A, or the board goes to sleep, the KC calls `leave()` if you wrote one: the place to `save()`
where the player is.

## Saving

Each game keeps one thing, up to 100 bytes, which stays when the board sleeps and when the cell comes out:

<!-- check: file -->
```cpp
#include <kc.h>
GAME("LEVELS");

struct Saved { uint8_t level; uint16_t best; };
Saved s = {1, 0};

void setup() {
  load(s);          // false if nothing is kept: s stays as you wrote it
}

void loop() {
  clear();
  drawNumber(11, 4, s.level);
  if (pressed(BUTTON_A)) {
    s.level = s.level + 1;
    save(s);        // when something is done (a level, a picture), never every loop()
  }
}
```

Saving takes a moment. `forget()` deletes it. Taking the game off the board deletes it too.
Examples: *Saving* 1 and 2.

## Two boards (GAME_FOR_TWO)

![Two boards over the radio](img/10-two-boards.svg)

Hold two KC-USB boards next to each other; both players press A, and the KC pairs them. `setup()` and `loop()` then run on
**both** boards, in step. Each board can tell the other one number at a time:

<!-- check: listing -->
```cpp
player();          // 1 or 2: player 1 is the referee
send(n);           // tell the other board this number (it keeps hearing it until you change it)
received();        // the other's latest number
```

Anything the boards could see differently (who was first, where something random falls) player 1 works out and sends.
The radio works board to board only, nothing else. Examples: *Radio* 1 to 5, ending with a tap race. You need two boards
to try them: the simulator's radio is empty air.

## The clock

`clockIsSet()`, `hour()`, `minute()`, `second()`: the time of day, once the owner has set it (the CLOCK tool on the
board, or the **Set from this computer** button on the Board tab).

## When something goes wrong

- **The compiler says no.** Its message is in the list under the editor and on the line. Click one to jump to it. Most are
  a typo (`drawPixle`), a missing `;`, or a call with the wrong number of values.
- **"no GAME(), TOOL() or GAME_FOR_TWO()".** A game needs its name line.
- **The game builds but the board says it is full.** The library has 320 KB, and the games the board came with take about two thirds of it; remove one you don't want
  from the Board tab.
- **My variables don't keep their values.** That is the fresh start: every round begins as if the board were switched
  on. Use `save()`.
- **The simulator is silent.** Click inside it once (a page may not make sound until you touch it) and check *Sound*.
- **Upload to the board is grey.** Connect the board first, and check the board runs the stock firmware with the game
  library (**Firmware** tab ▸ **Update to the stock firmware**).
- **Chrome says the page can't start the compiler's worker.** KC Studio must be opened from a web address, not from a file on
  your disk (a browser doesn't start a worker from a file). The Board tab works either way.

## Making a game with an AI

An AI assistant (ChatGPT, Claude, Gemini…) can write a game or a tool for you. In KC Studio, **Ask an AI** in the Code
tab's bar opens a panel with the four steps:

1. **Give it the two files**: `kc.h` (the header every game includes: every call above, in one commented file) and this
   guide. The panel downloads both; for a chat that takes no files, **Copy both as text** and paste it as your first
   message.
2. **Say what you want**: what is on the screen, what each button does, how a round ends, what scores. Name an example
   close to it ("like CATCH, but ..."). The panel has three prompts that were tried for real (a game, SKI; a tool,
   COUNTER; a change to CATCH, whose **Copy with the code** puts the editor's code into the prompt).
3. **Bring the answer back**: **File ▸ New game**, paste the whole file, **Run**. If it doesn't build, **Copy for the
   AI** under the compiler's message and paste it into the chat. If it plays wrong, say what you *saw* ("the basket
   jumps two pixels a tap"), not how to fix it, one thing at a time.
4. **Put it on the board**: **Upload to the board**, or **File ▸ Download the game file** (`.kcg`) for the Board tab or
   a friend.

A chat can't run your game: the compiler's message and your eyes on the simulated board are its feedback. Tests prove
the rules; only a person can say whether it is fun. What an AI writes runs on the board like any game: read it if you
can. A game that hangs is restarted within about two seconds, and the Firmware tab's rescue always brings the board back.

A **coding agent** (one that works in a copy of the firmware's repository and runs commands, such as Claude Code) can go
further: build, test and play the game on the simulated board itself, or make a game like the stock ones. Start it in the
repository's `firmware/` folder: its `AGENTS.md` tells it the rules. The detailed guide's chapter 12 has the rest.

## The examples, in order

| Folder | What |
|---|---|
| **Basics** | One pixel, blink, the four lights, lines and boxes, text, numbers |
| **Buttons** | A press, move a dot, held or pressed, repeat, slide, the exit |
| **Animation** | A bouncing ball, scrolling, sprites, speed in milliseconds, a fade, a starfield |
| **Sound** | A beep, tones, effects on events, the sound setting |
| **Music** | A melody, tempo, jingles, a piano |
| **Games** | A die, a score, lives, levels, collisions, game over and win, the record |
| **Saving** | Remember a choice, keep a picture |
| **Radio** | Which player, send a number, a message, lights in step, a tap race (two boards) |
| **Complete** | CATCH, DODGE, WORM, REACTION, WATCH |

Every one is short, begins with a comment saying what it shows, and ends with something to try.
