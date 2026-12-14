/*
 * slot_leds.h: the red and green boot state LEDs while the application
 * runs, showing which QSPI slot it came from. For the demo: the result of
 * an update or a rollback can be seen on video without a debugger.
 *
 *   Green solid      the image in slot A
 *   Red solid        the image in slot B
 *   Both solid       an image in neither slot, such as a development build
 *                    flashed straight to internal flash
 *
 * The slot is found by matching this image's header and signature against
 * each slot's (boot/inc/boot_slot.h). See
 * documentation/system_boot.md#boot-state-leds.
 */
#ifndef SLOT_LEDS_H
#define SLOT_LEDS_H

#include <stdint.h>

/* The slot shown, for a debugger: 0 A, 1 B, 0xFF neither */
extern uint8_t slot_leds_slot;

/* Finds the running image's slot and sets the LEDs. Call once at start-up,
 * before the scheduler starts: it reads a few bytes from each slot. */
void slot_leds_show(void);

#endif /* SLOT_LEDS_H */
