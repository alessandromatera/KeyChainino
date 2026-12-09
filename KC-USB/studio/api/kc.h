/*
 * kc.h: the KC API. Write your own game for the KC-USB.
 *
 * Version 1 (2026-11-25): drafted on paper first, then built (README.md in this folder: what each
 * call stands on, how a game is built, and what is still open).
 *
 * ------------------------------------------------------------------------------------------------
 * A game is one file:
 *
 *   #include <kc.h>
 *
 *   GAME("DOT");                // its name: the menu scrolls it
 *
 *   int x = 6;                  // your variables, as in any Arduino sketch
 *
 *   void setup() {              // a round starts (the screen is clear)
 *   }
 *
 *   void loop() {               // 50 times a second: draw the whole picture
 *     clear();
 *     if (pressed(BUTTON_LEFT)) x = x - 1;
 *     if (pressed(BUTTON_RIGHT)) x = x + 1;
 *     drawPixel(x, 6);
 *   }
 *
 * What is different from an Arduino:
 *
 * - The KC runs your game; your game doesn't run the KC. The menu starts it: the KC plays its
 *   tune and fades it in, calls setup() once, then loop() 50 times a second (every 20 ms). When
 *   loop() returns, the KC shows what you drew. So each loop(): clear(), then draw everything.
 *   (What you don't clear stays as it was: shiftScreen() and trails build on that.)
 * - Every round starts fresh: your variables go back to the values you wrote in the file, then
 *   setup() runs, as if the board had just been switched on. To keep something from one round to
 *   the next (a level reached, a picture), save() it.
 * - A round ends when you call win() or lose(): the KC plays the tune, shows the score and the
 *   record, and goes back to the menu. A TOOL never ends: the player leaves when they like.
 * - Holding B + A together leaves, in every game: the KC does it for you. So never ask the player
 *   to hold B and A together. Let go early and the game is paused; any button carries on.
 * - Left alone, the board goes to sleep by itself, even in the middle of a round; waking it brings
 *   the round back in the pause.
 * - No pins, no Serial. No floating-point hardware: float works, but slowly and taking a lot of
 *   room. Whole numbers are best (speeds in milliseconds, positions in 1/256 of a pixel).
 * - Your variables have 1,152 bytes of RAM. A uint8_t is 1 byte, an int 4: an array of 100 int
 *   takes 400. Big arrays go outside your functions (inside, they take room from the stack).
 *   Constants (const) don't count: they stay in flash, where there is plenty of room.
 */
#ifndef KC_H
#define KC_H

#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>  // abs()

#include "kcabi.h"  // the KC's side of these calls (Inside, at the end)

/* ================================================================================================
 * Your game
 * ================================================================================================
 *
 * Exactly one of these three, at the top of the file, names it and says what it is:
 *
 *   GAME("CATCH");          a game: it has a score, it ends with win() or lose(), the KC keeps
 *                           its record
 *   TOOL("LAMP");            something to play with or look at: no score, no end; it sits in the
 *                           menu's TOOLS card with DICE and DRAW
 *   GAME_FOR_TWO("RACE");   a game for two KCs over the radio: the KC first finds the other board
 *                           (held next to it, both players press A), then runs setup() and loop()
 *                           on both boards together ("Two players", below)
 *
 * The name: capital letters, digits and spaces, up to 16 characters.
 */
#define GAME(name) KC_GAME_AS(KC_KIND_GAME, name)
#define TOOL(name) KC_GAME_AS(KC_KIND_TOOL, name)
#define GAME_FOR_TWO(name) KC_GAME_AS(KC_KIND_TWO, name)

/* Its picture in the menu, if you want one: 11 rows of 12 characters, drawn as drawImage() reads
 * them ('#' lit, '.' dark; the bottom row is the menu's, so it isn't yours). With no ICON the menu
 * shows the name's first letter.
 *
 *   ICON("............"
 *        "....####...."
 *        ...           // 11 rows in all
 *        "............");
 */
#define ICON(picture) KC_ICON_AS(picture)

/* Its tunes, if you want them (melodies as play() reads them, in "Sound"). With none the KC plays
 * its own short ones. */
#define INTRO_TUNE(melody) KC_TUNE_AS(kc_intro, melody)  // as the round fades in
#define WIN_TUNE(melody) KC_TUNE_AS(kc_win, melody)      // after win()
#define LOSE_TUNE(melody) KC_TUNE_AS(kc_lose, melody)    // after lose()

