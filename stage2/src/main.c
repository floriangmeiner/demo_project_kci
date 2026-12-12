/*
 * stage2/src/main.c: stage 2, the main bootloader, started by stage 1.
 *
 * It checks the application and starts it; see
 * documentation/system_boot.md. For now it checks only the application's
 * vector table: the header, signature and version checks come with the
 * image check in Slice 4, and the LEDs and demo hold with their own item.
 *
 * Runs on the 16 MHz internal oscillator that reset leaves on, with no
 * interrupts, so there is nothing to undo before the jump.
 */
#include <stdint.h>

#include "boot_jump.h"
#include "boot_vectors.h"

int main(void)
{
  const volatile uint32_t *vectors = (const volatile uint32_t *)APP_ORIGIN;

  if (boot_vectors_ok(vectors[0], vectors[1], APP_ORIGIN, APP_LENGTH)) {
    boot_jump(APP_ORIGIN);
  }

  /* No usable application: stop here, where a debugger shows why */
  for (;;) {
  }
}
