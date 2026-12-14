/*
 * stage2/src/main.c: boot stage 2, the main bootloader, started by boot
 * stage 1.
 *
 * It reads the update metadata from QSPI flash. If an update is pending, it
 * installs it from its slot into internal flash and marks it on trial (see
 * boot_install.h). Then it checks the application image in internal flash
 * against the boot public key and the version counter, and starts it; see
 * documentation/system_boot.md. Both LEDs flash together while it runs. On
 * a failed check it stops here, with the LEDs flashing alternately and the
 * reason in stage2_report.
 *
 * For a demo it can stay after a good check, still flashing: for
 * BOOT_HOLD_MS milliseconds (a build flag, 0 by default), and for as long
 * as the blue button B1 is held. The image is checked first either way.
 *
 * Runs on the 16 MHz internal oscillator that reset leaves on. Its only
 * interrupt is the LEDs' SysTick; it stops that and resets the QSPI
 * peripheral before the jump.
 */
#include <stdbool.h>
#include <stdint.h>

#include "boot_check.h"
#include "boot_counter.h"
#include "boot_install.h"
#include "boot_jump.h"
#include "boot_key.h"
#include "boot_leds.h"
#include "boot_meta.h"
#include "boot_qspi.h"
#if QSPI_TEST
#include "qspi_test.h"
#endif

#ifndef BOOT_HOLD_MS
#define BOOT_HOLD_MS 0u
#endif

/* QSPI clock = 16 MHz / (1 + 1) */
#define QSPI_PRESCALER 1u

/* Read it with a debugger: after a failed boot, or at the jump, where
 * tools/debug/boot_time.sh stops. result is a boot_image_result_t, see
 * boot_image.h. The application's startup code reuses this RAM. */
__attribute__((used)) boot_report_t stage2_report;

/* A function, so BOOT_HOLD_MS of 0 doesn't make the comparison a constant */
static bool hold_running(uint32_t start, uint32_t hold_ms)
{
  return boot_leds_ms() - start < hold_ms;
}

static uint32_t slot_offset(uint8_t slot)
{
  return slot == BOOT_SLOT_A ? QSPI_SLOT_A : QSPI_SLOT_B;
}

/*
 * Installs a pending update, if there is one, and records the outcome in
 * the metadata: the update is no longer pending, and a good install is on
 * trial. Returns true if internal flash now holds the checked new image.
 */
static bool install_pending(boot_meta_t *meta, const boot_image_rules_t *app)
{
  uint8_t slot = meta->pending_slot;
  if (slot == BOOT_SLOT_NONE) {
    return false;
  }
  boot_install_result_t result =
      boot_install(slot_offset(slot), app, &stage2_report);
  stage2_report.install = result;

  meta->pending_slot = BOOT_SLOT_NONE;
  if (result == BOOT_INSTALL_OK) {
    meta->trial_slot = slot;
  }
  stage2_report.meta = boot_meta_store(meta);
  return result == BOOT_INSTALL_OK;
}

int main(void)
{
  boot_leds_start(BOOT_LEDS_TOGETHER);
  stage2_report.install = BOOT_INSTALL_NONE;
  qspi_init(QSPI_PRESCALER);

#if QSPI_TEST
  /* Bring-up only */
  qspi_test_run();
#endif

  boot_meta_t meta;
  boot_meta_result_t loaded = boot_meta_load(&meta);
  stage2_report.meta = loaded;

  boot_image_rules_t app = {
    .region_size = APP_REGION,
    .load_address = APP_ORIGIN,
    .public_key = BOOT_PUBLIC_KEY,
    .min_version = boot_counter_read(),
  };
  stage2_report.min_version = app.min_version;

  /* A failed QSPI read leaves meta at the default: nothing pending */
  bool good = install_pending(&meta, &app);
  if (!good) {
    good = boot_check(APP_IMAGE, &app, &stage2_report) == BOOT_IMAGE_OK;
  }

  if (good) {
    /* Not while an image is on trial, so the previous image can still be
     * restored; the application's confirm step lets it go up (Slice 6).
     * Nor if the metadata couldn't be read, which might hide a trial. A
     * failed write still starts the application, which passed every
     * check; the counter just stays lower. */
    if (loaded != BOOT_META_QSPI_ERROR && meta.trial_slot == BOOT_SLOT_NONE) {
      stage2_report.counter = boot_counter_raise(stage2_report.version);
    }

    /* The demo hold, after the check */
    uint32_t hold_start = boot_leds_ms();
    while (hold_running(hold_start, BOOT_HOLD_MS) || boot_button_held()) {
    }

    qspi_deinit();
    boot_leds_stop();
    boot_jump(APP_ORIGIN);
  }

  qspi_deinit();
  boot_leds_set(BOOT_LEDS_ALTERNATE);
  for (;;) {
  }
}