/* Yours to write. */
void setup();  // a round starts; the screen is clear, your variables are as you wrote them
void loop();   // 50 times a second: move things, then draw the whole picture
/* Yours too, only if you need it: the KC calls leave() when the player leaves with B + A, and
 * when the board goes to sleep in the middle of a round (it carries on when woken). The place to
 * save() where the player is. Only save there: the round may well go on. */
void leave() __attribute__((weak));

/* The score: add to it as the player earns points (0 to 65535). At the end of the round the KC
 * shows it, keeps it if it's the best on this board, and says RECORD! when it is. A TOOL has none. */
extern uint16_t score;

void win();   // the player won: the round ends when this loop() returns
void lose();  // the player lost: the same
int record(); // the best score of this game on this board so far (0 if none)

/* Something to watch for as long as it shows (a scrolling name, a slideshow): keepAwake(true) and
 * the board doesn't sleep for want of a button until keepAwake(false). Every round starts with
 * false. */
void keepAwake(bool on);

/* ================================================================================================
 * The screen
 * ================================================================================================
 *
 * 12 x 12 lights. x goes 0..11 from left to right, y 0..11 from the top down:
 *
 *     (0,0)  . . . . . . . . . . .  (11,0)
 *       .                             .
 *     (0,11) . . . . . . . . . . .  (11,11)
 *
 * Each light has five steps, OFF, DIM, MEDIUM, BRIGHT and FULL (0 to 4), each clearly brighter
 * than the one below. Two things the player must tell apart get different steps (or one blinks).
 * Light costs battery: FULL for the few pixels that matter (the player, the ball), BRIGHT for
 * what you hit or catch, MEDIUM or DIM for big areas (walls, the ground). A screen all at MEDIUM
 * uses a fifth of what a screen all at FULL does.
 * (Not LOW and HIGH: in Arduino those are a pin's 0 and 1.)
 *
 * Whatever falls outside the screen is left out: drawing half off an edge is fine.
 * Nothing shows until loop() returns (or delay(), scroll()), and the picture stays as you left it
 * from one loop() to the next until you clear() or draw over it.
 */
enum : uint8_t { OFF = 0, DIM = 1, MEDIUM = 2, BRIGHT = 3, FULL = 4 };

#define SCREEN_WIDTH 12
#define SCREEN_HEIGHT 12

void clear();                                      // every light off
void fillScreen(int light);                        // every light at this step
void drawPixel(int x, int y, int light = FULL);
int getPixel(int x, int y);                        // its step, OFF to FULL (OFF outside the screen)
void drawLine(int x0, int y0, int x1, int y1, int light = FULL);
void drawRect(int x, int y, int width, int height, int light = FULL);  // the outline
void fillRect(int x, int y, int width, int height, int light = FULL);  // filled
void drawCircle(int x, int y, int radius, int light = FULL);           // round (x, y)
void fillCircle(int x, int y, int radius, int light = FULL);

/* A picture written as text, one character a light, the rows one after another:
 *   '.' or ' '   left as it is: you see what's behind
 *   '0'          OFF
 *   '1' to '4'   DIM, MEDIUM, BRIGHT, FULL
 *   '#'          FULL
 * width: how many characters make one row. Its top left corner goes at (x, y). Given a light,
 * every lit character is drawn at that light instead (a sprite that flashes, or dims).
 *
 *   const char HEART[] = "##.##"
 *                        "#####"
 *                        ".###."
 *                        "..#..";
 *   drawImage(3, 4, 5, HEART);
 *   drawImage(3, 4, 5, HEART, DIM);
 */
void drawImage(int x, int y, int width, const char* picture);
void drawImage(int x, int y, int width, const char* picture, int light);

/* Text standing still: letters 7 rows tall in rows 2 to 8, 1 to 5 columns wide each (about two
 * fit). drawChar() puts one with its left column at x; drawText() puts a few side by side and
 * returns the column after the last. */
void drawChar(int x, char c, int light = FULL);
int drawText(int x, const char* text, int light = FULL);

/* Small digits, 3 wide and 5 tall: the number's last digit ends at column xRight, its top row is
 * y. Three digits fit across. 0 to 65535. */
