// Level dump: every game's pictures as digits (the level of each pixel, '.' = off), to audit what is drawn
// at which level: random play, the frames with the most levels and lit pixels from five stretches of it,
// and how many pixels sit at each level on average. Not a test: it prints pictures.
// The light is in LEVEL_UNITS (board.h); "mA" is the scan's estimate of the matrix's average current
// (display::estimateMa10, no cap since 2026-11-15), its average over the frames and the most.
// With -p the digits are physical levels (1 = the dimmest light in LEVEL_UNITS): names that share a light
// print the same digit.
// Build and run: tools/level_dump.sh [-p] [GAME ...]
#include "tests.h"
#include <vector>
#include <string>
#include <algorithm>
struct Shot { uint8_t fb[144]; int score; };
static int interest(const uint8_t* fb) {
  int seen = 0, lit = 0;
  for (int i = 0; i < 144; i++) if (fb[i]) { seen |= 1 << fb[i]; lit++; }
  return __builtin_popcount(seen) * 40 + std::min(lit, 80);
}
int main(int argc, char** argv) {
  static const uint16_t UNITS[8] = LEVEL_UNITS;
  bool phys = argc > 1 && !strcmp(argv[1], "-p");
  if (phys) { argv++; argc--; }
  uint8_t digit[8] = {0};  // the level each name prints as
  for (int l = 1; l <= 7; l++) {
    digit[l] = (uint8_t)l;
    if (!phys) continue;
    digit[l] = 1;
    for (int m = 1; m <= 7; m++) {
      bool below = UNITS[m] < UNITS[l], first = true;
      for (int k = 1; k < m; k++) first = first && UNITS[k] != UNITS[m];  // count each light once
      if (below && first) digit[l]++;
    }
  }
  printf("units");
  for (int l = 1; l <= 7; l++) printf(" %d", UNITS[l]);
  printf("%s\n", phys ? "; digits are physical levels" : "");
  for (int g = 0; g < engine::numGames(); g++) {
    const GameDef& G = engine::game(g);
    bool want = argc < 2;
    for (int a = 1; a < argc; a++) want = want || !strcmp(argv[a], G.name);
    if (!want) continue;
    start(G, g + 11);
    srand(g + 3);
    const int PARTS = 5, STEPS = 1500;
    std::vector<Shot> best(PARTS, Shot{{0}, -1});
    double hist[8] = {0}; int nf = 0; double units = 0, most = 0, ma = 0, maMost = 0;
    for (int k = 0; k < STEPS; k++) {
      thumb = (uint8_t)(1 << (rand() % 6));
      if (rand() % 4 == 0) thumb |= (uint8_t)(1 << (rand() % 6));
      if (rand() % 3 == 0) thumb = 0;
      if ((thumb & EXIT_BUTTONS) == EXIT_BUTTONS) thumb = BTN_A;
      if (run(G, 60) != GAME_ON) { start(G, g + 11 + k); continue; }
      int sc = interest(display::fb), part = k * PARTS / STEPS;
      if (sc > best[part].score) { memcpy(best[part].fb, display::fb, 144); best[part].score = sc; }
      nf++;
      double u = 0;
      for (int i = 0; i < 144; i++) { hist[display::fb[i] & 7]++; u += UNITS[display::fb[i] & 7]; }
      units += u; most = std::max(most, u);
      display::flush();
      double m = display::estimateMa10() / 10.0;
      ma += m; maMost = std::max(maMost, m);
    }
    printf("== %s   pixels per level, average:", G.name);
    for (int l = 1; l <= 7; l++) printf("  L%d %.1f", l, hist[l] / nf);
    printf("   light %.0f units, most %.0f; %.1f mA, most %.1f\n", units / nf, most, ma / std::max(nf, 1), maMost);
    for (int y = 0; y < 12; y++) {
      for (int p = 0; p < PARTS; p++) {
        for (int x = 0; x < 12; x++) { uint8_t v = best[p].fb[x * 12 + y] & 7; putchar(v ? '0' + digit[v] : '.'); }
        printf("   ");
      }
      putchar('\n');
    }
  }
  return 0;
}
