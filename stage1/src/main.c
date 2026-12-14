/*
 * stage1/src/main.c: stage 1, the first code after reset.
 *
 * Changed only with the J-Link. It checks the signed stage 2 image against
 * the boot public key and starts it; see documentation/system_boot.md. The
 * error LEDs come with their own item; for now a failed check stops here,
 * with the reason in stage1_report.
 *
 * Runs on the 16 MHz internal oscillator that reset leaves on, with no
 * interrupts, so there is nothing to undo before the jump.
 */
#include <stdint.h>

#include "boot_key.h"
#include "boot_check.h"
#include "boot_jump.h"

/* Read it with a debugger after a failed boot: result is a
 * boot_image_result_t, see boot_image.h. Stage 2's startup code reuses
 * this RAM, so after a good check it is gone. */
__attribute__((used)) boot_report_t stage1_report;

int main(void)
{
  static const boot_image_rules_t stage2 = {
    .region_size = STAGE2_REGION,
    .load_address = STAGE2_ORIGIN,
    .public_key = BOOT_PUBLIC_KEY,
  };

  /* Stage 2's version isn't checked: min_version stays 0. Stage 1 is
   * changed only with the J-Link, and so is its key. */
  if (boot_check(STAGE2_IMAGE, &stage2, &stage1_report) == BOOT_IMAGE_OK) {
    boot_jump(STAGE2_ORIGIN);
  }

  for (;;) {
  }
}
