/*
 * stage1/src/main.c: stage 1, the first code after reset.
 *
 * Changed only with the J-Link. It checks stage 2 and starts it; see
 * documentation/system_boot.md. For now it checks only stage 2's vector
 * table: the header and signature checks come with the image check in
 * Slice 4, and the error LEDs with stage 1's own item.
 *
 * Runs on the 16 MHz internal oscillator that reset leaves on, with no
 * interrupts, so there is nothing to undo before the jump.
 */
#include <stdint.h>

#include "boot_jump.h"
#include "boot_vectors.h"

int main(void)
{
  const volatile uint32_t *vectors = (const volatile uint32_t *)STAGE2_ORIGIN;

  if (boot_vectors_ok(vectors[0], vectors[1], STAGE2_ORIGIN, STAGE2_LENGTH)) {
    boot_jump(STAGE2_ORIGIN);
  }

  /* No usable stage 2: stop here, where a debugger shows why */
  for (;;) {
  }
}
