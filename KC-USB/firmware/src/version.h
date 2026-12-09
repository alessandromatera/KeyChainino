/*
 * version.h — the firmware's version, one place for every build: the
 * settings' VERSION card (menu.cpp) shows it, and the factory test
 * firmware reports it (factory.h, ver=). 1.0 is the first
 * release. Raise MINOR for a release with fixes or
 * new games, MAJOR for a big change; KC_VERSION must match the two.
 */
#ifndef KC_VERSION_H
#define KC_VERSION_H

#define KC_VERSION_MAJOR 1
#define KC_VERSION_MINOR 0
#define KC_VERSION "1.0"

#endif
