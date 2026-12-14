/*
 * stage1/src/main.c: boot stage 1, the first code after reset.
 *
 * Changed only with the J-Link. It checks the signed boot stage 2 image against
 * the boot public key and starts it; see documentation/system_boot.md.
 * On a failed check it stops here, with both LEDs flashing alternately and
 * the reason in stage1_report.
 *
 * Runs on the 16 MHz internal oscillator that reset leaves on. It turns on
 * no interrupts before the jump, so there is nothing to undo.
 */
#include <stdint.h>

#include "boot_key.h"
#include "boot_check.h"
#include "boot_jump.h"
#include "boot_leds.h"

/* Read it with a debugger after a failed boot: result is a
 * boot_image_result_t, see boot_image.h. Boot stage 2's startup code reuses
 * this RAM, so after a good check it is gone. */
__attribute__((used)) boot_report_t stage1_report;

int main(void)
{
  static const boot_image_rules_t stage2 = {
    .region_size = STAGE2_REGION,
    .load_address = STAGE2_ORIGIN,
    .public_key = BOOT_PUBLIC_KEY,
  };

  /* Boot stage 2's version isn't checked: min_version stays 0. Boot stage 1 is
   * changed only with the J-Link, and so is its key. */
  if (boot_check(STAGE2_IMAGE, &stage2, &stage1_report) == BOOT_IMAGE_OK) {
    boot_jump(STAGE2_ORIGIN);
  }

  /* Only on an error: a good boot leaves the LEDs to boot stage 2 */
  boot_leds_start(BOOT_LEDS_ALTERNATE);
  for (;;) {
  }
}
