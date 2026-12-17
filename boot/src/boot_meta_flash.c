/*
 * boot_meta_flash.c: reading and writing the update metadata's two copies
 * in QSPI flash, through boot_qspi.c. See boot_meta.h.
 *
 * Assumes qspi_init() was called. Uses indirect reads, so it works whether
 * or not the peripheral was in memory-mapped mode.
 */
#include "boot_meta.h"
#include "boot_qspi.h"

static const uint32_t COPY_ADDRESS[2] = { QSPI_META_1, QSPI_META_2 };

/* Reads both copies; valid[i] says whether copy i decoded */
static boot_meta_result_t read_copies(bool valid[2], boot_meta_t copies[2])
{
  for (int i = 0; i < 2; i++) {
    uint8_t raw[BOOT_META_SIZE];
    if (qspi_read(COPY_ADDRESS[i], raw, sizeof raw) != QSPI_OK) {
      return BOOT_META_QSPI_ERROR;
    }
    valid[i] = boot_meta_decode(raw, &copies[i]);
  }
  return BOOT_META_OK;
}

boot_meta_result_t boot_meta_load(boot_meta_t *meta)
{
  bool valid[2];
  boot_meta_t copies[2];
  boot_meta_default(meta);

  boot_meta_result_t r = read_copies(valid, copies);
  if (r != BOOT_META_OK) {
    return r;
  }
  int newest = boot_meta_newest(valid, copies);
  if (newest < 0) {
    return BOOT_META_EMPTY;
  }
  *meta = copies[newest];
  return BOOT_META_OK;
}

boot_meta_result_t boot_meta_store(boot_meta_t *meta)
{
  bool valid[2];
  boot_meta_t copies[2];
  boot_meta_result_t r = read_copies(valid, copies);
  if (r != BOOT_META_OK) {
    return r;
  }
  int newest = boot_meta_newest(valid, copies);
  int target = boot_meta_write_target(newest);
  meta->sequence = newest < 0 ? 1u : copies[newest].sequence + 1u;

  uint8_t raw[BOOT_META_SIZE];
  boot_meta_encode(meta, raw);
  uint32_t address = COPY_ADDRESS[target];
  /* The record is the first 20 bytes of its 64 KB sector, so erasing the
   * 4 KB subsector it starts is enough, and takes at most 0.8 s instead
   * of 3 s: short enough for linkTask's watchdog deadline at Install */
  if (qspi_erase_subsector(address) != QSPI_OK ||
      qspi_program(address, raw, sizeof raw) != QSPI_OK) {
    return BOOT_META_QSPI_ERROR;
  }

  uint8_t check[BOOT_META_SIZE];
  boot_meta_t read_back;
  if (qspi_read(address, check, sizeof check) != QSPI_OK) {
    return BOOT_META_QSPI_ERROR;
  }
  if (!boot_meta_decode(check, &read_back) ||
      read_back.sequence != meta->sequence) {
    return BOOT_META_VERIFY_ERROR;
  }
  return BOOT_META_OK;
}
