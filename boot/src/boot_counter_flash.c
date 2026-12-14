/*
 * boot_counter_flash.c: the version counter in sector 3 of internal flash.
 * See boot_counter.h.
 *
 * Erases and programs through boot_flash.h.
 */
#include "boot_counter.h"
#include "boot_flash.h"

#define RECORDS      ((const uint32_t *)COUNTER_START)
#define RECORD_COUNT (COUNTER_SIZE / 4u)

uint32_t boot_counter_read(void)
{
  return boot_counter_value(RECORDS, RECORD_COUNT);
}

boot_counter_result_t boot_counter_raise(uint32_t version)
{
  if (version <= boot_counter_read()) {
    return BOOT_COUNTER_NOT_RAISED;
  }

  uint32_t slot = boot_counter_next_free(RECORDS, RECORD_COUNT);
  if (!boot_flash_unlock()) {
    return BOOT_COUNTER_FLASH_ERROR;
  }
  bool ok = true;
  if (slot == RECORD_COUNT) {
    /* Full. Until the write below, the counter reads 0: a reset in
     * between loses it. A known weakness; see boot_counter.h. */
    ok = boot_flash_erase_sector(COUNTER_SECTOR);
    slot = 0;
  }
  if (ok) {
    ok = boot_flash_program_word(COUNTER_START + 4u * slot, ~version);
  }
  boot_flash_lock();

  if (!ok || boot_counter_read() != version) {
    return BOOT_COUNTER_FLASH_ERROR;
  }
  return BOOT_COUNTER_RAISED;
}
