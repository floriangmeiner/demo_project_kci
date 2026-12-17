/*
 * update_confirm.c: the application's confirm step. See update_confirm.h.
 */
#include "update_confirm.h"

#include "boot_meta.h"
#include "boot_qspi.h"
#include "boot_update.h"

/* qspi_init() takes over the peripheral from HAL, which nothing else
 * uses. update_hw.c uses it too, but only once the confirm step has run. */

update_confirm_report_t update_confirm_report = {
  .result = UPDATE_CONFIRM_NOT_YET,
  .good_slot = BOOT_SLOT_NONE,
  .trial_slot = BOOT_SLOT_NONE,
};

static update_confirm_result_t finish(update_confirm_result_t result)
{
  update_confirm_report.result = result;
  return result;
}

update_confirm_result_t update_confirm(void)
{
#if !APP_CONFIRM
  return finish(UPDATE_CONFIRM_DISABLED);
#else
  qspi_init(APP_QSPI_PRESCALER);

  boot_meta_t meta;
  boot_meta_result_t r = boot_meta_load(&meta);
  update_confirm_report.meta = r;
  if (r == BOOT_META_QSPI_ERROR) {
    return finish(UPDATE_CONFIRM_READ_ERROR);
  }
  update_confirm_report.trial_slot = meta.trial_slot;
  update_confirm_report.good_slot = meta.good_slot;

  if (!boot_update_confirm(&meta)) {
    return finish(UPDATE_CONFIRM_NOTHING);
  }
  r = boot_meta_store(&meta);
  update_confirm_report.meta = r;
  if (r != BOOT_META_OK) {
    return finish(UPDATE_CONFIRM_WRITE_ERROR);
  }
  update_confirm_report.good_slot = meta.good_slot;
  return finish(UPDATE_CONFIRM_DONE);
#endif
}
