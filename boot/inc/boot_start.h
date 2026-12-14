/*
 * boot_start.h: check the next signed image and start its program.
 *
 * What stage 1 does with stage 2, and stage 2 with the application. The
 * check is boot_image_check(); the jump is boot_jump(). On a failed check
 * it returns instead, and the stage stops with the result in its
 * boot_report_t, where a debugger can read it.
 */
#ifndef BOOT_START_H
#define BOOT_START_H

#include <stdint.h>

#include "boot_image.h"

/* What happened to the last image checked. Lost once the next program
 * starts, because its startup clears RAM. */
typedef struct {
  boot_image_result_t result;
  uint32_t version;       /* from the header, valid when result is OK */
  uint32_t check_cycles;  /* CPU cycles the check took; 16 per µs at reset */
} boot_report_t;

/*
 * Checks the image at image_start against rules. If it passes, starts the
 * program at rules->load_address and never returns. Otherwise fills report
 * and returns the failed check. Uses the DWT cycle counter, which it turns
 * on if it isn't already.
 */
boot_image_result_t boot_start(uint32_t image_start,
                               const boot_image_rules_t *rules,
                               boot_report_t *report);

#endif /* BOOT_START_H */
