/*
 * stage2/src/main.c: stage 2, the main bootloader, started by stage 1.
 *
 * It checks the signed application image against the boot public key and
 * the version counter, raises the counter to the image's version, and
 * starts it; see documentation/system_boot.md. Both LEDs flash together
 * while it runs. On a failed check it stops here, with the LEDs flashing
 * alternately and the reason in stage2_report.
 *
 * For a demo it can stay after a good check, still flashing: for
 * BOOT_HOLD_MS milliseconds (a build flag, 0 by default), and for as long
 * as the blue button B1 is held. The image is checked first either way.
 *
 * Runs on the 16 MHz internal oscillator that reset leaves on. Its only
 * interrupt is the LEDs' SysTick, stopped before the jump.
 */
#include <stdbool.h>
#include <stdint.h>

#include "boot_check.h"
#include "boot_counter.h"
#include "boot_jump.h"
#include "boot_key.h"
#include "boot_leds.h"
#include "boot_qspi.h"
#if QSPI_TEST
#include "qspi_test.h"
#endif

#ifndef BOOT_HOLD_MS
#define BOOT_HOLD_MS 0u
#endif

/* Read it with a debugger: after a failed boot, or at the jump, where
 * tools/debug/boot_time.sh stops. result is a boot_image_result_t, see
 * boot_image.h. The application's startup code reuses this RAM. */
__attribute__((used)) boot_report_t stage2_report;

/* A function, so BOOT_HOLD_MS of 0 doesn't make the comparison a constant */
static bool hold_running(uint32_t start, uint32_t hold_ms)
{
  return boot_leds_ms() - start < hold_ms;
}

int main(void)
{
  boot_leds_start(BOOT_LEDS_TOGETHER);

#if QSPI_TEST
  /* Bring-up only: QSPI clock = 16 MHz / 2 */
  qspi_init(1u);
  qspi_test_run();
  qspi_deinit();
#endif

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

    /* The demo hold, after the check */
    uint32_t hold_start = boot_leds_ms();
    while (hold_running(hold_start, BOOT_HOLD_MS) || boot_button_held()) {
    }

    boot_leds_stop();
    boot_jump(APP_ORIGIN);
  }

  boot_leds_set(BOOT_LEDS_ALTERNATE);
  for (;;) {
  }
}
