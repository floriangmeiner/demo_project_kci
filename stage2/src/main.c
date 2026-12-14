/*
 * stage2/src/main.c: stage 2, the main bootloader, started by stage 1.
 *
 * It checks the signed application image against the boot public key and
 * starts it; see documentation/system_boot.md. The version counter, the
 * LEDs and the demo hold come with their own items; for now a failed check
 * stops here, with the reason in stage2_report.
 *
 * Runs on the 16 MHz internal oscillator that reset leaves on, with no
 * interrupts, so there is nothing to undo before the jump.
 */
#include <stdint.h>

#include "boot_key.h"
#include "boot_start.h"

/* Read it with a debugger: after a failed boot, or at the jump, where
 * tools/debug/boot_time.sh stops. result is a boot_image_result_t, see
 * boot_image.h. The application's startup code reuses this RAM. */
__attribute__((used)) boot_report_t stage2_report;

int main(void)
{
  static const boot_image_rules_t app = {
    .region_size = APP_REGION,
    .load_address = APP_ORIGIN,
    .public_key = BOOT_PUBLIC_KEY,
  };

  /* Returns only if the check fails */
  (void)boot_start(APP_IMAGE, &app, &stage2_report);

  for (;;) {
  }
}
