/*
 * update_confirm.h: the application's confirm step for updates.
 *
 * Boot stage 2 installs an update and puts its slot on trial. If the
 * application doesn't confirm it before the next reset, boot stage 2 rolls
 * back to the good slot. update_confirm() makes the trial slot the good
 * one, in the update metadata in QSPI flash, with the same driver and
 * metadata code as boot stage 2 (boot/). On a boot with nothing on trial it
 * only reads the metadata.
 *
 * The default task calls it once the application has run for
 * UPDATE_CONFIRM_AFTER_MS: the scheduler, the network stack and the
 * heartbeat are up, and nothing has faulted. APP_CONFIRM=0 builds an image
 * that never confirms, for the recovery test. See
 * documentation/system_boot.md#updates-and-recovery.
 */
#ifndef UPDATE_CONFIRM_H
#define UPDATE_CONFIRM_H

#include <stdint.h>

#ifndef APP_CONFIRM
#define APP_CONFIRM 1
#endif

#define UPDATE_CONFIRM_AFTER_MS 5000u

/* qspi_init()'s prescaler in the application: QSPI clock = 216 MHz /
 * (7 + 1) = 27 MHz, as CubeMX's MX_QUADSPI_Init(). Shared with update_hw.c,
 * the only other user. */
#define APP_QSPI_PRESCALER 7u

typedef enum {
  UPDATE_CONFIRM_NOT_YET = 0,   /* not called yet */
  UPDATE_CONFIRM_DONE,          /* the trial slot is now the good one */
  UPDATE_CONFIRM_NOTHING,       /* nothing was on trial; nothing written */
  UPDATE_CONFIRM_READ_ERROR,    /* the metadata couldn't be read */
  UPDATE_CONFIRM_WRITE_ERROR,   /* the write failed; the next boot rolls
                                   back */
  UPDATE_CONFIRM_DISABLED,      /* built with APP_CONFIRM=0 */
} update_confirm_result_t;

/* The outcome, for a debugger: update_confirm_report */
typedef struct {
  update_confirm_result_t result;
  uint32_t good_slot;   /* after the call: 0 A, 1 B, 0xFF none */
  uint32_t trial_slot;  /* before the call: the slot it confirmed, if any */
  uint32_t meta;        /* boot_meta_result_t of the last load or store */
} update_confirm_report_t;

extern update_confirm_report_t update_confirm_report;

/* Call once, from a task. Blocks while the QSPI flash erases the 4 KB
 * subsector of a metadata copy, up to 0.8 s; typically about 0.25 s. */
update_confirm_result_t update_confirm(void);

#endif /* UPDATE_CONFIRM_H */
