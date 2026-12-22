# Writing a KC-USB game

How a game is put together on the KC-USB firmware, the rules every game
follows, and the roster: what each game is, its controls and its sound.
The engine (2026-10-31) is described in `README.md`; this file is for game
code.

## The board, as a game sees it

- **Screen:** 12 x 12 pixels, `x` 0..11 left to right, `y` 0..11 top to
  bottom. Levels 0..7 (`board.h`), in four lights:

  | Level | Name | Light (units) | Use |
  |---|---|---|---|
  | 7 | `BR_MAX` | 4 (512) | the player, the ball, the thing to watch |
  | 6 | `BR_BRIGHT` | 3 (80) | shots, pickups (the light of `BR_HIGH`) |
  | 5 | `BR_HIGH` | 3 (80) | what you hit, catch or avoid: bricks, enemies, food, shots, hazards |
  | 4 | `BR_MID` | 2 (16) | walls, the settled stack, pipes, platforms, big areas |
  | 3 | `BR_LOW` | 1 (4) | the faintest there is: borders, ground, water, a net, an aim mark, a ghost piece, status pips (lives), decoration |
  | 2, 1 | (no names) | 1 (4) | once `BR_DIM` and `BR_FAINT`: they show `BR_LOW`'s light (a stored DRAW picture may hold them). Never draw them |
  | 0 | `BR_OFF` | 0 | the ground you walk on, often |

  On the real LEDs the eye tells apart about four or five lights, not
  seven: a 2x step never shows, a lone LED above ~80 us a frame already
  looks full, and the 1-unit light
  was "barely visible" on the cell (2026-11-21). So the names share four
  lights, each at least 4x the one below: **`BR_HIGH` and `BR_BRIGHT` look
  the same.**

  **Two things the player must tell apart have different lights**, or
  differ by shape or by blinking. Two names of one light are one level
  to the eye: a ball at `BR_BRIGHT` among bricks at `BR_HIGH` vanishes
  (BRICKS until 2026-11-11; PINBALL's ball on a bumper until 2026-11-21),
  and a blink or a ripple between them doesn't show (LEAP's coins,
  LANTERN's water, torches and drops until 2026-11-11). A thing drawn "a
  step darker" goes to the next light, not the next name. Nothing the
  player collides with or stands on is dark unless the dark is the ground
  itself (FROG's road, LANTERN's paths): **what you hit or avoid is at
  `BR_MID` at least**, `BR_HIGH` as a rule. With one light under `BR_MID`,
  a game's ground and its scenery can't both be lit and told apart: light
  what blocks you (walls, water, trees) and leave the ground you walk on
  dark (LANTERN, 2026-11-21). FROG's river is the other way round since
  2026-11-22: there the ground moves, so the logs are lit (`BR_MID`) on
  dark water, and the banks are `BR_LOW` lines (lit water with the logs one
  light above was six lit rows that couldn't be read).
  **Status pips (lives, level, bombs) never look like something in play:** not at the level of a brick,
  alien, coin or rock next to them, and not in the rows where those are. Show them only when the player
  looks for them (a serve, a new wave, after a hit), or in a corner nothing reaches (BRICKS until
  2026-11-10: three lives pips above the wall read as a broken top row of bricks). Their light is
  `BR_LOW` (as on BRICKS); where the ground is `BR_LOW` too, on a dark patch
  (LEAP).
  `tools/level_dump.sh [GAME ...]` prints a game's pictures as digits, one
  per pixel, with the count of pixels at each level, the light and the
  scan's estimate of the current (average and most, mA): look at it after drawing (`-p`: the digits are the lights,
  so names that look the same print the same).

  Each level looks the same wherever it's drawn, however many pixels are
  lit around it (the scan evens out the LEDs' shared current). The four
  lights are 4, 16, 80 and 512 units (`LEVEL_UNITS`: 5.3, 21, 105 and 673
  us of light a frame for a lone LED), so `BR_LOW` is 1/128 of `BR_MAX`.
- **Battery:** nothing caps the matrix's current (since 2026-11-15; until then a 12 mA
  budget dimmed busy pictures). The levels a game draws at are its brightness control and what it
  draws (the brightness is fixed at full, there is no setting). About 8 `BR_MAX` pixels draw 12 mA; a
  `BR_HIGH` or `BR_BRIGHT` pixel costs about 1/6 of one, a `BR_MID` one 1/32 and a `BR_LOW` one
  1/128: a whole screen at `BR_MID` is about 7 mA. A line too busy for its window is cut to fit, so a
  whole screen at `BR_HIGH` draws as much as one at `BR_MAX`, about 34 mA, the most there is (a first-person view
  facing a wall). So **draw big areas at `BR_MID` or below** and keep `BR_MAX` for the few pixels
  that matter. That keeps the action bright and the cell alive.
- **Buttons:** a D-pad (Up, Down, Left, Right) under the left thumb; B and
  A under the right, B to the left of A.
- **Sound:** a piezo, loudest near 4 kHz; tunes sit in octaves 6 and 7.
- **Chip:** a 16 MHz RISC-V (RV32IMAC: hardware multiply and divide, no
  floating point unit: use integers or fixed point), 26 KB RAM (the games
  share one area of 1248 bytes, the game pool: see "State" below), 448 KB
  flash (plenty: tables and maps go there).

## A game's file

Each game is one file, `src/games/game_<name>.cpp`, with everything it
needs: its state, logic, drawing, icon, name, tunes and effects. At the
bottom, its menu entry:

```cpp
static const char NAME[] PROGMEM = "BRICKS";
static const char LABEL[] PROGMEM = "SCORE ";     // before the score at the end
static const uint16_t ICON[12] PROGMEM = {...};    // 12 rows, row 11 empty
extern const GameDef GAME_BRICKS = {bricks::reset, bricks::frame, NAME, LABEL, ICON,
                                    TUNE_INTRO, TUNE_LOSE, TUNE_WIN, 0};
```

and its line in `src/games/registry.cpp`: a row has the game, its **record
slot** (fixed for the game, never renumbered or reused: a game taken out leaves
its slot empty, a new game takes one never used). The row order is the
menu's (no groups since 2026-11-22); the `GF_TOOL` rows come last (the TOOLS
carousel has its own list). TENNIS FOR TWO exists only in a radio build (the
stock image has the radio). A `GF_TWO` game's link id is its own,
`GameDef::twoId` (TENNIS FOR TWO: 28, whatever its slot), never its menu position.

