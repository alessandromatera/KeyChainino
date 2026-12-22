/*
 * LIFE — Conway's Life on a 12x12 torus, as an editor and a lava lamp.
 *
 * Paused (the start): the D-pad moves a blinking cursor (it steps, then
 * repeats while held), A toggles the cell under it (hold A for a moment to
 * clear the board, hold on for a random one), B runs. Running: B pauses,
 * Up / Down change the speed (a bar on the bottom row shows it for a
 * moment), A injects a random glider. If the colony dies out it pauses by itself.
 *
 * Levels: a cell that was just born BR_MAX, the next generation BR_HIGH,
 * settled cells BR_MID (newborns stand out; a still colony stays easy on
 * the battery). The cursor blinks: a dead cell lights up BR_MAX, a living
 * one goes dark.
 *
 * Births while running play a soft blip, at most one every 250 ms.
 */
#include "games.h"
#include "gfx.h"
#include "input.h"
#include "sound.h"

namespace life {

#define BLINK_MS 280
#define BAR_MS 900         // how long the speed bar shows
#define CLEAR_HOLD_MS 800  // A held this long (paused) clears the board
#define FILL_HOLD_MS 1600  // held on this long: random cells, one in three
#define BLIP_GAP_MS 250
#define SPEEDS 6

/* ---- sound ---- */
const uint8_t TUNE_INTRO[] PROGMEM = {
    TEMPO(70), NT(E6, 2), NT(G6, 2), NT(B6, 2), NT(E7, 3), RS(1), NT(D7, 2), NT(B6, 2),
    NT(G6, 2), NT(A6, 2), NT(B6, 6), TUNE_END};

static const Sfx FX_TOGGLE_ON[] PROGMEM = {{2400, 2400, 14, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_TOGGLE_OFF[] PROGMEM = {{1700, 1700, 14, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_MOVE[] PROGMEM = {{3000, 3000, 4, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_RUN[] PROGMEM = {{1500, 2800, 60, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_PAUSE[] PROGMEM = {{2800, 1500, 60, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_GLIDER[] PROGMEM = {{1800, 3000, 40, SFX_TONE}, {3000, 3000, 20, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_CLEAR[] PROGMEM = {{3600, 800, 190, SFX_TONE}, {0, 0, 0, 0}};
static const Sfx FX_SPEED[] PROGMEM = {{2200, 2200, 10, SFX_TONE}, {0, 0, 0, 0}};

/* ms per generation, slowest to fastest */
static const uint16_t PERIOD_MS[SPEEDS] PROGMEM = {700, 420, 250, 150, 90, 50};
#define DEFAULT_SPEED 3

/* a glider: bit x of row y of its 3x3 */
static const uint8_t GLIDER[3] PROGMEM = {0x02, 0x04, 0x07};


/* Its RAM, in the game pool shared by all the games (engine.h, "The game pool"):
   zeroed when another card was played since, kept when this one is played again. */
struct Pool {
  Sfx fxBlip[2];
  uint16_t grid[MATRIX_H];  // bit x of row y: alive
  uint8_t age[MATRIX_H][MATRIX_W];  // generations alive, saturating at 2
  uint8_t speed;
  bool running;
  int8_t cx, cy;
  uint16_t genAcc, barMs, blinkAcc, blipAcc, clearAcc;
};
GAME_POOL(Pool);

static bool alive(int8_t x, int8_t y) { return (P.grid[(uint8_t)y] >> x) & 1; }

static void setCell(int8_t x, int8_t y, bool on) {
  if (on) P.grid[(uint8_t)y] |= (uint16_t)(1u << x);
  else P.grid[(uint8_t)y] &= (uint16_t)~(1u << x);
  P.age[(uint8_t)y][(uint8_t)x] = 0;
}

static void clearBoard() {
  for (uint8_t y = 0; y < MATRIX_H; y++) {
    P.grid[y] = 0;
    for (uint8_t x = 0; x < MATRIX_W; x++) P.age[y][x] = 0;
  }
}

static void fillRandom() {
  for (uint8_t y = 0; y < MATRIX_H; y++) {
    for (uint8_t x = 0; x < MATRIX_W; x++) {
      if (random(3)) continue;
      P.grid[y] |= (uint16_t)(1u << x);
      P.age[y][x] = 2;
    }
  }
}

static void addGlider() {
  int8_t ox = (int8_t)random(MATRIX_W), oy = (int8_t)random(MATRIX_H);
  uint8_t flipX = (uint8_t)random(2), flipY = (uint8_t)random(2);
  for (uint8_t r = 0; r < 3; r++) {
    uint8_t row = pgm_read_byte(&GLIDER[flipY ? 2 - r : r]);
    for (uint8_t c = 0; c < 3; c++) {
      if (row & (1 << (flipX ? 2 - c : c))) {
        setCell((int8_t)((ox + c) % MATRIX_W), (int8_t)((oy + r) % MATRIX_H), true);
      }
    }
  }
}

/* A row turned on the torus: bit x of the result is the cell at x - 1 (west) or at x + 1 (east). */
#define ROW_MASK ((1u << MATRIX_W) - 1)
static inline uint16_t fromWest(uint16_t r) { return (uint16_t)(((r << 1) | (r >> (MATRIX_W - 1))) & ROW_MASK); }
static inline uint16_t fromEast(uint16_t r) { return (uint16_t)(((r >> 1) | (r << (MATRIX_W - 1))) & ROW_MASK); }

/* One generation on the torus; returns the number of births. Each row's neighbours are the rows above
   and below it and the three turned a cell each way, once a row: no division per cell (two % a
   neighbour took a generation up to 19 ms on the chip, over the 20 ms frame: Q18 step 7). */
static uint8_t generation() {
  uint16_t next[MATRIX_H];
  uint8_t births = 0;
  for (uint8_t y = 0; y < MATRIX_H; y++) {
    const uint16_t up = P.grid[y ? y - 1 : MATRIX_H - 1], row = P.grid[y], down = P.grid[y + 1 < MATRIX_H ? y + 1 : 0];
    const uint16_t nb[8] = {fromWest(up), up, fromEast(up), fromWest(row), fromEast(row), fromWest(down), down, fromEast(down)};
    uint16_t m = 0;
    for (uint8_t x = 0; x < MATRIX_W; x++) {
      uint8_t n = 0;
      for (uint8_t k = 0; k < 8; k++) n = (uint8_t)(n + ((nb[k] >> x) & 1));
      bool was = (row >> x) & 1;
      if (n == 3 || (was && n == 2)) {
        m |= (uint16_t)(1u << x);
        if (was) {
          if (P.age[y][x] < 2) P.age[y][x]++;
        } else {
          P.age[y][x] = 0;
          births++;
        }
      }
    }
    next[y] = m;
  }
  for (uint8_t y = 0; y < MATRIX_H; y++) P.grid[y] = next[y];
  return births;
}

static bool population() {
  for (uint8_t y = 0; y < MATRIX_H; y++) if (P.grid[y]) return true;
  return false;
}

void reset() {
  clearBoard();
  P.running = false;
  P.cx = 5;
  P.cy = 5;
  P.speed = DEFAULT_SPEED;
  P.genAcc = P.barMs = P.blinkAcc = P.clearAcc = 0;
  P.blipAcc = BLIP_GAP_MS;
  /* a glider to start with, up in the corner */
  setCell(1, 0, true);
  setCell(2, 1, true);
  setCell(0, 2, true);
  setCell(1, 2, true);
  setCell(2, 2, true);
  for (uint8_t y = 0; y < 3; y++) for (uint8_t x = 0; x < 3; x++) P.age[y][x] = 2;
}

static void draw() {
  gfx::clear();
  for (uint8_t y = 0; y < MATRIX_H; y++) {
    for (uint8_t x = 0; x < MATRIX_W; x++) {
      if (!((P.grid[y] >> x) & 1)) continue;
      uint8_t a = P.age[y][x];
      gfx::px((int8_t)x, (int8_t)y, a == 0 ? BR_MAX : a == 1 ? BR_HIGH : BR_MID);
    }
  }
  if (!P.running) {
    bool on = (P.blinkAcc / BLINK_MS) & 1;
    if (on) gfx::px(P.cx, P.cy, alive(P.cx, P.cy) ? BR_OFF : BR_MAX);
  }
  if (P.barMs) gfx::hline(0, (int8_t)(P.speed * 2 + 1), 11, BR_BRIGHT);
}

static void blip(uint8_t births) {
  if (!births || P.blipAcc < BLIP_GAP_MS || sound::busy()) return;
  P.blipAcc = 0;
  uint16_t hz = (uint16_t)(1800 + 120 * (births > 8 ? 8 : births));
  P.fxBlip[0] = {hz, hz, 8, SFX_TONE};
  P.fxBlip[1] = {0, 0, 0, 0};
  sound::sfx(P.fxBlip);
}

uint8_t frame() {
  P.blinkAcc += FRAME_MS;
  if (P.blipAcc < 60000) P.blipAcc += FRAME_MS;
  if (P.barMs) P.barMs = P.barMs > FRAME_MS ? P.barMs - FRAME_MS : 0;

  if (input::pressed(BTN_B)) {
    P.running = !P.running;
    P.genAcc = 0;
    P.clearAcc = 0;
    P.blinkAcc = 0;
    sound::sfx(P.running ? FX_RUN : FX_PAUSE);
  } else if (P.running) {
    if (input::pressed(BTN_UP) && P.speed < SPEEDS - 1) {
      P.speed++;
      P.barMs = BAR_MS;
      sound::sfx(FX_SPEED);
    }
    if (input::pressed(BTN_DOWN) && P.speed > 0) {
      P.speed--;
      P.barMs = BAR_MS;
      sound::sfx(FX_SPEED);
    }
    if (input::pressed(BTN_A)) {
      addGlider();
      sound::sfx(FX_GLIDER);
    }
  } else {
    int8_t mx = 0, my = 0;
    if (input::repeated(BTN_LEFT)) mx = -1;
    if (input::repeated(BTN_RIGHT)) mx = 1;
    if (input::repeated(BTN_UP)) my = -1;
    if (input::repeated(BTN_DOWN)) my = 1;
    if (mx || my) {
      P.cx = (int8_t)((P.cx + mx + MATRIX_W) % MATRIX_W);
      P.cy = (int8_t)((P.cy + my + MATRIX_H) % MATRIX_H);
      P.blinkAcc = BLINK_MS;  // the cursor shows at once
      sound::sfx(FX_MOVE);
    }
    if (input::pressed(BTN_A)) {
      bool on = !alive(P.cx, P.cy);
      setCell(P.cx, P.cy, on);
      if (on) P.age[(uint8_t)P.cy][(uint8_t)P.cx] = 2;
      sound::sfx(on ? FX_TOGGLE_ON : FX_TOGGLE_OFF);
      P.clearAcc = 0;
    }
    if (input::held(BTN_A)) {
      if (P.clearAcc < 60000) P.clearAcc += FRAME_MS;
      if (P.clearAcc >= CLEAR_HOLD_MS && P.clearAcc < CLEAR_HOLD_MS + FRAME_MS) {
        clearBoard();
        sound::sfx(FX_CLEAR);
      } else if (P.clearAcc >= FILL_HOLD_MS && P.clearAcc < FILL_HOLD_MS + FRAME_MS) {
        fillRandom();
        sound::sfx(FX_GLIDER);
      }
    } else {
      P.clearAcc = 0;
    }
  }

  if (P.running) {
    P.genAcc += FRAME_MS;
    if (P.genAcc >= pgm_read_word(&PERIOD_MS[P.speed])) {
      P.genAcc = 0;
      uint8_t births = generation();
      blip(births);
      if (!population()) {  // the colony died out: back to editing
        P.running = false;
        P.blinkAcc = 0;
        sound::sfx(FX_CLEAR);
      }
    }
  }

  draw();
  return GAME_ON;
}

/* For the tests. */
bool testAlive(int8_t x, int8_t y) { return alive(x, y); }
int8_t testCursorX() { return P.cx; }
int8_t testCursorY() { return P.cy; }
bool testRunning() { return P.running; }
uint8_t testSpeed() { return P.speed; }

}  // namespace life

/* ------------------------------------------------------------------ *
 *  Menu entry                                                         *
 * ------------------------------------------------------------------ */

static const char NAME[] PROGMEM = "LIFE";
static const char LABEL[] PROGMEM = "SCORE ";
/* Life: a glider */
static const uint16_t ICON[12] PROGMEM = {
  0x000, 0x010, 0x020, 0x038, 0x000, 0x000,
  0x300, 0x300, 0x000, 0x00C, 0x00C, 0x000
};

extern const GameDef GAME_LIFE = {life::reset, life::frame, NAME, LABEL, ICON,
                                  life::TUNE_INTRO, NULL, NULL, GF_SCORELESS | GF_PATIENT | GF_TOOL};
