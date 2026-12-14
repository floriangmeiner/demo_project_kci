/*
 * boot_update.c: the update rules. See boot_update.h.
 */
#include "boot_update.h"

/* A good slot that a rollback or restore can use: set, and not the slot
 * whose image is being replaced */
static bool usable_good(const boot_meta_t *meta)
{
  return meta->good_slot != BOOT_SLOT_NONE &&
         meta->good_slot != meta->trial_slot;
}

boot_action_t boot_update_first(const boot_meta_t *meta, uint8_t *slot)
{
  if (meta->pending_slot != BOOT_SLOT_NONE) {
    *slot = meta->pending_slot;
    return BOOT_ACTION_INSTALL;
  }
  if (meta->trial_slot != BOOT_SLOT_NONE && usable_good(meta)) {
    *slot = meta->good_slot;
    return BOOT_ACTION_ROLLBACK;
  }
  *slot = BOOT_SLOT_NONE;
  return BOOT_ACTION_NONE;
}

uint8_t boot_update_restore_slot(const boot_meta_t *meta)
{
  return meta->good_slot;
}

bool boot_update_record(boot_meta_t *meta, boot_action_t action,
                        uint8_t slot, bool installed)
{
  boot_meta_t before = *meta;
  switch (action) {
  case BOOT_ACTION_INSTALL:
    meta->pending_slot = BOOT_SLOT_NONE;
    if (installed) {
      meta->trial_slot = slot;
    }
    break;
  case BOOT_ACTION_ROLLBACK:
  case BOOT_ACTION_RESTORE:
    if (installed) {
      meta->trial_slot = BOOT_SLOT_NONE;
    }
    break;
  case BOOT_ACTION_NONE:
  default:
    break;
  }
  return meta->pending_slot != before.pending_slot ||
         meta->trial_slot != before.trial_slot;
}

bool boot_update_confirm(boot_meta_t *meta)
{
  if (meta->trial_slot == BOOT_SLOT_NONE) {
    return false;
  }
  meta->good_slot = meta->trial_slot;
  meta->trial_slot = BOOT_SLOT_NONE;
  return true;
}
