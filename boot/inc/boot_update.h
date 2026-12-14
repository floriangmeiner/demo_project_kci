/*
 * boot_update.h: the update rules, as plain C for the host unit tests.
 *
 * Boot stage 2 asks these functions what to do with the update metadata
 * (boot_meta.h) at each boot, and how the metadata changes afterwards. The
 * application uses boot_update_confirm(). See
 * documentation/system_boot.md#updates-and-recovery.
 *
 * At each boot, boot stage 2:
 *
 *   1. installs a pending slot (BOOT_ACTION_INSTALL), which puts it on
 *      trial; or, with nothing pending,
 *   2. rolls back a trial the application never confirmed: the trial image
 *      ran on the previous boot, and the application would have cleared
 *      the trial if it had confirmed (BOOT_ACTION_ROLLBACK), installing the
 *      good slot;
 *   3. then checks internal flash, and if that image is refused, restores
 *      the good slot (BOOT_ACTION_RESTORE).
 *
 * A rollback or restore needs a good slot: one the application confirmed.
 * Without one, boot stage 2 runs what internal flash holds, if it passes.
 */
#ifndef BOOT_UPDATE_H
#define BOOT_UPDATE_H

#include <stdbool.h>
#include <stdint.h>

#include "boot_meta.h"

typedef enum {
  BOOT_ACTION_NONE = 0,  /* internal flash runs as it is */
  BOOT_ACTION_INSTALL,   /* a pending slot */
  BOOT_ACTION_ROLLBACK,  /* the good slot, over an unconfirmed trial */
  BOOT_ACTION_RESTORE,   /* the good slot, over a refused internal copy */
} boot_action_t;

/*
 * What to do before checking internal flash: INSTALL, ROLLBACK or NONE.
 * Sets *slot to the slot to install from, or BOOT_SLOT_NONE.
 */
boot_action_t boot_update_first(const boot_meta_t *meta, uint8_t *slot);

/* The slot to restore from when internal flash is refused, or
 * BOOT_SLOT_NONE if there is no good slot */
uint8_t boot_update_restore_slot(const boot_meta_t *meta);

/*
 * Updates meta after an action from slot; installed says whether internal
 * flash now holds the slot's checked image. Returns true if meta changed,
 * so it needs writing.
 *
 *   INSTALL:  nothing pending any more; on trial if installed
 *   ROLLBACK: no trial if installed; else unchanged, and the next boot
 *             tries again
 *   RESTORE:  no trial if installed, because internal flash holds the good
 *             image again
 */
bool boot_update_record(boot_meta_t *meta, boot_action_t action,
                        uint8_t slot, bool installed);

/*
 * The application's confirm: the trial slot becomes the good slot. Returns
 * true if meta changed, false if nothing was on trial.
 */
bool boot_update_confirm(boot_meta_t *meta);

#endif /* BOOT_UPDATE_H */
