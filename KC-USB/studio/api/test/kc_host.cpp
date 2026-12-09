/*
 * studio/api/test/kc_host.cpp: a stand-in for the KC's system, on the computer, to run an example
 * for a while with random presses (check.sh, under the address and undefined-behaviour
 * sanitizers). Not the KC: no picture is shown, no sound made. What it checks, beyond the
 * sanitizers: every light is OFF..FULL, every picture's characters are ones drawImage() reads,
 * the icon is 11 x 12, the name is as GAME() says, every melody parses, nothing saved is over
 * 100 bytes, and the round ends or carries on as it should. A failure prints and exits 1.
 */
#include <kc.h>

#include <stdio.h>
#include <string.h>

extern "C" const KcGame kc_game;

/* On the KC (ELF) a tune, an icon or leave() a game doesn't have is a weak symbol left undefined,
   so its address is NULL. The Mac's linker (Mach-O) wants them defined: these empty ones stand in,
   and the game's own, linked first, win. Empty counts as none below. */
/* Where the linker puts things on the KC (studio/api/kc_game.ld.in): nothing here uses them. */
extern "C" const char kc_ld_base[1] = {0}, kc_ld_end[1] = {0};
extern "C" const uint32_t kc_ld_data_load[1] = {0};
extern "C" uint32_t kc_ld_data_start[1] = {0}, kc_ld_data_end[1] = {0}, kc_ld_bss_end[1] = {0};
extern "C" void (*const kc_ld_init_start[1])(void) = {nullptr};
extern "C" void (*const kc_ld_init_end[1])(void) = {nullptr};

extern "C" __attribute__((weak)) const char kc_icon[] = "";
extern "C" __attribute__((weak)) const char kc_intro[] = "";
extern "C" __attribute__((weak)) const char kc_win[] = "";
extern "C" __attribute__((weak)) const char kc_lose[] = "";
__attribute__((weak)) void leave() {}

static int fb[12][12];
static uint32_t frame = 0;
static uint8_t heldNow = 0, heldBefore = 0, pressedNow = 0, releasedNow = 0, repeatNow = 0;
static int downFrames[6];
static int ended = 0;  // 1 win, 2 lose
static uint8_t saved[100];
static int savedLen = -1;
static int32_t sent = 0;
static uint32_t seed = 1;

static void fail(const char* what, const char* detail = "") {
  printf("FAIL %s: %s %s (loop %u)\n", kc_game.name, what, detail, (unsigned)frame);
  exit(1);
}
static int rnd(int n) {
  seed = seed * 1103515245u + 12345u;
  return (int)((seed >> 16) % (uint32_t)n);
}
static void light(int v) {
  if (v < OFF || v > FULL) fail("a light outside OFF..FULL");
}

/* A melody as kc.h describes it; returns its length in ms. */
static int melody(const char* m) {
  if (!m) return 0;
  int bpm = 240, octave = 6, ms = 0;
  const char* p = m;
  while (*p) {
    while (*p == ' ') p++;
    if (!*p) break;
    if (*p == 'T') {
      p++;
      if (*p < '0' || *p > '9') fail("melody: T without a number", m);
      bpm = (int)strtol(p, (char**)&p, 10);
      if (bpm < 30 || bpm > 1200) fail("melody: a speed out of range", m);
    } else {
      if (*p == 'R') {
        p++;
      } else if (*p >= 'A' && *p <= 'G') {
        p++;
        if (*p == '#' || *p == 'b') p++;
        if (*p >= '0' && *p <= '9') octave = *p++ - '0';
        if (octave < 4 || octave > 8) fail("melody: an octave outside 4..8", m);
      } else {
        fail("melody: not a note, a rest or a speed", m);
      }
      int beats = 1;
      if (*p == ':') {
        p++;
        if (*p < '1' || *p > '9') fail("melody: ':' without a number", m);
        beats = (int)strtol(p, (char**)&p, 10);
      }
      ms += beats * 60000 / bpm;
    }
    if (*p && *p != ' ') fail("melody: something stuck to a note", m);
  }
  return ms;
}

static void picture(const char* p, int width) {
  if (width <= 0 || strlen(p) % (size_t)width) fail("a picture whose length isn't rows of `width`", p);
  for (const char* c = p; *c; c++)
    if (!strchr(". 01234#", *c)) fail("a picture with a character drawImage() doesn't read", p);
}