**Since 2026-11-25 the stock games are game files of the library, not linked into the system**:
the code of `game_*.cpp` is the same, but the chip build compiles each into its own file
(`tools/stock_games.py`), which the menu finds in the library like an owner's game. A new game therefore also needs
a row in `stockgames/games.txt` (name, source file, GameDef, record slot, kind GAME / TOOL / TWO, its offset in the
keep area if it has plain statics outside the Pool, its saved-state tag and item, so taking the game out removes
them): the order of that file is the menu's order. A game may call only the system functions listed in
`src/stockabi.txt` (append-only: the build names the one that is missing and you add it at the end). Statics with
initial values and constructors are refused by the linker script (use the Pool, set values in `reset()`); a
function that must run from RAM is still `KC_RAM` (copied to the code area, 1,792 B for one game at a time).
`registry.cpp`'s rows stay for the host tests and the `make KC_API=0` build, which link the games in.

- **`reset()`** sets up a round. The screen is already clear.
- **`frame()`** advances one 20 ms step (50 per second), draws **the whole
  picture** (start with `gfx::clear()`), and returns `GAME_ON`,
  `GAME_LOSE` or `GAME_WIN`. The engine flushes the display after it.
- **Score:** `engine::score` (0..65535). The engine shows it at the end,
  saves the record, and shows `RECORD!` or the best.
- **State: in the game pool.** Only one game runs at a time, so the games
  share one RAM area (since 2026-11-13; `engine.h`, "The game pool"). Put
  every variable the game changes in one struct, then reach it through `P`:

  ```cpp
  struct Pool {
    uint8_t lives, level;
    uint16_t board[MATRIX_H];  // bit x = cell (x, row)
  };
  GAME_POOL(Pool);  // P is the pool as a Pool: P.lives costs what a static did
  ```

  The engine zeroes the pool when a card starts that isn't the one whose
  variables are in it, so a round always starts from zeros (as at power-on);
  played again with no other card in between, the game finds what it left.
  **No initialisers** in a `Pool` (`uint8_t speed = 3;` would be lost:
  `GAME_POOL` refuses it; set values in `reset()`); `static_assert` stops a
  `Pool` larger than `POOL_BYTES` (raise it only for a good reason: every
  byte comes out of the stack's room in the radio builds). An effect list
  built in RAM (`Sfx fx[2]`, as LIFE and TOWER do) may live in the pool:
  the engine stops it before zeroing. Constant tables stay `static const
  ... PROGMEM` outside it. **What must outlive another card** (MUSIC's
  take and settings) stays a plain `static` outside the `Pool`, with a
  comment saying why; each such byte is RAM every build keeps. Nothing on
  the heap. A second card in the same file (TENNIS FOR TWO) may have its
  own layout: `GAME_POOL_AS(Pool2, P2)`. Code outside the engine that sets a
  game's variables before its round (the two-player test's bot) calls
  `engine::claimPool(GAME_X)` first. `make test` checks that `POOL_BYTES`
  is no larger than the largest `Pool`; `KC_POOL_AUDIT=1 build/host_tests
  pool_` lists every game's size and what a round leaves for the next
  (`tools/pool_fields.py` names the bytes).
- **Pacing:** keep a millisecond accumulator, add `FRAME_MS` each frame,
  act when it passes the current period. Speeds are in ms.
- **Fixed point:** positions that move by fractions (physics, smooth
  scrolling) in 1/256 pixel (`int16_t`/`int32_t`, `>> 8` to draw).
- **Short blocking effects** (a death flash, a level-clear sweep) may use
  `engine::wait(ms)` up to ~500 ms; it keeps polling and feeding the
  watchdog. Never `while` on a button.
- **Flags:** `GF_SCORELESS` for tools (no score at the end), `GF_PATIENT`
  when it may run a long time without a button (sleeps 4x later).
- **Don't** call `input::poll()`, `display::flush()`, `power::*` or
  `save::*` from a game: the engine owns them.
- **A game that keeps its progress** (LANTERN) uses the
  engine's saved state: up to 112 bytes, tagged with a number of the
  game's own. `engine::loadState(tag, &s, sizeof(s))` in `reset()` is true
  when one is stored; `engine::storeState(tag, &s, sizeof(s))` writes it
  (only if it changed; the picture stays on but the game waits a few ms, so do it at a
  moment that suits: a shrine, a pickup, not every frame);
  `engine::clearState(tag)` forgets it. Set `engine::onLeave = fn` in
  `reset()`: the engine calls it when the player leaves with B + A (from a
  running game or from the pause), when the board sleeps (also from a
  pause left alone, after which the round carries on when woken: so
  `onLeave` must only save, never end anything) and when a round left
  alone on USB goes back to the menu, which is where to store the exact
  position.
  There is one state for the whole board: a second game using it would
  overwrite the first's, so PALACE keeps its few bytes (the level reached,
  the pips, the deaths) in an item instead (`ITEM_PALACE`, below), stored at
  each level's start and from `onLeave`.
- **A game that keeps one number** (the level reached: LEAP) uses a mark: `engine::loadMark(MARK_LEAP)`, 0 when nothing is
  kept, and `engine::storeMark(MARK_LEAP, n)`, which only ever raises it (0 forgets it). A new one takes a score slot
  no game has its record in (`save.h`, `MARK_*`); it goes with the scores, and with the game (`stockgames/games.txt`, `item`).
