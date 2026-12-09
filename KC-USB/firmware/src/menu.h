/*
 * menu.h — the menu: a carousel of games, and the settings below it.
 *
 * The cards, in the order of the carousel (registry.cpp): the games (TENNIS
 * FOR TWO only in a radio build), then the TOOLS card and the settings' gear.
 * No groups.
 *
 * The main carousel:
 *   Left / Right   previous / next card, sliding; hold to run through: the
 *                  first 3 cards at the repeat's pace (300, 120, 120 ms),
 *                  then one every 80 ms with a quick slide. A hold stops at
 *                  the first and the last card; only a new press goes round
 *   Up / Down      nothing
 *   A              play (the TOOLS card: open the tools; the gear: the
 *                  settings)
 *   B              tapped (let go inside 0.4 s): mute the sound, tapped
 *                  again: back to the step it was (LOW if the board booted
 *                  muted); the speaker shows for half a second. Held: from
 *                  0.4 s the card dims and the exit's ring fills round the
 *                  edge, at 1.5 s the goodbye, and the board switches off
 *                  (Left + A wakes it; on USB too). Let go before: the card
 *                  is back. The mute is a setting change, written to the
 *                  saves when the menu hands over (a launch, the sleep, the
 *                  settings), not at every tap
 * The icon fills rows 0-10; row 11 is the position bar: a dim line, the
 * bright two pixels at this card's place. Settle on a game and its name scrolls once, over the bar,
 * which stays; a game with a record says it after the name ("BRICKS  BEST
 * 1240"). The TOOLS card and the gear say their names only. A setting's text
 * scrolls over its value the same way.
 *
 * The look (2026-11-15): the menu comes up out of the dark in 0.12 s with
 * the buttons live; a slide starts fast and settles (3, 6, 8, 10, 11,
 * 12 px in the 6 steps that were 2 px each; the times are unchanged).
 *
 * TOOLS: one card in the carousel, after
 * the games, holding the things that aren't games: CLOCK, TIMER, ALARM,
 * MUSIC, DRAW, BADGE, DICE, LIFE (engine::toolGame(), in that order). A
 * opens its own carousel (it slides up from below): Left / Right as above, A
 * runs the tool, B goes back (Up and Down do nothing here), B held switches
 * the board off. Its position bar is dotted. After a tool's round, and after
 * a sleep that began in it, the menu comes back to the TOOLS carousel.
 *
 * Settings (the gear's card; a column of four, each an icon over its value):
 *   Up / Down      previous / next setting (Up from the first, or B: back)
 *   Left / Right   change the value, heard and seen at once
 *   SOUND          off, effects, low, high (sound.h: EFFECTS plays the
 *                  effects and a held note, not the jingles and tunes);
 *                  the same four steps in a paused game with Up
 *                  (louder) / Down (quieter), and with B tapped in the
 *                  carousel (off and back)
 *   SLEEP          15, 30, 60 or 120 s without a button, then power down
 *   SCORES         hold A for 2 s to clear every record
 *   VERSION        the firmware's version; its text adds the cell's lowest
 *                  reading since the wake and the watchdog's resets
 *                  (the BATTERY card was taken out 2026-11-15: battery.h)
 * Settling on a setting scrolls its name and value. The sleep time is saved
 * when the settings are left; the sound, by engine::keepVolume() (the one
 * place that writes it: the menu, and the round, which writes what its pause
 * changed when it ends).
 *
 * No button for the sleep time powers the board down; Left + A wakes it.
 * On USB nothing is saved by sleeping, so the board doesn't: after the
 * same time the carousel starts a demo, turning on by itself every few
 * seconds (each card's icon, its name scrolling, the icon again, silent).
 * Any press ends it, stays on the card shown and does nothing else. The
 * moment USB goes, the battery's rules apply again.
 */
#ifndef KC_MENU_H
#define KC_MENU_H

#include "board.h"

namespace menu {

void begin();   // load the remembered game and the settings (once at boot)
void enter();   // (re)take the screen: redraw, reset timers
int8_t tick();  // call per loop; returns a game index to launch, or -1
uint8_t card();   // the main carousel's card under the cursor (0 .. cards() - 1; the gear is the last)
uint8_t cards();  // the main carousel's cards: the games, TOOLS, the gear
bool inToolsCarousel();  // the TOOLS carousel is on screen
uint8_t tool();   // its card under the cursor (engine::toolGame() gives the game)

}  // namespace menu

#endif