void drawNumber(int xRight, int y, int number, int light = FULL);

/* Text that scrolls across the screen: the game waits until it has gone by (any button skips
 * it). For a title, GAME OVER, a message. scrollNumber() scrolls a number the same way. */
void scroll(const char* text);
void scrollNumber(int number);

void invertScreen();               // bright for dark and dark for bright: a flash when hit
void shiftScreen(int dx, int dy);  // move the whole picture (what comes in is dark): scrolling

/* ================================================================================================
 * The buttons
 * ================================================================================================
 *
 * The D-pad under your left thumb, B and A under your right (B on the left of A).
 * Name one button, or several joined with |:  pressed(BUTTON_LEFT | BUTTON_RIGHT).
 *
 * pressed() and released() are true in the one loop() after it happened, however many times you
 * ask in that loop(). A press shorter than a loop() is never lost.
 */
enum : uint8_t {
  BUTTON_UP = 0x01,
  BUTTON_DOWN = 0x02,
  BUTTON_LEFT = 0x04,
  BUTTON_RIGHT = 0x08,
  BUTTON_A = 0x10,
  BUTTON_B = 0x20,
  BUTTON_ANY = 0x3F,
};

bool pressed(int buttons);   // went down: once per press (jump, fire, a step)
bool released(int buttons);  // came up
bool held(int buttons);      // down now (run, steer, charge)
/* A press, then again and again while it stays down (after 0.3 s, every 0.12 s): a cursor, a
 * number to set. */
bool repeated(int buttons);
int heldTime(int button);    // how long it has been down, ms (0 if up): a charged jump

int dx();  // the D-pad across: -1 Left, +1 Right, 0 neither (or both)
int dy();  // the D-pad up and down: -1 Up, +1 Down (y grows downwards)

/* Left and Right for something that slides along a row (a paddle, a cannon): a tap moves it
 * exactly one pixel; held, it carries on after 0.12 s, a pixel every `everyMs`. Returns -1, 0 or
 * +1: the step to take now. Call it once each loop(). (Plain "while held, a pixel every 40 ms"
 * moves a quick tap two or three pixels: found playing the KC's own BRICKS.) */
int slide(int everyMs = 60);

/* ================================================================================================
 * Time
 * ================================================================================================
 *
 * Game time stops while the game is paused, so a pause never costs the player anything.
 */
#define LOOP_MS 20  // a loop() every 20 ms: 50 a second

uint32_t millis();  // ms of game time since setup()
uint32_t frames();  // loop()s since setup(): 50 a second
/* True once every `ms` of game time (counted in loop()s of 20 ms, true on the very first):
 *   if (every(500)) blink = !blink;    */
bool every(int ms);
/* Show what is drawn and wait. Short waits for a flash or a sweep across the screen (up to half a
 * second or so); keep time with millis() or every() for anything longer. B + A still leaves. */
void delay(int ms);

/* ================================================================================================
 * Random numbers
 * ================================================================================================ */
int random(int max);           // 0 to max - 1
int random(int min, int max);  // min to max - 1 (as Arduino's)

/* ================================================================================================
 * Sound
 * ================================================================================================
 *
 * A small speaker that sounds best between 1,000 and 4,500 Hz (octaves 6 and 7). Two layers:
 * effects (tone, sweep, noise) play over a melody, which goes quiet underneath and keeps its
 * time. The volume is the player's: they set OFF, EFFECTS, LOW or HIGH on the KC, never your
 * game. At EFFECTS the effects and noteOn() are heard and melodies are not: so anything the player
 * must hear is an effect.
 *
 * Music: original melodies, or tunes old enough to belong to everyone (folk songs, Beethoven,
 * Grieg). Never a melody from a game, a film or a song someone owns.
 */
void tone(int hz, int ms);               // a beep (up to 2,000 ms)
void sweep(int fromHz, int toHz, int ms); // the pitch slides: a jump, a laser, a fall
void noise(int hz, int ms);              // a rough sound around hz: a crash, an explosion

/* A melody, written as text:
 *   "C6 E6 G6 C7"   notes: the letter (C D E F G A B), # for sharp or b for flat, the octave
 *   "C6:2"          two beats long (no number: one beat)
 *   "R" "R:3"       a rest, one or three beats
 *   "T180"          the speed from here on: 180 beats a minute (at the start: T240)
 *   "C6 E G C7"     the octave left out: the last one written (6 at the start)
 * It plays by itself while the game goes on; a new play() replaces it, and starts again at T240.
 *   play("C6 E G C7:2");                 // up the chord and hold the top
 *   play("T120 G6 E C");                 // slower, and down again  */