- **The owner's things** (DRAW's pictures, BADGE's text, whatever later cards
  make and keep) are not a game's state: they go in the items, 16 DataFlash
  slots of up to 116 bytes each, one small log per slot (`save.h`, "Items":
  the slot numbers and each one's byte format; `ITEM_PICTURE(0..7)`,
  `ITEM_BADGE`). `engine::loadItem(id, buf, max)` copies what is stored and
  returns its length (0 = empty); `engine::storeItem(id, buf, len)` writes
  only if the bytes changed (`len` 0 empties the slot) and holds the game up
  for a few ms, so store at a moment that suits (a picture finished, the
  card left through `onLeave`), never every frame. Cards never call
  `save::` themselves. A card that shows something to be watched until a
  press (BADGE's scrolling name, DRAW's slideshow) sets `engine::keepAwake =
  true` while it does and false when it ends: the round then never sleeps or
  leaves for want of a press (the pause still sleeps when left alone); the
  engine clears it at the start of every round. A press that ends such a
  screen must not also act on the next one, and `input::flush()` is the wrong
  tool for that (it mutes the button for B + A too): keep a mask of buttons
  to be lifted and filter the frame's events by it (`readIn()` in
  `game_draw.cpp`).
  The time cards (CLOCK, TIMER, ALARM) share that and a
  scroller that never blocks in `src/games/toolin.h` (`ToolIn`, `Say`).

The icon: 12 words, bit x of word y = pixel (x, y); row 11 empty (the
menu's position bar). Draw it in ASCII and run `python3 tools/pack_icon.py
art.txt` (format in the tool). It's drawn at `BR_MAX`.

## Controls: the rules

- **D-pad: move, steer, aim.** Continuous motion reads levels
  (`input::held()`, `input::dx()`, `input::dy()`) at the game's own pace;
  one-step moves read `input::pressed()` (or `input::repeated()` for a
  stepping cursor: 300 ms, then every 120 ms); a heading reads
  `input::heading()`.
- **A: the main action** (jump, fire, rotate clockwise, confirm, swing).
- **B: the second action** (special, dash, rotate counter-clockwise,
  bomb, cancel).
- **Never make B + A held together part of play.** Holding both is the
  exit: after 200 ms the engine freezes the game and a ring fills round the
  screen's edge, and at 1.2 s it leaves (the ring closes in like an iris). Let go before that and the round is *paused*: the
  frozen picture stays, dimmed, with a pause mark, the music holds where
  it was, and any one button resumes (the press is kept from the game).
  Left alone, the pause sleeps (on a cell) and Left + A wakes it back
  into the pause; a game left alone for a minute pauses by itself, so it
  does the same (a tool sleeps and wakes to the menu; on USB both go back to the menu).
  A game needs to do nothing for it: it only sees its frames stop and
  start (keep time in frames, not in `millis()`; a tune stands still too). Both tapped at once is harmless, but a game where you
  *hold* one while pressing the other (run + jump) would freeze. Give such
  pairs to the D-pad and one button instead.
- **Presses arrive at once** (no delay), once per press:
  `pressed(BTN_A)`. `heldMs(BTN_A)` gives how long it's been down
  (charged jumps, a plunger). `released()` gives the lift.
- Every game must be playable and **winnable or losable by pressing
  only what its brief says**; extra buttons may do nothing.

## Sound: the rules

`sound.h` has the formats. Each game has, in its own file:

- an **intro** jingle (0.5-1.5 s), played by the engine as the round
  fades in (`GameDef.intro`);
- a **lose** tune (`GameDef.lose`; NULL = the engine's), and a **win**
  tune if the game can be won;
- **effects** for its events, with `sound::sfx()`: short (20-200 ms),
  distinct, pitched to the piezo (1-4.5 kHz sounds best; lower is quiet).
  Sweeps (`{hz0, hz1, ms, SFX_TONE}`) and noise (`SFX_NOISE`) make
  explosions, jumps, lasers.
- **No music loops during play** (battery, and a piezo gets tiring).
- **Original music only.** Write new melodies, or arrange compositions
  that are in the public domain (classical: Beethoven, Grieg, Offenbach,
  folk tunes). Never a melody from a commercial game, film or song.
- An effect mutes the music while it plays (the tune keeps time): don't
  fire effects every frame during a jingle.
- The volume is the player's (the settings card, the pause's Up / Down, a B tap in
  the menu); games don't touch it. Four steps, OFF, **EFFECTS**, LOW, HIGH (stored
  as 0, 3, 1, 2: older records read the same). At EFFECTS the **music channel is
  silent but keeps time** exactly as at OFF: `sound::music()` tunes (intro, win,
  lose, level jingles, the on / off jingles) are not heard; `sfx()`, `tone()`,
  `hold()` and the effect cues (click, back, OK, exit) are, at LOW's drive. Don't
  use `music()` for something the player needs to hear: use `sfx()` (TOWER's
  notes) or `hold()`.
- **A tone for as long as a button is held** (an instrument, a telegraph
  key): `sound::hold(pitch)` starts it and retunes it at once, with no gap,
  from a different pitch (the same pitch again does nothing, so call it
  every frame); `sound::release()` ends it. It is over the music and the
  effects (they keep time underneath). The engine's pause drops it (a game
  that calls `hold()` every frame while the button is down carries on when
  the pause ends) and `sound::stop()` ends it. MUSIC is the user.

## Testing

`make` must build with no warnings; `make test` must pass (it takes about
a minute). Each game has `test/test_game_<name>.cpp` with `KC_TEST`s that
drive it through the real input code (`tests.h`: `start()`, `run()`,
`tap()`, `thumb`, `box()`, `gameNamed()`):

- the controls do what the brief says (positions before and after a
  press, read from the framebuffer with `gfx::get()` or `box()`);
- the round can end (lose, and win where there is one) and the score
  counts;
- whatever the game guarantees (a piece that can't leave the well, a
  maze that has a path).

`test_games.cpp` also runs every game under random players (3 seeds): each
round must end or be left within 60 s of virtual time, with the watchdog
fed, every pixel within 0..7, and no memory error. `make test T=bricks`
runs only the tests whose name contains "bricks".

**Then play it like a person: every game added
or changed is played on the simulator before it is done**, with the player in
`simulator/tools/human/` (`simulator/README.md`): it sees only the four
lights, a reaction time late, and presses no quicker than a finger. First by
hand as a newcomer (`node tools/human/play.mjs GAME 'w 900; h right 300; t a;
f 2000 100'`: what does the screen say, what does each button do, what is a
first try like), then with the game's bot (`tools/human/bots/<game>.mjs`, a
new game gets one) for ten rounds or so (`--bot NAME --runs 10 --die`):
how long a round lasts, how it ends, whether a person could have avoided it.
Compare with the rounds before the change. Write down what was found
and give each fix a host test. The host tests
prove the rules; this finds what they can't: on 2026-11-22 it found a paddle
a tap moved 2-3 pixels (BRICKS), shots that hit 0.15 s after appearing
(INVADERS), a plunger that only worked at full charge (PINBALL), a round
that never ended (WHACK).