/* ---- the KC API ---- */
void clear() { memset(fb, 0, sizeof fb); }
void fillScreen(int v) {
  light(v);
  for (auto& col : fb)
    for (int& px : col) px = v;
}
void drawPixel(int x, int y, int v) {
  light(v);
  if (x >= 0 && x < 12 && y >= 0 && y < 12) fb[x][y] = v;
}
int getPixel(int x, int y) { return (x >= 0 && x < 12 && y >= 0 && y < 12) ? fb[x][y] : OFF; }
void drawLine(int x0, int y0, int x1, int y1, int v) {
  int dx = abs(x1 - x0), dy = -abs(y1 - y0), sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, e = dx + dy;
  for (int n = 0; n < 1000; n++) {
    drawPixel(x0, y0, v);
    if (x0 == x1 && y0 == y1) return;
    int e2 = 2 * e;
    if (e2 >= dy) { e += dy; x0 += sx; }
    if (e2 <= dx) { e += dx; y0 += sy; }
  }
  fail("a line that never ends");
}
void drawRect(int x, int y, int w, int h, int v) {
  if (w <= 0 || h <= 0) return;
  drawLine(x, y, x + w - 1, y, v);
  drawLine(x, y + h - 1, x + w - 1, y + h - 1, v);
  drawLine(x, y, x, y + h - 1, v);
  drawLine(x + w - 1, y, x + w - 1, y + h - 1, v);
}
void fillRect(int x, int y, int w, int h, int v) {
  for (int i = 0; i < w; i++)
    for (int j = 0; j < h; j++) drawPixel(x + i, y + j, v);
}
void drawCircle(int x, int y, int r, int v) {
  for (int i = -r; i <= r; i++)
    for (int j = -r; j <= r; j++)
      if (abs(i * i + j * j - r * r) <= r) drawPixel(x + i, y + j, v);
}
void fillCircle(int x, int y, int r, int v) {
  for (int i = -r; i <= r; i++)
    for (int j = -r; j <= r; j++)
      if (i * i + j * j <= r * r) drawPixel(x + i, y + j, v);
}
static void image(int x, int y, int width, const char* p, int v) {
  picture(p, width);
  for (int i = 0; p[i]; i++) {
    char c = p[i];
    if (c == '.' || c == ' ') continue;
    int lv = v >= 0 ? (c == '0' ? OFF : v) : (c == '#' ? FULL : c - '0');
    drawPixel(x + i % width, y + i / width, lv);
  }
}
void drawImage(int x, int y, int width, const char* p) { image(x, y, width, p, -1); }
void drawImage(int x, int y, int width, const char* p, int v) {
  light(v);
  image(x, y, width, p, v);
}
void drawChar(int x, char c, int v) {
  light(v);
  if (c < 0x20 || c > 0x7E) fail("drawChar: a character the font hasn't");
  fillRect(x, 2, 3, 7, v);
}
int drawText(int x, const char* t, int v) {
  for (; *t; t++) {
    drawChar(x, *t, v);
    x += 4;
  }
  return x;
}
void drawNumber(int xRight, int y, int n, int v) {
  light(v);
  if (n < 0 || n > 65535) fail("drawNumber: a number outside 0..65535");
  do {
    fillRect(xRight - 2, y, 3, 5, v);
    xRight -= 4;
    n /= 10;
  } while (n);
}
void scroll(const char* t) {
  if (!t) fail("scroll: no text");
  frame += (uint32_t)strlen(t) * 6;  // about 6 columns a character, a column a loop's worth
}
void scrollNumber(int n) {
  if (n < 0 || n > 65535) fail("scrollNumber: a number outside 0..65535");
  frame += 30;
}
void invertScreen() {
  for (auto& col : fb)
    for (int& px : col)
      if (px) px = FULL + 1 - px;
}
void shiftScreen(int dx, int dy) {
  int old[12][12];
  memcpy(old, fb, sizeof fb);
  clear();
  for (int x = 0; x < 12; x++)
    for (int y = 0; y < 12; y++)
      if (x - dx >= 0 && x - dx < 12 && y - dy >= 0 && y - dy < 12) fb[x][y] = old[x - dx][y - dy];
}

static void checkButtons(int b) {
  if (b <= 0 || b > BUTTON_ANY) fail("a button mask with no button or more than the six");
}
bool pressed(int b) { checkButtons(b); return pressedNow & b; }
bool released(int b) { checkButtons(b); return releasedNow & b; }
bool held(int b) { checkButtons(b); return heldNow & b; }
bool repeated(int b) { checkButtons(b); return repeatNow & b; }
int heldTime(int b) {
  checkButtons(b);
  for (int i = 0; i < 6; i++)
    if (b == (1 << i)) return downFrames[i] * LOOP_MS;
  fail("heldTime: give it one button");
  return 0;
}
int dx() { return ((heldNow & BUTTON_RIGHT) ? 1 : 0) - ((heldNow & BUTTON_LEFT) ? 1 : 0); }
int dy() { return ((heldNow & BUTTON_DOWN) ? 1 : 0) - ((heldNow & BUTTON_UP) ? 1 : 0); }
int slide(int everyMs) {
  if (everyMs < LOOP_MS) fail("slide: faster than a loop");
  if (pressedNow & BUTTON_LEFT) return -1;
  if (pressedNow & BUTTON_RIGHT) return 1;
  return frame % (uint32_t)(everyMs / LOOP_MS) == 0 ? dx() : 0;
}