void play(const char* melody);
bool playing();       // a melody or an effect is still sounding
void stopSound();     // all of it, now

/* A note held for as long as you like, for an instrument: noteOn() starts it (another pitch
 * changes it at once; the same one again does nothing, so call it every loop() while the button
 * is down), noteOff() ends it. Over everything else. */
void noteOn(int hz);
void noteOff();

/* The notes, in Hz (the same numbers as Arduino's pitches.h): tone(NOTE_A6, 200). */
enum : uint16_t {
  NOTE_C4 = 262, NOTE_CS4 = 277, NOTE_D4 = 294, NOTE_DS4 = 311, NOTE_E4 = 330, NOTE_F4 = 349,
  NOTE_FS4 = 370, NOTE_G4 = 392, NOTE_GS4 = 415, NOTE_A4 = 440, NOTE_AS4 = 466, NOTE_B4 = 494,
  NOTE_C5 = 523, NOTE_CS5 = 554, NOTE_D5 = 587, NOTE_DS5 = 622, NOTE_E5 = 659, NOTE_F5 = 698,
  NOTE_FS5 = 740, NOTE_G5 = 784, NOTE_GS5 = 831, NOTE_A5 = 880, NOTE_AS5 = 932, NOTE_B5 = 988,
  NOTE_C6 = 1047, NOTE_CS6 = 1109, NOTE_D6 = 1175, NOTE_DS6 = 1245, NOTE_E6 = 1319, NOTE_F6 = 1397,
  NOTE_FS6 = 1480, NOTE_G6 = 1568, NOTE_GS6 = 1661, NOTE_A6 = 1760, NOTE_AS6 = 1865, NOTE_B6 = 1976,
  NOTE_C7 = 2093, NOTE_CS7 = 2217, NOTE_D7 = 2349, NOTE_DS7 = 2489, NOTE_E7 = 2637, NOTE_F7 = 2794,
  NOTE_FS7 = 2960, NOTE_G7 = 3136, NOTE_GS7 = 3322, NOTE_A7 = 3520, NOTE_AS7 = 3729, NOTE_B7 = 3951,
  NOTE_C8 = 4186, NOTE_CS8 = 4435, NOTE_D8 = 4699, NOTE_DS8 = 4978,
};

/* ================================================================================================
 * Saving
 * ================================================================================================
 *
 * Each game keeps one thing in flash, up to 100 bytes: it stays when the board sleeps and when the
 * cell comes out. To keep several things, put them in a struct and save that. Saving takes a
 * moment: save when something is done (a level, a picture), never every loop(). Taking the game off the KC deletes what it kept, and its record.
 */
void saveBytes(const void* data, int length);  // what save() and load() use
bool loadBytes(void* data, int length);
template <typename T>
void save(const T& what) {  // keep it
  static_assert(sizeof(T) <= 100, "a game keeps up to 100 bytes");
  saveBytes(&what, sizeof(T));
}
template <typename T>
bool load(T& what) {  // put back what save() kept: false if nothing is kept (what is left as it was)
  return loadBytes(&what, sizeof(T));
}
void forget();  // delete what this game kept

/* ================================================================================================
 * Two players (GAME_FOR_TWO)
 * ================================================================================================
 *
 * setup() and loop() run on both boards, in step: loop() number 100 on one board is loop() number
 * 100 on the other. Each board can tell the other one number at a time. When the link is lost or
 * a player leaves, the KC says so and offers a rematch. No sleep, no pause and no save() while
 * two are playing (the radio is on).
 *
 * Player 1 is the referee: when the boards could see it differently (who was first, where a
 * random thing falls) player 1 works it out and tells player 2.
 *
 * win() and lose() end the match on this board, with no score and no record. Player 1 works out
 * who won and tells player 2, which ends a moment later, when the news arrives; the KC waits for
 * both before it offers the rematch.
 */
int player();             // 1 or 2
void send(int32_t n);     // tell the other board this number; it keeps hearing it until you change it
int32_t received();       // the other board's latest number (0 until it has sent one)
/* What the other board said reaches this one two loop()s or so later. */

