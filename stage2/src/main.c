/*
 * stage2/src/main.c: stage 2, the main bootloader, started by stage 1.
 *
 * It checks the signed application image against the boot public key and
 * the version counter, raises the counter to the image's version, and
 * starts it; see documentation/system_boot.md. The LEDs and the demo hold
 * come with their own items; for now a failed check stops here, with the
 * reason in stage2_report.
 *
 * Runs on the 16 MHz internal oscillator that reset leaves on, with no
 * interrupts, so there is nothing to undo before the jump.
 */
#include <stdint.h>

#include "boot_check.h"
#include "boot_counter.h"
#include "boot_jump.h"
#include "boot_key.h"

/* Read it with a debugger: after a failed boot, or at the jump, where
 * tools/debug/boot_time.sh stops. result is a boot_image_result_t, see
 * boot_image.h. The application's startup code reuses this RAM. */
__attribute__((used)) boot_report_t stage2_report;

int main(void)
{
  boot_image_rules_t app = {
    .region_size = APP_REGION,
    .load_address = APP_ORIGIN,
    .public_key = BOOT_PUBLIC_KEY,
    .min_version = boot_counter_read(),
  };
  stage2_report.min_version = app.min_version;

  if (boot_check(APP_IMAGE, &app, &stage2_report) == BOOT_IMAGE_OK) {
    /* Raised before the jump, so the older images are refused from the
     * next reset. Slice 6 moves this to after the application confirms
     * itself. A failed write still starts the application, which passed
     * every check; the counter just stays lower. */
    stage2_report.counter = boot_counter_raise(stage2_report.version);
    boot_jump(APP_ORIGIN);
  }

  for (;;) {
  }
}