uint32_t millis() { return frame * LOOP_MS; }
uint32_t frames() { return frame; }
bool every(int ms) {
  if (ms <= 0) fail("every: not a time");
  int n = ms / LOOP_MS;
  return frame % (uint32_t)(n > 0 ? n : 1) == 0;
}
void delay(int ms) {
  if (ms < 0 || ms > 2000) fail("delay: outside 0..2000 ms");
  frame += (uint32_t)(ms / LOOP_MS);
}
int random(int max) {
  if (max <= 0) fail("random(max): max must be 1 or more");
  return rnd(max);
}
int random(int min, int max) {
  if (max <= min) fail("random(min, max): max must be over min");
  return min + rnd(max - min);
}

static uint32_t soundUntil = 0;
static void sounds(int ms) { soundUntil = frame + (uint32_t)(ms / LOOP_MS) + 1; }
static void hz(int h) {
  if (h < 100 || h > 10000) fail("a sound outside 100..10000 Hz");
}
void tone(int h, int ms) {
  hz(h);
  if (ms <= 0 || ms > 2000) fail("tone: outside 1..2000 ms");
  sounds(ms);
}
void sweep(int a, int b, int ms) {
  hz(a);
  hz(b);
  if (ms <= 0 || ms > 2000) fail("sweep: outside 1..2000 ms");
  sounds(ms);
}
void noise(int h, int ms) { tone(h, ms); }
void play(const char* m) { sounds(melody(m)); }
bool playing() { return frame < soundUntil; }
void stopSound() { soundUntil = 0; }
void noteOn(int h) { hz(h); }
void noteOff() {}

void saveBytes(const void* d, int n) {
  if (n < 0 || n > 100) fail("save: over 100 bytes");
  memcpy(saved, d, (size_t)n);
  savedLen = n;
}
bool loadBytes(void* d, int n) {
  if (savedLen < 0) return false;
  if (savedLen != n) fail("load: not the size that was saved");
  memcpy(d, saved, (size_t)n);
  return true;
}
void forget() { savedLen = -1; }
int record() { return 42; }
void win() { ended = 1; }
void lose() { ended = 2; }
void keepAwake(bool) {}

int player() { return 1; }
void send(int32_t n) { sent = n; }
int32_t received() { return frame > 200 ? sent ^ 1 : 0; }  // some other number, after a while

bool clockIsSet() { return frame > 100; }
int hour() { return (int)(frame / 7) % 24; }
int minute() { return (int)(frame / 3) % 60; }
int second() { return (int)frame % 60; }

/* ---- the run ---- */
int main(int argc, char** argv) {
  int loops = argc > 1 ? atoi(argv[1]) : 1500;
  uint32_t firstSeed = argc > 2 ? (uint32_t)atoi(argv[2]) : 1;
  seed = firstSeed;
  if (kc_game.magic != KC_GAME_MAGIC || kc_game.api != KC_API_VERSION) fail("GAME() missing");
  size_t n = strlen(kc_game.name);
  if (n == 0 || n > 16) fail("the name: 1 to 16 characters");
  for (const char* c = kc_game.name; *c; c++)
    if (!((*c >= 'A' && *c <= 'Z') || (*c >= '0' && *c <= '9') || *c == ' ')) fail("the name: capitals, digits, spaces");
  if (kc_game.icon && *kc_game.icon) {
    picture(kc_game.icon, 12);
    if (strlen(kc_game.icon) != 11 * 12) fail("ICON: 11 rows of 12");
  }
  melody(kc_game.intro);
  melody(kc_game.win);
  melody(kc_game.lose);

  /* One round, as the KC plays it: a fresh start (this process), setup(), then loop() until the
     round ends or `loops` have run. */
  clear();
  kc_game.setup();
  int i = 0;
  for (; i < loops && !ended; i++) {
    frame++;
    heldBefore = heldNow;
    if (rnd(4) == 0) heldNow = (uint8_t)rnd(64);
    if ((heldNow & (BUTTON_A | BUTTON_B)) == (BUTTON_A | BUTTON_B)) heldNow &= (uint8_t)~BUTTON_B;  // never the exit
    pressedNow = heldNow & ~heldBefore;
    releasedNow = heldBefore & ~heldNow;
    repeatNow = pressedNow;
    for (int b = 0; b < 6; b++) {
      downFrames[b] = (heldNow & (1 << b)) ? downFrames[b] + 1 : 0;
      if (downFrames[b] > 15 && downFrames[b] % 6 == 0) repeatNow |= (uint8_t)(1 << b);
    }
    kc_game.loop();
  }
  if (ended && kc_game.kind == KC_KIND_TOOL) fail("a TOOL called win() or lose()");
  if (kc_game.leave) kc_game.leave();
  printf("ok   %-14s seed %u: %s after %d loops, score %u\n", kc_game.name, (unsigned)firstSeed,
         ended == 1 ? "won" : ended == 2 ? "lost" : "still on", i, (unsigned)score);
  return 0;
}
