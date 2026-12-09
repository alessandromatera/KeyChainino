/*
 * test_game_blocks.cpp — BLOCKS: shifting and its auto-repeat, both
 * rotations (Up turns too), the soft drop, the ghost, the well's walls, clearing
 * rows (a small bot plays), speeding up, and topping out.
 */
#include "tests.h"

/* The same shapes as the game (bit row*4+col), to plan the bot's moves. */
static const uint16_t SHAPES[7][4] = {
    {0x00F0, 0x4444, 0x0F00, 0x2222}, {0x0066, 0x0066, 0x0066, 0x0066},
    {0x0072, 0x0262, 0x0270, 0x0232}, {0x0036, 0x0462, 0x0036, 0x0462},
    {0x0063, 0x0264, 0x0063, 0x0264}, {0x0071, 0x0226, 0x0470, 0x0322},
    {0x0074, 0x0622, 0x0170, 0x0223}};

static Box bPiece() { return box(BR_MAX, BR_MAX); }
static Box bGhost() { return box(BR_LOW, BR_LOW); }

static int bStack() {
  int n = 0;
  for (int y = 0; y < MATRIX_H; y++)
    for (int x = 0; x < MATRIX_W; x++) n += gfx::get((int8_t)x, (int8_t)y) == BR_MID;
  return n;
}

/* The piece's cells as a bit string (144 bits), to compare shapes. */
static void bCells(bool* c) {
  for (int y = 0; y < MATRIX_H; y++)
    for (int x = 0; x < MATRIX_W; x++) c[y * MATRIX_W + x] = gfx::get((int8_t)x, (int8_t)y) == BR_MAX;
}
static bool bSame(const bool* a, const bool* b) { return memcmp(a, b, MATRIX_W * MATRIX_H) == 0; }

/* run(g, 20) steps two frames (one at its start, one at its end): 19 ms
   is exactly one. A tap here is one frame down, one up. */
static uint8_t bFrame(const GameDef& g) { return run(g, 19); }
static uint8_t bTap(const GameDef& g, uint8_t btn) {
  thumb = btn;
  uint8_t r = bFrame(g);
  thumb = 0;
  uint8_t r2 = bFrame(g);
  return r != GAME_ON ? r : r2;
}

/* Down held until the piece has settled (the soft drop settles it at once on the stack): what Up
   did until 2026-11-22. */
static uint8_t bDrop(const GameDef& g) {
  int before = bStack();
  thumb = BTN_DOWN;
  uint8_t r = GAME_ON;
  for (int i = 0; i < 80 && r == GAME_ON; i++) {
    r = bFrame(g);
    if (bStack() != before || (bPiece().n == 4 && bPiece().y0 <= 1 && i > 2 && box(BR_MID, BR_MID).n != before)) break;
  }
  thumb = 0;
  uint8_t r2 = r == GAME_ON ? bFrame(g) : r;
  return r != GAME_ON ? r : r2;
}

KC_TEST(blocks_shift_and_autorepeat) {
  const GameDef& g = gameNamed("BLOCKS");
  start(g);
  run(g, 40);
  Box p0 = bPiece();
  CHECK(p0.n == 4, "the piece is 4 pixels (%d)", p0.n);
  bTap(g, BTN_LEFT);
  Box p1 = bPiece();
  CHECK(p1.x0 == p0.x0 - 1, "Left shifts one (%d -> %d)", p0.x0, p1.x0);
  bTap(g, BTN_RIGHT);
  bTap(g, BTN_RIGHT);
  Box p2 = bPiece();
  CHECK(p2.x0 == p0.x0 + 1, "Right shifts one (%d -> %d)", p0.x0, p2.x0);
  /* held: one step at once, then auto-repeat after 300 ms */
  start(g);
  thumb = BTN_LEFT;
  run(g, 100);
  Box h1 = bPiece();
  CHECK(h1.x0 == p0.x0 - 1 || (h1.x0 == p0.x0 && p0.x0 == 0), "held Left: one step first");
  run(g, 150);
  CHECK(bPiece().x0 == h1.x0, "...and no more before 300 ms");
  run(g, 400);
  CHECK(bPiece().x0 < h1.x0 || h1.x0 == 0, "...then it repeats (%d -> %d)", h1.x0, bPiece().x0);
  run(g, 300);
  thumb = 0;
  CHECK(bPiece().x0 == 0, "the left wall stops it (%d)", bPiece().x0);
  thumb = BTN_RIGHT;
  run(g, 100);
  run(g, 1500);
  thumb = 0;
  CHECK(bPiece().x1 == 11 && bPiece().n == 4, "the right wall stops it (%d)", bPiece().x1);
}

