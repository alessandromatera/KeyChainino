/*
 * leds.h — the bootloader's pictures on the matrix: on or off, no levels.
 *
 * The scan runs off a timer (TMR0, LINE_US a line, its interrupt in RAM),
 * so the picture stays steady whatever the drive's loop is doing. While
 * the flash erases or programs, interrupts are off: the flash's waits call
 * service(), which takes the line the timer is due for, on time. (The
 * first scan ran from the main loop: each line stayed lit until the loop
 * came round again, 1-4 ms while a computer read the disk, and the matrix
 * went dark for every flash write. On the first boards both the arrow and
 * the bar flickered heavily, 2026-11-24.)
 */
#ifndef KC_BOOT_LEDS_H
#define KC_BOOT_LEDS_H

#include <stdint.h>

namespace leds {

/* A picture: row y (0 at the top), bit x (0 at the left). */
typedef uint16_t Picture[12];

extern const Picture WAIT;   // an arrow down to the plug: drop a file
extern const Picture TICK;   // written and checked
extern const Picture CROSS;  // refused

/* Turn a 12 x 12 grid of '#' (lit) and anything else into a Picture. */
void fromText(Picture out, const char* const rows[12]);

/* The progress, as a pile: done of total as 0-144 pixels (level), stacked
   from the bottom row up, each row filled in a scattered order (pile); and
   the drop that falls onto it, one row each DROP_MS from the top, in the
   column where the next pixel lands, stopping there (drop: false once the
   pile is full). */
#define DROP_MS 12
uint32_t level(uint32_t done, uint32_t total);
void pile(Picture out, uint32_t n);
void spot(uint32_t n, uint8_t& x, uint8_t& y);  // where pixel n of the pile goes
bool drop(uint32_t n, uint32_t ms, uint8_t& x, uint8_t& y);

void begin();                // the pins, and the scan's timer on
void show(const Picture p);  // from the next line on
void service();              // interrupts off (the flash's waits): the line that is due, if one is
void off();                  // the scan stopped, dark
void park();                 // the scan stopped, every line driven low: dark, nothing floating, for a sleep

/* The table both the games' display and this use: LED i = x * 12 + y
   lights with line anode high and line cathode low (for the tests). */
void lines(uint8_t i, uint8_t& anode, uint8_t& cathode);

}  // namespace leds

#endif