/* ================================================================================================
 * The clock
 * ================================================================================================
 *
 * The KC keeps the time of day once its owner has set it (the CLOCK card, or KC Studio).
 */
bool clockIsSet();  // false until it is set (and after the cell has been out)
int hour();         // 0 to 23
int minute();       // 0 to 59
int second();       // 0 to 59

/* ================================================================================================
 * Small helpers (as Arduino's)
 * ================================================================================================
 * On whole numbers, so min(score, 100) works with any mix of int, uint8_t and uint16_t.
 * abs(n), the size of n without its sign, is the C library's. */
inline int min(int a, int b) { return a < b ? a : b; }
inline int max(int a, int b) { return a > b ? a : b; }
inline int constrain(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }


/* ================================================================================================
 * Inside (nothing here is needed to write a game)
 * ================================================================================================
 *
 * Your file is built into a game file of its own (KC Studio does it in the browser; `make` in
 * this folder on a computer: README.md), which goes on the KC beside its other games. It is not
 * built together with the KC's system: each call above is a small inline function that passes
 * your ints, in the exact sizes the system takes, to one table of functions the system keeps
 * (firmware/src/kcabi.h: KcApi). The table has a version, KC_API_VERSION: a newer firmware only
 * adds to it, so a game built today keeps working on every later firmware, and a game that needs
 * a newer table than the board has asks for a firmware update before it goes on.
 *
 * Your variables live in the KC's game pool (KC_GAME_RAM bytes): at the start of every round the
 * KC copies their starting values in and clears the rest, so each round starts as if the board had
 * just been switched on.
 */
#ifndef KC_STANDIN  // test/kc_host.cpp: a stand-in on the computer defines the calls itself

#define KC_TABLE (*(const struct KcApi* const*)(uintptr_t)KC_API_PTR)

/* Your ints, in the sizes the table takes: lights OFF..FULL, numbers clamped to fit. */
inline uint8_t kc_light(int v) { return (uint8_t)(v < (int)OFF ? (int)OFF : v > (int)FULL ? (int)FULL : v); }
inline int16_t kc_i16(int v) { return v < -32767 ? -32767 : v > 32767 ? 32767 : (int16_t)v; }
inline uint16_t kc_u16(int v) { return v < 0 ? 0 : v > 65535 ? 65535 : (uint16_t)v; }
inline uint8_t kc_buttons(int b) { return (uint8_t)(b & BUTTON_ANY); }

inline void win() { KC_TABLE->win(); }
inline void lose() { KC_TABLE->lose(); }
inline int record() { return KC_TABLE->record(); }
inline void keepAwake(bool on) { KC_TABLE->keepAwake(on); }

inline void clear() { KC_TABLE->clear(); }
inline void fillScreen(int light) { KC_TABLE->fillScreen(kc_light(light)); }
inline void drawPixel(int x, int y, int light) { KC_TABLE->drawPixel(kc_i16(x), kc_i16(y), kc_light(light)); }
inline int getPixel(int x, int y) { return KC_TABLE->getPixel(kc_i16(x), kc_i16(y)); }
inline void drawLine(int x0, int y0, int x1, int y1, int light) {
  KC_TABLE->drawLine(kc_i16(x0), kc_i16(y0), kc_i16(x1), kc_i16(y1), kc_light(light));
}
inline void drawRect(int x, int y, int w, int h, int light) {
  KC_TABLE->drawRect(kc_i16(x), kc_i16(y), kc_i16(w), kc_i16(h), kc_light(light));
}
inline void fillRect(int x, int y, int w, int h, int light) {
  KC_TABLE->fillRect(kc_i16(x), kc_i16(y), kc_i16(w), kc_i16(h), kc_light(light));
}
inline void drawCircle(int x, int y, int r, int light) { KC_TABLE->drawCircle(kc_i16(x), kc_i16(y), kc_i16(r), kc_light(light)); }
inline void fillCircle(int x, int y, int r, int light) { KC_TABLE->fillCircle(kc_i16(x), kc_i16(y), kc_i16(r), kc_light(light)); }
inline void drawImage(int x, int y, int width, const char* picture) {
  KC_TABLE->drawImage(kc_i16(x), kc_i16(y), kc_i16(width), picture, 0xFF);
}
inline void drawImage(int x, int y, int width, const char* picture, int light) {
  KC_TABLE->drawImage(kc_i16(x), kc_i16(y), kc_i16(width), picture, kc_light(light));
}
inline void drawChar(int x, char c, int light) { KC_TABLE->drawChar(kc_i16(x), c, kc_light(light)); }
inline int drawText(int x, const char* text, int light) { return KC_TABLE->drawText(kc_i16(x), text, kc_light(light)); }
inline void drawNumber(int xRight, int y, int number, int light) {
  KC_TABLE->drawNumber(kc_i16(xRight), kc_i16(y), kc_u16(number), kc_light(light));
}
inline void scroll(const char* text) { KC_TABLE->scroll(text); }
inline void scrollNumber(int number) { KC_TABLE->scrollNumber(kc_u16(number)); }
inline void invertScreen() { KC_TABLE->invertScreen(); }
inline void shiftScreen(int dx, int dy) { KC_TABLE->shiftScreen(kc_i16(dx), kc_i16(dy)); }