KC_TEST(blocks_rotate_both_ways) {
  const GameDef& g = gameNamed("BLOCKS");
  bool sawChange = false, sawDiffer = false;
  for (uint32_t seed = 1; seed <= 14; seed++) {
    bool c0[144], ca[144], cb[144], t[144];
    start(g, seed);
    run(g, 20);
    bCells(c0);
    bTap(g, BTN_A);
    bCells(ca);
    bTap(g, BTN_B);
    bCells(t);
    CHECK(bSame(t, c0), "seed %u: A then B undoes it", (unsigned)seed);
    bTap(g, BTN_B);
    bCells(cb);
    bTap(g, BTN_A);
    for (int i = 0; i < 4; i++) bTap(g, BTN_A);
    bCells(t);
    CHECK(bSame(t, c0), "seed %u: four A turns come home", (unsigned)seed);
    CHECK(bPiece().n == 4, "seed %u: 4 pixels after turning", (unsigned)seed);
    if (!bSame(ca, c0)) sawChange = true;
    if (!bSame(ca, cb)) sawDiffer = true;
  }
  CHECK(sawChange, "A turns the piece");
  CHECK(sawDiffer, "B turns it the other way from A");
}

KC_TEST(blocks_rotation_kicks_off_the_wall) {
  const GameDef& g = gameNamed("BLOCKS");
  for (uint32_t seed = 1; seed <= 10; seed++) {
    start(g, seed);
    thumb = BTN_LEFT;
    run(g, 20);
    run(g, 1700);
    thumb = 0;
    for (int i = 0; i < 6; i++) {
      bTap(g, i & 1 ? BTN_B : BTN_A);
      Box p = bPiece();
      CHECK(p.n == 4 && p.x0 >= 0, "seed %u: turning at the wall keeps all 4 pixels", (unsigned)seed);
    }
  }
}

KC_TEST(blocks_soft_drop) {
  const GameDef& g = gameNamed("BLOCKS");
  start(g);
  run(g, 20);
  int y0 = bPiece().y0;
  run(g, 400);
  int free_ = bPiece().y0 - y0;
  CHECK(free_ <= 1, "no press: falls slowly (%d rows in 400 ms)", free_);
  start(g);
  run(g, 20);
  y0 = bPiece().y0;
  thumb = BTN_DOWN;
  run(g, 400);
  thumb = 0;
  int soft = bPiece().y0 - y0;
  CHECK(soft >= 4, "Down: falls fast (%d rows in 400 ms)", soft);

  start(g);
  run(g, 20);
  CHECK(bStack() == 0, "empty well at first");
  bDrop(g);
  CHECK(bStack() == 4, "Down held: the piece is down and part of the stack (%d)", bStack());
  Box s = box(BR_MID, BR_MID);
  CHECK(s.y1 == 11, "...on the floor (y %d)", s.y1);
  Box np = bPiece();
  CHECK(np.n == 4 && np.y0 <= 1, "a new piece at the top (y %d)", np.y0);
}

KC_TEST(blocks_ghost_shows_the_landing) {
  const GameDef& g = gameNamed("BLOCKS");
  start(g);
  run(g, 40);
  Box gh = bGhost(), p = bPiece();
  CHECK(gh.n >= 3, "a ghost is drawn at BR_LOW (%d px)", gh.n);
  CHECK(gh.y1 == 11, "...on the floor (y %d)", gh.y1);
  CHECK(gh.x0 == p.x0 || gh.n < 4, "...under the piece (x %d vs %d)", gh.x0, p.x0);
  bTap(g, BTN_LEFT);
  CHECK(bGhost().x0 == gh.x0 - 1 || gh.n < 4, "it follows the piece sideways");
  bDrop(g);
  Box g2 = bGhost();
  CHECK(g2.n >= 3 && g2.y1 <= 11, "a ghost for the next piece too");
}

KC_TEST(blocks_top_out_loses) {
  const GameDef& g = gameNamed("BLOCKS");
  start(g, 4);
  run(g, 20);
  uint8_t r = GAME_ON;
  for (int i = 0; i < 60 && r == GAME_ON; i++) {
    r = bDrop(g);
    CHECK(bPiece().n == 4 || r != GAME_ON, "the piece stays whole");
  }
  CHECK(r == GAME_LOSE, "stacking in the middle tops out (result %u)", r);
}

/* A shape mask moved to the top-left corner of its 4x4 box. */
static uint16_t bNorm(uint16_t m) {
  while (!(m & 0x000F)) m >>= 4;
  while (!(m & 0x1111)) m >>= 1;
  return m;
}

/* A greedy bot: for the piece shown, pick the turn and column that clears
   rows / leaves the fewest holes and the lowest stack, then play it. */
