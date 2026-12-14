/*
 * boot_check.h: check the next signed image, timed, into a report.
 *
 * What stage 1 does with stage 2, and stage 2 with the application, before
 * calling boot_jump(). The check is boot_image_check(). The report sits
 * where a debugger can read it, after a failed boot or at the jump.
 */
#ifndef BOOT_CHECK_H
#define BOOT_CHECK_H

#include <stdint.h>

#include "boot_counter.h"
#include "boot_image.h"

/* What happened to the last image checked. Lost once the next program
 * starts, because its startup clears RAM. */
typedef struct {
  boot_image_result_t result;
  uint32_t version;       /* from the header; valid when result is OK or
                             TOO_OLD */
  uint32_t check_cycles;  /* CPU cycles the check took; 16 per µs at reset */
  uint32_t min_version;   /* the version counter's value; stage 1 uses 0 */
  boot_counter_result_t counter;  /* stage 2 only: what happened to the
                                     counter after a good check */
} boot_report_t;

/*
 * Checks the image at image_start against rules, fills report's result,
 * version and check_cycles, and returns the result. Uses the DWT cycle
 * counter, which it turns on if it isn't already.
 */
boot_image_result_t boot_check(uint32_t image_start,
                               const boot_image_rules_t *rules,
                               boot_report_t *report);

#endif /* BOOT_CHECK_H */
