/*
 * battery.h — the CR2032, watched; a warning and nothing more.
 *
 * Nothing here ever switches the board off, keeps it from starting or
 * changes what it does. The chip's own
 * voltage monitor is off (hw::init()). The settings' BATTERY card and its
 * load test (12 LEDs lit to read the cell's dip) were taken out the same
 * day: archive/battery-card-2026-11-15/.
 *
 * What is left: input::poll() calls watch(), which reads the chip's supply
 * every BATT_WATCH_MS as the scan runs (no test load, nothing to see) and
 * keeps the lowest reading since the wake (watchReset()). If it went under
 * BATT_LOW_SEEN_MV, the goodbye ends with an empty battery blinking twice
 * (brand.cpp). Not on USB (the LDO feeds the chip), not while the radio is
 * on. The settings' VERSION card's text gives the lowest reading.
 */
#ifndef KC_BATTERY_H
#define KC_BATTERY_H

#include "board.h"

namespace battery {

void watch(uint32_t nowMs);
void watchReset();
bool sawLow();
uint16_t lowestMv();  // 0 = no reading since the wake

/* "2.96V" written at s (and a 0 after it) from mv; returns the end. */
char* voltsText(char* s, uint16_t mv);

/* An empty battery, 11 x 6 from (0, 3 + oy): the outline. */
void draw(uint8_t outline = BR_MID, int8_t oy = 0);

}  // namespace battery

#endif