static uint8_t bPlay(const GameDef& g, bool* dropped) {
  Box p = bPiece();
  *dropped = false;
  if (p.n != 4) return GAME_ON;
  bool st[12][12] = {};
  for (int y = 0; y < 12; y++)
    for (int x = 0; x < 12; x++) st[y][x] = gfx::get((int8_t)x, (int8_t)y) == BR_MID;
  /* identify the piece from its cells relative to their bounding box */
  uint16_t cells = 0;
  for (int y = p.y0; y <= p.y1; y++)
    for (int x = p.x0; x <= p.x1; x++)
      if (gfx::get((int8_t)x, (int8_t)y) == BR_MAX) cells |= 1 << ((y - p.y0) * 4 + (x - p.x0));
  int kind = -1;
  for (int k = 0; k < 7; k++)
    if (bNorm(SHAPES[k][0]) == cells) kind = k;
  if (kind < 0) return GAME_ON;
  long best = -1000000;
  int bestRot = 0, bestX = 4;
  for (int r = 0; r < 4; r++) {
    uint16_t m = SHAPES[kind][r];
    int minc = 4, maxc = 0;
    for (int i = 0; i < 16; i++)
      if (m & (1 << i)) {
        minc = i % 4 < minc ? i % 4 : minc;
        maxc = i % 4 > maxc ? i % 4 : maxc;
      }
    for (int bx = -minc; bx + maxc < 12; bx++) {
      int by = -2;
      for (;;) {  // drop
        bool hit = false;
        for (int i = 0; i < 16 && !hit; i++)
          if (m & (1 << i)) {
            int x = bx + (i & 3), y = by + 1 + (i >> 2);
            if (y >= 12 || (y >= 0 && st[y][x])) hit = true;
          }
        if (hit) break;
        by++;
      }
      bool t[12][12];
      memcpy(t, st, sizeof t);
      bool bad = false;
      int top = 12;
      for (int i = 0; i < 16; i++)
        if (m & (1 << i)) {
          int x = bx + (i & 3), y = by + (i >> 2);
          if (y < 0) bad = true;
          else {
            t[y][x] = true;
            top = y < top ? y : top;
          }
        }
      if (bad) continue;
      int full = 0, holes = 0, bump = 0, prevH = -1, agg = 0;
      for (int y = 0; y < 12; y++) {
        int n = 0;
        for (int x = 0; x < 12; x++) n += t[y][x];
        full += n == 12;
      }
      for (int x = 0; x < 12; x++) {
        int h = 0;
        bool seen = false;
        for (int y = 0; y < 12; y++) {
          if (t[y][x]) {
            if (!seen) h = 12 - y;
            seen = true;
          } else if (seen) holes++;
        }
        agg += h;
        if (prevH >= 0) bump += abs(h - prevH);
        prevH = h;
      }
      (void)top;
      long sc = full * 760 - agg * 51 - holes * 36 - bump * 18;
      if (sc > best) {
        best = sc;
        bestRot = r;
        bestX = bx + minc;  // wanted bounding-box left edge
      }
    }
  }
  for (int r = 0; r < bestRot; r++) bTap(g, BTN_A);
  for (int i = 0; i < 12; i++) {
    Box q = bPiece();
    if (q.n != 4 || q.x0 == bestX) break;
    bTap(g, q.x0 < bestX ? BTN_RIGHT : BTN_LEFT);
  }
  *dropped = true;
  uint8_t r = bDrop(g);
  return r != GAME_ON ? r : run(g, 360);  // the rows flash
}

KC_TEST(blocks_clearing_rows_scores_and_speeds_up) {
  const GameDef& g = gameNamed("BLOCKS");
  start(g, 3);
  run(g, 20);
  /* time between two falls of the first piece */
  int y = bPiece().y0, steps = 0;
  uint32_t t1 = 0, t2 = 0, t = 0;
  for (; t < 3000 && steps < 2; t += 20) {
    bFrame(g);
    if (bPiece().y0 != y) {
      y = bPiece().y0;
      steps++;
      (steps == 1 ? t1 : t2) = t;
    }
  }
  uint32_t period0 = t2 - t1;
  CHECK(period0 >= 500 && period0 <= 700, "level 1 falls every ~600 ms (%u)", (unsigned)period0);

  int stackBefore = 0;
  for (int i = 0; i < 400 && engine::score < 14; i++) {
    bool d;
    uint8_t r = bPlay(g, &d);
    if (!d || r != GAME_ON) {
      printf("    (bot stopped after %d pieces: result %u, score %u)\n", i, r, engine::score);
      break;
    }
    int sn = bStack();
    CHECK(sn % 4 == 0, "no piece overlaps the stack (%d px)", sn);
    stackBefore = sn;
  }
  (void)stackBefore;
  CHECK(engine::score >= 14, "clearing rows scores them (score %u)", engine::score);

  run(g, 100);
  y = bPiece().y0;
  steps = 0;
  t1 = t2 = 0;
  for (t = 0; t < 3000 && steps < 2; t += 20) {
    bFrame(g);
    if (bPiece().y0 != y) {
      y = bPiece().y0;
      steps++;
      (steps == 1 ? t1 : t2) = t;
    }
  }
  uint32_t period1 = t2 - t1;
  CHECK(steps == 2 && period1 < period0 - 50, "later levels fall faster (%u -> %u ms)", (unsigned)period0,
        (unsigned)period1);
}