inline bool pressed(int buttons) { return KC_TABLE->pressed(kc_buttons(buttons)); }
inline bool released(int buttons) { return KC_TABLE->released(kc_buttons(buttons)); }
inline bool held(int buttons) { return KC_TABLE->held(kc_buttons(buttons)); }
inline bool repeated(int buttons) { return KC_TABLE->repeated(kc_buttons(buttons)); }
inline int heldTime(int button) { return KC_TABLE->heldTime(kc_buttons(button)); }
inline int dx() { return (held(BUTTON_RIGHT) ? 1 : 0) - (held(BUTTON_LEFT) ? 1 : 0); }
inline int dy() { return (held(BUTTON_DOWN) ? 1 : 0) - (held(BUTTON_UP) ? 1 : 0); }
inline int slide(int everyMs) { return KC_TABLE->slide(kc_u16(everyMs)); }

inline uint32_t millis() { return KC_TABLE->millis(); }
inline uint32_t frames() { return KC_TABLE->frames(); }
inline bool every(int ms) {
  uint32_t n = ms > LOOP_MS ? (uint32_t)ms / LOOP_MS : 1;
  return frames() % n == 0;
}
inline void delay(int ms) { KC_TABLE->delay(kc_u16(ms)); }
inline int random(int max) { return (int)KC_TABLE->random(0, max); }
inline int random(int min, int max) { return (int)KC_TABLE->random(min, max); }

inline void tone(int hz, int ms) { KC_TABLE->tone(kc_u16(hz), kc_u16(ms)); }
inline void sweep(int fromHz, int toHz, int ms) { KC_TABLE->sweep(kc_u16(fromHz), kc_u16(toHz), kc_u16(ms)); }
inline void noise(int hz, int ms) { KC_TABLE->noise(kc_u16(hz), kc_u16(ms)); }
inline void play(const char* melody) { KC_TABLE->play(melody); }
inline bool playing() { return KC_TABLE->playing(); }
inline void stopSound() { KC_TABLE->stopSound(); }
inline void noteOn(int hz) { KC_TABLE->noteOn(kc_u16(hz)); }
inline void noteOff() { KC_TABLE->noteOff(); }

inline void saveBytes(const void* data, int length) { KC_TABLE->saveBytes(data, (uint8_t)(length < 0 ? 0 : length > 100 ? 100 : length)); }
inline bool loadBytes(void* data, int length) { return KC_TABLE->loadBytes(data, (uint8_t)(length < 0 ? 0 : length > 100 ? 100 : length)); }
inline void forget() { KC_TABLE->forget(); }

inline int player() { return KC_TABLE->player(); }
inline void send(int32_t n) { KC_TABLE->send(n); }
inline int32_t received() { return KC_TABLE->received(); }

inline bool clockIsSet() { return KC_TABLE->clockIsSet(); }
inline int hour() { return KC_TABLE->hour(); }
inline int minute() { return KC_TABLE->minute(); }
inline int second() { return KC_TABLE->second(); }

/* What the compiler calls by itself (a struct copied, an array cleared): the system's own, which
   are quick. Weak, so a second file of the same game doesn't define them twice. */