## Two players (RADIO=1 builds)

A game for two KCs over the radio (`engine.h`, "Two players"; the link in
`link.h`). Its entry has the flag `GF_TWO`; the menu starts it with
`engine::runTwo()` instead of a round. Only builds with the radio
(`make RADIO=1`) list it. TENNIS FOR TWO (2026-11-12) is the first.

- **What the engine does:** the pairing screen (searching: two KCs and a
  dot between them, the strongest KC heard as a bar along the bottom; held
  near: the pair's 2-digit code, the same on both; A pairs, B goes back to
  the menu; given up after a minute with no press), the session, and when
  the link is lost or the other leaves, "LINK LOST" or "THE OTHER LEFT"
  and the pairing screen again (A on both: a rematch; B: the menu). B + A
  held leaves at any time (a bar over the top row; no pause: the other
  player is still playing). No sleep, no pause and no flash writes while
  the radio is on; the radio is off before anything else on the way out.
- **reset() and frame() run on both boards**, frame() once per link frame
  (50 a second), in step. `engine::twoHost()`: the board with the larger
  id is the host.
  - **The host runs everything:** both players' buttons
    (`engine::twoPad(0)`, its own; `twoPad(1)`, the other's: `held` levels
    and `pressed` since the last frame, none lost with a lost frame; the
    other's come two frames late over the link, and the engine holds the
    host's own back as long, `TWO_HOST_DELAY`, so neither player is quicker), and puts a snapshot of what the other
    must show, up to 13 bytes, in `engine::twoOut()` every frame (the whole
    of it every frame: a lost frame costs nothing then).
  - **The guest only shows it:** `engine::twoIn()` gives the newest
    snapshot (true when it came this frame). Its own buttons go to the host
    by themselves. B to leave, A for "again" go to the host as presses too;
    a game may also read `twoPad(0)` on the guest for what only concerns
    that board (TENNIS: B after a match leaves).
  - **Neither draws in frame():** set `engine::twoDraw` in reset(); the
    engine calls it before each redraw, in a gap the link can spare. The
    host's frame() runs 3 ms before its send, and on the chip a picture
    (TENNIS: 0.7-1.2 ms) plus the redraw (~2 ms) are more than its own
    step (0.6-0.9 ms) can share that with (2026-11-12: with the picture in
    frame() the host was late at every point's end and skipped frames).
    Keep frame() under ~1.5 ms on the chip: code there runs from flash,
    ~10x slower than RAM ("Flash and RAM"); the simulator times
    it as the chip does since 2026-11-13 (`simulator/tools/frame_timing.mjs`).
  - **Each board draws from its own side:** usually the guest's picture is
    the host's turned round, so each player sees their own side at the
    bottom.
  - **Both end frame() with `engine::twoShared(fp)`**, a fingerprint of the
    state both boards should agree on (`engine::twoHash()` over its bytes):
    the host's from its own state, the guest's from what it decoded. The
    engine mixes in the host's frame number and compares across the link:
    the guest counts snapshots that don't match (`desyncs`), the host the
    guest's echoes that don't (`echoBad`). Hash the meaning (positions,
    scores, phase), not the snapshot's bytes, so a snapshot that loses
    something shows.
  - **Sounds:** the host's state carries the newest event and a count of
    events; each board plays it once from its own side (yours, the other's).
  - **Fair rules:** the court the same both ways (the guest's view turned
    round must be the same game).
  - **Flash writes:** none in a session. A game with something to keep
    sets `engine::onLeave` in reset(): the engine calls it after each
    session, the radio off (lost, left or ended).
  - **The record between two boards** (`engine::twoVersusTag()`, the pair
    = the other board's id and the game; `loadVersus()` any time,
    `storeVersus()` only from onLeave; `save.h` keeps the last 3 pairs in
    the settings' record, cleared with the scores). A GF_TWO game is still
    `GF_SCORELESS`: no high score.
  - **The guest's own bytes:** `engine::twoGuestOut()` (up to 4, repeated
    in every answer until changed) for what the host can't know, such as
    the guest's stored record; the host reads them with `twoGuestIn()`.
- **Test:** the host tests run two boards on the simulated air
  (`test/test_two.cpp`: a match, 20 % loss, blackouts, lost and a rematch,
  the pictures turned round, the controls from each side, a desync counted,
  the engine's screens and its way back to the menu). A bot for each side
  (`tennis_two.h`) plays them.

### TENNIS FOR TWO

**From the cell, `BR_MAX` shines 128 units, not 512** (2026-11-20; `RADIO_TOP_UNITS`, board.h): while the
radio is on, a long bright slot pulled coin cells under the chip's reset ("Power"). Draw as
everywhere else; the engine shortens the slot (`display::setTop`). On USB it is as drawn. Your paddle and your
numbers then look about as bright as the ball (`BR_BRIGHT`, 80).

The host's paddle is at the bottom of its court (row 11), the guest's at
the top (row 0); the guest's screen is the host's turned round (x -> 11 -
x, y -> 11 - y), so both see themselves at the bottom, bright (`BR_MAX`),
and the other at the top (`BR_MID`); the guest's Left/Right are turned
round with it. As one-player TENNIS otherwise: Left/Right move (a pixel
every 50 ms held), A as the ball meets you is a smash (that return is
faster), B a slice (it bends just past the middle), a swing takes 480 ms
to recover from, edge pixels send the ball their way. **The middle pixel
sends an angled ball back straight and a straight one off at an angle**,
either way at random (two players who only met the ball kept it straight; in
one-player TENNIS the middle always sends it straight, the CPU aims).

- **The court is the same both ways:** the net is two dotted rows, row 5
  on even x and row 6 on odd x (`BR_LOW`; turned round it is the same
  picture); a serve starts on the server's side of the middle (row 5
  toward the host, row 6 toward the guest: six rows to either paddle); a
  slice bends at row 6 going down and row 5 going up. Serves alternate
  from the first, which **a coin toss** gives (below); the rally starts at
  170 ms a row, 4 ms quicker each return, down to 90.
- **The coin toss, before each match, on both screens**: both paddles, a coin spinning in the middle (its face 6, 4,
  2, 4 pixels wide as it turns, rim `BR_MAX`, face `BR_MID`, each quarter
  turn a little slower, a tick each), it lands face up (a rising "ting"),
  then rolls as a 2 x 2 token to the paddle of the player who serves
  first, which blinks (that player's pock): 2.5 s. The host picks at
  random; the pick and the coin's clock are in the shared state, so both
  boards show the same toss, each from its own side.
- **The record**: matches won
  between these two boards, ever, kept on both (`save.h`, "versus").
  Shown before the session's first match (2 s) and after each match: your
  number at the bottom (`BR_MAX`), the other's at the top (`BR_MID`), the
  net between them, as on the court; up to 99 each. When two boards meet,
  the host takes the guest's stored record if it has more matches in it
  than its own (a board that forgot the pair: 3 pairs are kept), and both
  save it after the session if it grew.
- **First to 5 points.** The score between points: yours left (`BR_MAX`),
  the other's right (`BR_MID`), never turned round. After a match: the
  score for 2 s (a mark above the winner, `BR_HIGH`), then the record,
  whose winner's number goes up half a second in (a two-note "ding").
  **A on both plays again in the same session**, from 3 s after the match
  (pressed sooner, it waits, so the record is always seen): a bar under
  each digit on the score, at the right edge beside each number on the
  record, once its player has pressed A (yours blinks until then); then a
  new coin toss. **B leaves** (the other board then shows "THE OTHER
  LEFT"). No high score (scoreless).
- **The other's racket in the air** shows at `BR_LOW` beside its paddle
  (yours at `BR_MID`, as in one-player TENNIS).
- **Sounds:** your pock and the other's at their two pitches, smash and
  slice for both, your own swing whoosh only for you, the wall tick, the
  point jingle (won or lost, from your side), the match's win or lose
  tune, the intro on a rematch.
- **The snapshot** (11 bytes): ball x/y, both paddles, both scores, phase
  (serve, rally, point, over, coin, record), the ball shown (a serve
  blinks), both swings, both "again" flags, the match number, the newest
  sound event and its count, the phase's clock (frames, for the coin and
  the screens after a match), who the coin gave the first serve, the
  record. The fingerprint hashes the same fields as numbers. The coin's
  sounds and the record's "ding" come from the clock on each board (a lost
  frame skips a tick, never repeats one).
- **The bot** (`tennis::twoBot()`, test builds only) plays one side from
  what that board shows: it follows a ball coming its way to where it will
  cross its row (walls included, a slice's bend not), aims one pixel off
  now and then and three off about one return in nine, swings A or B now
  and then, and asks for a rematch a second after a match. Bot against bot
  a match takes about two minutes.

## Roster

Status: **ported** = the 2026-10-30 port, to rework; **done** = reworked
for this engine, with its tests.

### Arcade, reworked

| Game | Status | D-pad | A | B | Sound |
|---|---|---|---|---|---|
| BRICKS | done | Left/Right move the paddle: a tap one pixel, held it runs (`engine::slide`); a ball over the paddle's end pixel is caught even heading past it | launch the ball (lean the D-pad to aim) | hold to catch the ball on the paddle; let go to throw it the way the D-pad leans | intro, paddle blip, brick pings rising by row, wall tick, lost-ball sweep, level-clear jingle |
| TENNIS | done | Left/Right move the paddle (a tap one pixel, held it runs; TENNIS FOR TWO too) | press as the ball meets you: a fast smash | press as it meets you: a slice that curves | intro, two "pock" pitches (you, the CPU), point jingle, set win/lose |
| TENNIS FOR TWO | done (RADIO=1) | Left/Right move your paddle (each sees theirs at the bottom) | smash; pair; after a match, again | slice; after a match, leave | as TENNIS, both players' pocks, point and match tunes from your side |
| SNAKE | done | steer to that heading (a second press inside a step is queued) | hold: sprint (double speed, double points) | - | intro, eat chirp rising with length, death noise, win tune at 48 |
| MUNCHER | done | steer to that heading (a turn waits until it opens) | - | - | intro, dot blips, power-up sweep, ghost eaten, death, maze clear |
| FROG | done | hop that way (one per press) | - | - | intro, hop blip, splash, squash, home jingle, a tune for the four bays (they open again, the lanes quicker; no win) |
| BLOCKS | done | Left/Right shift (auto-repeat), Down soft drop (held onto the stack it settles at once), Up turns as A (no hard drop since 2026-11-22: a newcomer's Up slammed the piece down); a landed piece can still slide or turn for 0.4 s (or a fall step, if longer; each move starts it again, 15 a piece); the pieces come in shuffled sets of seven | rotate clockwise (Up too) | rotate counter-clockwise | intro, move tick, lock thud, 1-4 line chimes, level-up, top-out; the full 12-wide well, the ghost (where the piece lands) at BR_LOW, no next-piece preview (a 10-wide well with one was tried 2026-11-21 and taken back out 2026-11-22) |
| TOWER | done | - | drop the row | - | each good drop plays the next note of a rising tune; perfect drop sparkle (the second in a row gives a lost pixel back, with a high note); fall |
| FLAP | done | Up also flaps | flap | - | intro, flap whoosh, pass blip, crash |
| INVADERS | done | Left/Right move (a tap one pixel, held it runs); an alien's shot takes at least 0.6 s to reach you, however low they are | fire (held: auto-fire, limited) | smart bomb (one a wave): clears the lowest row | intro, marching beat that speeds up, shot, hit, player hit, wave clear |
| STEROIDS | done | Left/Right rotate (8 ways), Up thrust | fire | hyperspace | intro, shot, rock break by size, thrust hiss, death |
| ECHO | done | the four pads of the cross on the left (Up, Right, Down, Left) | the pad on the right | the pad left of it (a little lower) | each pad its own note (a pentatonic scale), the sequence played back, success and fail |
| WHACK | done | the four holes of the cross on the left (a target stays up 1.5 s, 0.65 s by 25 points, then on down to 0.42 s) | the hole on the right | the hole left of it (a little lower) | intro, bonk, miss, bomb (don't hit the dim blinking ones) |

The briefs above are the target; each game's file says what it does.

### New

| Game | Status | Kind | Controls | Sound |
|---|---|---|---|---|
| PINBALL | done | a 12 x 24 table, the view follows the ball; 3 bumpers, 3 drop targets (a full set pays 200 x a growing multiplier), a plunger lane, no slingshots | Left: left flipper (held = up); A: right flipper; Down: plunger (hold to charge, let go to launch; any plunge, and the automatic one after 6 s, takes the ball out of the lane, harder after a longer hold); B: nudge (4 in 4 s: tilt) | intro, flipper clack, 3 bumper dings, target ping, set fanfare, plunger sweep, drain sweep, tilt buzz, lose tune |
| LEAP | done | a side-scrolling platformer, 3 levels (150-180 columns, checkpoint, flag; platforms, spikes, pits); walkers, hoppers, spiky ones; bonus stones give coins or the power-up seed; 3 lives; keeps the level reached: the next round opens on a title (A goes on, B held 2 s starts from level 1) | Left/Right run (a walk that becomes a run after 0.5 s held), A: jump (hold for higher; coyote time and jump buffer), B: throw a spark (only with the power-up) | intro, jump, land, coin, stomp, bump, brick break, power-up jingle, spark, hurt, death, checkpoint, level-clear jingle, win and lose tunes |
| RALLY | done | a top-down racer in 3 races (3 courses: tighter bends, narrower road, 4/5/6 rivals); 3 laps each, 4 checkpoints a lap add time to a 35 s clock; rivals with their own speed and line; grass slows you, bumps cost speed ; races 1 and 2 must end on the podium and race 3 must be won, or the round is lost (2026-11-22) | Left/Right steer (the rate grows with speed; bends push you outward), A (or Up): hold to accelerate, B (or Down): brake | intro, 3-2-1 beeps and a higher GO, checkpoint chime, final-lap sting, race-finish jingle, overtake blip, bump crunch, off-road rumble, brake squeal, lose and win tunes |
| ARENA | done | waves of enemies in a walled 12 x 12 arena (a new pillar layout every 3 waves): chasers 10, shooters 20 (2 hits, slow shots), splitters 15 (two chasers when hit), a big 2 x 2 one every 5th wave 100 (8 hits); a wave clear pays 50 x wave; 3 hearts, 1 s of invulnerability after a hit; pickups: heart, spread shot (3 bullets, 8 s) | D-pad moves (8 ways) and aims; A: fire (hold: auto-fire with the aim locked, so you strafe); B: dash 3 px, invulnerable, 1.5 s cooldown (a BR_HIGH pip in the bottom-left corner when ready) | intro, shot, enemy hit, enemy death noise, player hit, dash whoosh, pickup, big-one entrance sting, wave-clear jingle, lose tune |
| LANTERN | done | an adventure in one scrolling world of 240 x 220 pixels (20 x 18 screens: meadow, forest, lake and island, mountains, three dungeons with mazes, the Dark Heart), the view follows you; outdoors is day, under a roof only light shows things: yours (candle, then lantern), cut into shadow by walls, plus torches, lava and shrines; sword, lantern, pick, raft, keys and doors, 4 heart containers, 24 gems, 3 shards to open the last gate; signs (a soft slow pixel) show a thing dim with a blinking arrow toward it, chests (a bright quick blink) give it; slimes, bats, knights, spitters, wisps, 4 bosses; shrines heal, save and are where you wake after a fall (no game over); **progress is kept** across exits, sleep and cell changes (a kept game opens on the lantern picture: A carries on, B held 2 s starts anew); the world comes from `tools/lantern_world.py`, which proves it can be finished; map picture `docs/lantern-world.png`, screens `docs/lantern-scenes.png` | D-pad walks (a pixel every 110 ms, both axes); A: sword slash (two pixels ahead and one each side; cuts brambles, with the pick breaks cracked rock); B tapped: hearts, keys, shards; B held: the map (a pixel for every 20 x 20) | intro, slash, hit, kill, hurt, gem, key, door, locked, bramble, rock, shrine, heart, shot, boss sting, map; jingles for an item, a shard, the gate, a fall, the win |
| PALACE | done (12 levels) | careful steps, ledges, traps and sword fights in rooms of three floors of four rows and twelve one-column tiles (across the room is the screen: walk off an edge and the next room shows; up and down the screen follows the hero, his floor the middle one, so the floor above and the floor below are always in sight, sliding a row a frame, since 2026-11-22); the hero 1 x 3 at `BR_MAX`, guards the same at `BR_HIGH` with the sword out, a pose borrowing a pixel (mockups `docs/palace-mockups/`); spikes (up when you are two tiles away; running, landing or falling onto them kills), loose floor (shakes 0.45 s, falls, hurts whoever is below), choppers (shut 0.2 s every 1.5 s), plates that open their gates for good, the exit's plate and door; potions (a pip back), big potions (a pip more for good, kept); falls: one floor safe, two cost a pip, three kill; sword fights three tiles apart, the guard's blade goes back before he strikes (the tell), parried he staggers; better guards tell less, block more and take more hits; no clock, a death restarts the level with full health, the level reached is kept (item `ITEM_PALACE`; a kept game opens on the title: A carries on, B held 2 s starts anew); 12 levels (the cells, the halls, the tower, the gatehouse, the pit, the bridges, the cistern, the barracks, the choppers, the roofs, the vaults, the throne; guards from skill 1 to the last level's duel at 9) come from `tools/palace_levels.py`, whose solver proves each can be finished and whose dead-end search proves no place leaves you with neither the way out nor a death; the host tests play each route through the game | Left/Right held: run (a tile each 130 ms; off an edge you fall); the other way the hero turns first (a press under 0.2 s only turns, 2026-11-22); B held + Left/Right pressed: a careful step (never off an edge, safe on spikes; facing the other way it turns); A: jump (standing two tiles on, running four); Up: climb to a ledge above (hang, Up held pulls up), at the open door the next level; Down: hang from the edge, Down again drops; falling, Up held grabs a ledge; in a fight A strikes, B parries, Left/Right step; B tapped: your pips | intro, jump, land, grab, climb, clang, hit, hurt, spikes, shake, crash, gate, potion, big potion, chopper snap, death, a guard down; door and win tunes (tones only) |

### Tools

| Game | Status | Kind | Controls | Sound |
|---|---|---|---|---|
| MUSIC | done | one card of five tools, scoreless and patient; a picker (an icon each, the name scrolls once settled, a small cross when the volume is OFF): PLAY, REC, LISTEN, METRONOME, MORSE; the picker opens on the last mode used; the way out of the card is B + A (B alone only leaves LISTEN and a stopped METRONOME). PLAY: a piano roll scrolling left (a column every 80 ms; the sounding note `BR_MAX` at the right edge, the past `BR_MID`; silent, the note the D-pad points at waits there `BR_LOW`; the row is the pitch: 11 rows, row 0 never holds a note). REC: the same instrument written into a take (3 bytes a note: pitch, the rest before it, its length, in 20 ms frames; up to 96 notes in 288 bytes of RAM, kept through sleep and across the other cards, lost with the cell; the saved state is LANTERN's), a corner dot blinking at `BR_HIGH`, stops after 4 s without a note or when full, then goes to LISTEN; left with B + A mid-take it keeps what was played but not the gesture's own note. LISTEN: the take on a loop with the roll, a dot on row 0 showing where; with no take it says NO TAKE. METRONOME: a pulse (6 x 6 at `BR_HIGH` on the downbeat, 4 x 4 at `BR_MID` on the others) and the beat's pip; stopped, the tempo in the 3x5 digits and the beats as pips; the beats ride an accumulator of frame time. MORSE: the key sounds B6 while held; the letter is shown big in the font (`text::drawChar`); the pattern so far on row 11 | PLAY and REC: the D-pad picks the note (none C, Up D, Up+Right E, Right F, Down+Right G, Down A, Down+Left B, Left high C, Up+Left high D), A sounds it while held, B a semitone up; a change of direction while held slides to the new note (one that lasts a single frame is ignored); the octave (5, 6 or 7; 6 at first) is Up/Down on PLAY's icon in the picker. LISTEN: A pauses/resumes, B back. METRONOME: Up/Down tempo 40-208 (the step is 5 after 1.2 s held), Left/Right 1, 2, 3, 4 or 6 beats a bar (4 at first), A start/stop, B back (stopped). MORSE: A is the key (a press under 2 dots is a dot, longer a dash; 3 dots of silence end the letter; a dot is 1200 / wpm ms), Up/Down speed 5-20 wpm (10 at first), B: the board sends a random letter and waits for it keyed back | intro; the instrument and the Morse key are a held tone (`sound::hold()`, retuned at once); the metronome's two clicks (4 kHz on beat 1, 2.4 kHz on the others); Morse: the board's letter in the same tone (a dash is 3 dots), a chime for right, a low noise buzz for wrong |
| DRAW | done | a 12 x 12 pixel editor with 8 saved pictures (items `ITEM_PICTURE(0..7)`, 72 bytes each, two pixels to a byte, `picture.h`), scoreless and patient. Three screens. GALLERY: one picture at a time, full screen, as drawn (no current cap: a picture of many `BR_MAX` pixels draws more, up to about 34 mA); the card opens on the last slot used (slot 1 at first) with its number 1..8 in the 3x5 digits (`BR_HIGH`) for 0.6 s, and the number shows again after each slot change; an empty slot is a dotted frame and a small cross, all `BR_LOW`. EDITOR: the picture with a cursor that blinks at 4 Hz between the pixel's own light and the brush (against a contrasting light where those are the same light, or the brush is OFF on an off pixel), the brush shown solid for 0.4 s after a change (not the eraser: off would hide the cursor); the brush order MAX, HIGH, MID, LOW, OFF (never BRIGHT: it looks like HIGH; the DIM brush went with the 1-unit light, 2026-11-21). SLIDESHOW: each non-empty picture 3 s, the next sliding in from the right a column a frame; `engine::keepAwake` while it runs. The one plain static is the last slot used | GALLERY: Left / Right the previous / next slot (wraps, repeats); A edit this slot (an empty one starts all off); B (tap) the slideshow from this picture, or a low buzz with none; Down held 2 s empties the slot (a bar fills along row 11, a sweep at the end; let go early and nothing). EDITOR: the D-pad moves the cursor a pixel a press, repeating, stopping at the edges; A paints the brush, and held while the cursor moves paints every pixel it passes; on a pixel that already has the brush's light A clears it, and held that stroke clears the brush's light only (2026-11-21); B (tap) next brush; B held 0.8 s done: the picture is stored (all off empties the slot) and the gallery shows it; B + A or the board sleeping store it too (`onLeave`), changing nothing else (B acts on its release and only if A wasn't down meanwhile, A doesn't paint while B is down, a paint made in the 150 ms before B came down is undone). SLIDESHOW: any press ends it, back to the gallery on the picture showing, and that press does nothing there | intro; soft and short: a tick per paint, a blip per brush change (higher for the brighter ones), a three-note chime on done, a sweep down on empty, a low buzz for no pictures; nothing while the cursor moves or in the slideshow |
| BADGE | done | a name typed on the board with a letter wheel, then scrolled until a press (item `ITEM_BADGE`: 1..32 bytes of printable ASCII, and 0x7F for the font's heart), scoreless and patient. Opens into SHOW if a text is stored, else into the EDITOR. SHOW: the text scrolls right to left through the scroller (the font, rows 2..8, `text::startR` at `BR_HIGH`, 50 ms a column) with a 0.3 s gap between passes, for as long as it is left: `engine::keepAwake`. EDITOR: on the stored text with the cursor on its last character (an empty text opens on one 'A'); the character at the cursor big and centred (`BR_HIGH`), a sliver of the one before and after at the edges (`BR_LOW`; a space is a steady `BR_LOW` bar on row 9), the position on row 10: a pixel a character at `BR_LOW` (spread when the text is longer than 12), the cursor's at `BR_HIGH`; an empty text is a blinking underscore. The wheel: A-Z, space, 0-9, a-z, then ! ? . , ' - + & : / @ # * ( ) = and the heart | SHOW: any press stops it and opens the EDITOR (that press does nothing there). EDITOR: Up / Down roll the character at the cursor through the wheel (Up = next; repeats; wraps both ways); Left / Right move the cursor, and Right past the last one adds a character (up to 32, then a low buzz) starting at 'a' after a lower case letter, '0' after a digit, else 'A'; B (tap) deletes the character at the cursor (the rest closes up; the only one: an empty text, and Up / Down start a character at 'A'); A (tap) done: trailing spaces trimmed, stored, shown (an empty text empties the slot, a low buzz, and stays); B + A or the board sleeping store the text too if it was changed (`onLeave`). B acts on its release and A on its release, neither if the other came down meanwhile: the exit gesture never changes the text | intro; a tick per wheel step, a blip per cursor move, a lower blip per delete, a three-note chime on done, a low buzz at the 32-character limit and for nothing to keep; nothing while showing |
| CLOCK | done | the time of day, set by hand (group 4; a UI over `wall.h`, kept in RAM through sleep), scoreless and patient; the board may sleep, the scheduler wakes it to ring. VIEW: HH over MM in the 3x5 digits at `BR_HIGH` (`ring::drawTime`'s places, 24 h, two digits), row 11 the seconds, a pixel to each 5 s as a bar filling from the left (`BR_LOW`); with the clock not set (power-on, the cell came out) two dashes over two dashes blinking at 1 Hz and "A: SET THE CLOCK" scrolls once. SET: five fields, hour, minute, day, month, year, the current one blinking (3 Hz, `BR_HIGH` and off), the others steady at `BR_LOW`; hour and minute are HH over MM, day and month DD over MO (the day above), the year 20 over YY; row 11 five pips, the current one `BR_HIGH`; left alone 1.5 s on a field its name scrolls (any press ends the scroll and acts); it starts from the clock's own time, or the build date at 12:00 | VIEW: A set; B (tap) the date scrolls ("FRI 13 NOV 2026"; with no clock the hint); Up held MM over SS (to read the clock against a phone: the drift); Down (tap) the "time at wake" switch (`TS_SHOW_AT_WAKE`), "AT WAKE ON" / "AT WAKE OFF" scrolls, saved at the press; Left (tap) the clock's details scroll, "LSI 32768.0HZ TRIM +0.0PPM". SET: Up / Down change the field (repeating, wrapping; the day is clamped to the month when the month or year changes), Left / Right the previous / next field (wrapping), A done (`timers::setClock()` with the seconds at 0 when A is let go, a chime), B cancels. B and A act on their release and neither if the other came down meanwhile: the exit gesture changes nothing; a button held at the opening counts only once lifted (`toolin.h`) | intro; a tick per step, a blip per field move, a chime for done and for the switch |
| TIMER | done | a countdown (group 4; the timer's state lives in `timers.h`, not the pool: it runs on in the other cards and asleep and rings by itself, the card reads it every frame), scoreless and patient. SET (nothing running): the length as MM over SS at `BR_HIGH`, from the last length kept in the settings (5:00 the first time), 0:10 to 99:50. RUNNING: the time left as MM over SS rounded up (0:01 is the last second), row 11 a bar shrinking with the time left (`BR_LOW`, a pixel to each twelfth); rung and unanswered, waiting to ring again: 00 over 00 blinking (2 Hz). STOPWATCH (2026-12-22; in `timers.h` too, it counts on in the other cards and asleep; the card opens on it while it runs and no timer does): MM over SS, up to 99:59, row 11 one pixel at the tenth of a second; running, the board stays awake 10 minutes after the last press (`engine::keepAwake`) | SET: Up / Down +/- 1 minute, Left / Right +/- 10 seconds (all repeat; they stop at the ends); A (tap) start (the length is written to the settings at once). RUNNING: A (tap) stop, back to SET on the length it had. B (tap) the stopwatch and back ("STOPWATCH" / "TIMER" scrolls); both can run. STOPWATCH: A start / stop / go on, counted from the press; Down back to 0 when stopped; Up held SS over the hundredths. A acts on its release and not if B came down meanwhile (the exit gesture changes nothing) | intro; a tick per step, a chime on start, a falling sweep on stop |
| ALARM | done | the alarm's time, its days and its switch (group 4; the settings live in `timers.h` and flash, the alarm needs the clock and rings by itself), scoreless and patient. The alarm time as HH over MM at `BR_HIGH`, the chosen field (hour, minute, the days: row 11) blinking at 3 Hz; row 11: the whole row every day, its first 8 pixels Monday to Friday (`TS_WEEKDAYS`, 2026-12-22); on a solid bar at `BR_HIGH`, off a dotted one at `BR_LOW`; two pixels blinking at the top right (column 11, rows 0-1) while a snooze is pending | Left / Right the field before / after (on the days "EVERY DAY" or "MON TO FRI" scrolls); Up / Down change it (repeating, wrapping; the minutes go by 5 once held 1.5 s; the days a press each); A (tap) on / off with "ALARM ON" / "ALARM OFF" (with no clock, on is refused: a low buzz and "SET THE CLOCK FIRST"); B (tap) when it rings next ("IN 7H 23M", "OFF", "SET THE CLOCK" when it is on but the clock was lost); Down while snoozing: the first press cancels the snooze (the alarm is switched off and on again, tomorrow's ring stays) and "SNOOZE OFF" scrolls, it is not a step. Every change goes through `timers::setSettings()` at once, `timers::save()` in `onLeave`. B and A act on their release and neither if the other came down meanwhile | intro; a tick per step, a blip per field, a chime for ON, a tick for OFF and for a cancelled snooze, a low buzz for the refusal |
| DICE | done | one to four dice, scoreless (a tool since 2026-11-21); d4, d6 (pips), d8, d10, d12, d20, d100 (two at most) or a coin, a new kind's name shown 0.8 s (a D over its number); the total of two dice or more (not coins): under two d6, below a line; for the others it takes turns with the dice (1.5 s / 1 s) (2026-12-22) | Up/Down: 1-4 dice; Left/Right: the kind; A rolls; B holds the shown result | rattle noise, land click |
| LIFE | done | Conway's Game of Life, scoreless and patient (a tool since 2026-11-21) | D-pad: move the cursor (paused) / Up, Down: speed (running); A: toggle a cell (paused; hold 0.8 s: clear, 1.6 s: random cells, one in three) / random glider (running); B: run / pause | blips on births when running (soft), clear sweep |
