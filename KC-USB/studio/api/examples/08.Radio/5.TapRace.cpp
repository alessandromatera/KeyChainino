/*
 * A tap race: first to tap A 30 times wins. Your taps are the bar at the bottom, the other
 * player's the bar at the top.
 *
 * Who was first? What a board sends arrives two loops later, so "I'm at 30 and I see the other at
 * 29" doesn't prove it. But loops are numbered the same on both boards: so each board, when it
 * gets to 30, sends the loop number it got there at. Player 1, the referee, compares the two and
 * sends the result; each board then calls win() or lose() (player 2 a moment later, when the news
 * arrives). The same loop on both: a draw, and both win.
 *
 * One number at a time, so the number says what it is by its size:
 *   0 to 30                taps so far
 *   DONE + n               "I got to 30 at loop n"
 *   RESULT + 1, 2 or 3     from player 1: player 1 won, player 2 won, a draw
 *
 * Try: race to 50; a countdown before the start (taps count only after 3 seconds).
 */
#include <kc.h>

GAME_FOR_TWO("TAP RACE");

#define GOAL 30
#define DONE 100000
#define RESULT 200000

int taps = 0;
int32_t doneAt = -1;   // the loop this board got to GOAL at (-1: not yet)
int winner = 0;        // 0: not known yet; 1, 2, or 3 for a draw

void setup() {
}

void loop() {
  int32_t heard = received();

  if (winner == 0 && taps < GOAL && pressed(BUTTON_A)) {
    taps = taps + 1;
    tone(NOTE_C7, 15);
    if (taps == GOAL) doneAt = frames();
  }

  if (player() == 1 && winner == 0) {
    int32_t theirs = (heard >= DONE && heard < RESULT) ? heard - DONE : -1;
    if (theirs >= 0 && (doneAt < 0 || theirs < doneAt)) winner = 2;
    else if (theirs >= 0 && theirs == doneAt) winner = 3;
    else if (doneAt >= 0 && (theirs >= 0 || (int32_t)frames() > doneAt + 10)) winner = 1;
    // (ten loops after mine with no news of theirs: theirs would have come by now)
  }
  if (player() == 2 && heard >= RESULT) winner = heard - RESULT;

  if (player() == 1 && winner != 0) send(RESULT + winner);
  else if (doneAt >= 0) send(DONE + doneAt);
  else send(taps);

  if (winner == 3 || winner == player()) win();
  else if (winner != 0) lose();

  int theirTaps = heard >= DONE ? GOAL : heard;
  int mine = taps * 12 / GOAL;           // the bars: 12 pixels for GOAL taps
  int theirs = theirTaps * 12 / GOAL;
  clear();
  if (mine > 0) drawLine(0, 11, mine - 1, 11, FULL);
  if (theirs > 0) drawLine(0, 0, theirs - 1, 0, MEDIUM);
}