/* Which of the seven the falling piece is (its shape in any turn), or -1. */
static int bWhich() {
  uint16_t m = 0;
  Box p = bPiece();
  if (p.n != 4 || p.w() > 4 || p.h() > 4) return -1;
  for (int y = p.y0; y <= p.y1; y++)
    for (int x = p.x0; x <= p.x1; x++)
      if (gfx::get((int8_t)x, (int8_t)y) == BR_MAX) m |= (uint16_t)1 << ((y - p.y0) * 4 + (x - p.x0));
  for (int k = 0; k < 7; k++)
    for (int r = 0; r < 4; r++)
      if (bNorm(SHAPES[k][r]) == m) return k;
  return -1;
}

/* The pieces come in shuffled sets of seven: each set has every piece once. */
KC_TEST(blocks_pieces_come_in_sets_of_seven) {
  const GameDef& g = gameNamed("BLOCKS");
  for (uint32_t seed = 1; seed <= 4; seed++) {
    start(g, seed);
    run(g, 40);
    int seen[7] = {0};
    for (int i = 0; i < 21; i++) {
      int k = bWhich();
      CHECK(k >= 0, "seed %u piece %d: a known shape", (unsigned)seed, i);
      if (k >= 0) seen[k]++;
      if (i % 7 == 6)
        for (int j = 0; j < 7; j++) CHECK(seen[j] == (i + 1) / 7, "seed %u: after %d pieces, piece %d came %d times", (unsigned)seed, i + 1, j, seen[j]);
      /* spread them out so the well never fills: each to its own column */
      int col = (i * 5) % 9;
      for (int t = 0; t < 6; t++) bTap(g, BTN_LEFT);
      for (int t = 0; t < col; t++) bTap(g, BTN_RIGHT);
      bDrop(g);
      run(g, 40);
      if (box(BR_MID, BR_MID, 0, 3).n) break;  // tall: stop before a top-out
    }
  }
}

/* A piece that has landed can still be slid along for a while (the lock delay starts again
   at each slide), then it settles. */
KC_TEST(blocks_a_landed_piece_can_still_slide) {
  const GameDef& g = gameNamed("BLOCKS");
  start(g, 2);
  run(g, 40);
  thumb = BTN_DOWN;  // most of the way down, then let it fall the rest by itself
  run(g, 300);
  thumb = 0;
  for (int t = 0; t < 3000 && bPiece().y1 < 11; t += 20) run(g, 20);
  CHECK(bPiece().y1 == 11 && bStack() == 0, "landed on the floor, not settled yet (y %d, stack %d)", bPiece().y1, bStack());
  for (int i = 0; i < 4; i++) {
    run(g, 300);
    bTap(g, i & 1 ? BTN_RIGHT : BTN_LEFT);
  }
  CHECK(bStack() == 0 && bPiece().y1 == 11, "slid about for 1.3 s on the floor, still the piece (stack %d)", bStack());
  run(g, 700);
  CHECK(bStack() == 4, "left alone it settles (stack %d)", bStack());
}

/* Up turns the piece as A does, and never drops it (a newcomer's first Up slammed it down). */
KC_TEST(blocks_up_turns_the_piece) {
  const GameDef& g = gameNamed("BLOCKS");
  for (uint32_t seed = 1; seed <= 7; seed++) {
    start(g, seed);
    run(g, 40);
    bool a[MATRIX_W * MATRIX_H], u[MATRIX_W * MATRIX_H];
    bTap(g, BTN_A);
    bCells(a);
    start(g, seed);
    run(g, 40);
    bTap(g, BTN_UP);
    bCells(u);
    CHECK(bSame(a, u), "seed %u: Up turned it as A did", (unsigned)seed);
    CHECK(bStack() == 0 && bPiece().y1 < 6, "seed %u: and didn't drop it", (unsigned)seed);
  }
}