extern "C" __attribute__((weak)) void* memcpy(void* to, const void* from, size_t n) { return KC_TABLE->memcpy(to, from, n); }
extern "C" __attribute__((weak)) void* memset(void* to, int byte, size_t n) { return KC_TABLE->memset(to, byte, n); }
extern "C" __attribute__((weak)) void* memmove(void* to, const void* from, size_t n) { return KC_TABLE->memmove(to, from, n); }
#define KC_GAME_SECTION __attribute__((section(".kc_game"), used))
#else
#define KC_GAME_SECTION
#endif  // KC_STANDIN

/* The checks GAME(), ICON() and the tunes make as the file is compiled, so a mistake shows up
   as a message there, not as a game that misbehaves. Loops, not recursion: the compiler works
   out a recursive check one call deep per letter, and in a browser's worker (Safari's) that ran
   out of stack on an icon or three tunes. */
constexpr bool kc_name_ok(const char* s) {
  int n = 0;
  for (; *s; s++, n++)
    if (!((*s >= 'A' && *s <= 'Z') || (*s >= '0' && *s <= '9') || *s == ' ')) return false;
  return n >= 1 && n <= 16;
}
constexpr bool kc_picture_ok(const char* s) {
  for (; *s; s++)
    if (!(*s == '.' || *s == ' ' || *s == '#' || (*s >= '0' && *s <= '4'))) return false;
  return true;
}
/* One melody as play() reads it: notes A..G (with # or b, an octave 4..8), R, a length after
   ':', T and a speed; separated by spaces. */
constexpr bool kc_melody_ok(const char* s) {
  while (*s) {
    if (*s == ' ') { s++; continue; }
    if (*s == 'T') {                                   // T and a speed: 1..9 first
      if (!(s[1] >= '1' && s[1] <= '9')) return false;
      for (s++; *s >= '0' && *s <= '9'; s++) {}
    } else if (*s == 'R' || (*s >= 'A' && *s <= 'G')) {
      s++;
      if (*s == '#' || *s == 'b') s++;
      if (*s >= '4' && *s <= '8') s++;                 // one octave digit, 4..8
      else if (*s >= '0' && *s <= '9') return false;
      if (*s == ':') {                                 // a length: 1..9 first
        if (!(s[1] >= '1' && s[1] <= '9')) return false;
        for (s++; *s >= '0' && *s <= '9'; s++) {}
      }
    } else {
      return false;
    }
    if (*s != ' ' && *s != 0) return false;            // each part ends at a space or the end
  }
  return true;
}

#define KC_ICON_AS(picture)                                                                       \
  static_assert(sizeof(picture) == 11 * 12 + 1, "ICON: 11 rows of 12 characters");                \
  static_assert(kc_picture_ok(picture), "ICON: only . # and 0 to 4, as drawImage() reads them"); \
  extern "C" const char kc_icon[] = picture
#define KC_TUNE_AS(sym, melody)                                                                \
  static_assert(kc_melody_ok(melody), #sym ": not a melody as play() reads it (\"C6 E G:2\")"); \
  extern "C" const char sym[] = melody

extern "C" const char kc_icon[] __attribute__((weak));
extern "C" const char kc_intro[] __attribute__((weak));
extern "C" const char kc_win[] __attribute__((weak));
extern "C" const char kc_lose[] __attribute__((weak));
/* Where the linker put things (studio/api/kc_game.ld.in). */
extern "C" const char kc_ld_base[], kc_ld_end[];
extern "C" const uint32_t kc_ld_data_load[];
extern "C" uint32_t kc_ld_data_start[], kc_ld_data_end[], kc_ld_bss_end[];
extern "C" void (*const kc_ld_init_start[])(void);
extern "C" void (*const kc_ld_init_end[])(void);

#define KC_GAME_AS(kind, title)                                                                       \
  static_assert(kc_name_ok(title), "the name: 1 to 16 capitals, digits and spaces");                  \
  uint16_t score;                                                                                     \
  extern "C" KC_GAME_SECTION const KcGame kc_game = {                                                 \
      KC_GAME_MAGIC, KC_API_VERSION, kind, 1, kc_ld_base, kc_ld_end, title, kc_icon, kc_intro, kc_win, \
      kc_lose, &score, setup, loop, leave, kc_ld_data_load, kc_ld_data_start, kc_ld_data_end,        \
      kc_ld_bss_end, kc_ld_init_start, kc_ld_init_end}

#endif
