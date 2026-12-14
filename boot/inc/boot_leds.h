/*
 * boot_leds.h: the boot state LEDs and the blue button, for both stages.
 *
 * The red LED is on PI3 (D7) and the green on PI2 (D8); B1, the blue
 * button, is on PI11 and reads high while pressed. See
 * documentation/system_boot.md#boot-state-leds.
 *
 * A 1 ms SysTick interrupt flashes the LEDs, so they keep flashing while a
 * signature check runs. Stop it with boot_leds_stop() before jumping to the
 * next program.
 */
#ifndef BOOT_LEDS_H
#define BOOT_LEDS_H

#include <stdbool.h>
#include <stdint.h>

/* Each LED is on for this long, then off for this long */
#define BOOT_LEDS_HALF_PERIOD_MS 250u

typedef enum {
  BOOT_LEDS_OFF = 0,
  BOOT_LEDS_TOGETHER,   /* in the bootloader: both flash at the same time */
  BOOT_LEDS_ALTERNATE,  /* a bootloader error: one on while the other is off */
} boot_leds_mode_t;

/* Sets up the pins and starts SysTick, at 16 MHz, in the given mode */
void boot_leds_start(boot_leds_mode_t mode);

void boot_leds_set(boot_leds_mode_t mode);

/* Milliseconds since boot_leds_start() */
uint32_t boot_leds_ms(void);

/* Whether B1 is pressed now */
bool boot_button_held(void);

/* Stops SysTick, clears its pending interrupt and turns both LEDs off, so
 * the next program starts with no interrupt from us */
void boot_leds_stop(void);

#endif /* BOOT_LEDS_H */
