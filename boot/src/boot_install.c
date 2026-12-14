/*
 * boot_install.c: install an application image from a QSPI slot. See
 * boot_install.h.
 */
#include "boot_install.h"

#include "boot_flash.h"
#include "boot_qspi.h"

boot_install_result_t boot_install(uint32_t slot_offset,
                                   const boot_image_rules_t *rules,
                                   boot_report_t *report)
{
  if (qspi_memory_mapped() != QSPI_OK) {
    return BOOT_INSTALL_BAD_IMAGE;
  }
  uint32_t source = QSPI_MAPPED_BASE + slot_offset;
  if (boot_check(source, rules, report) != BOOT_IMAGE_OK) {
    return BOOT_INSTALL_BAD_IMAGE;
  }

  /* Header, program and signature, in whole words. The slot is bigger
   * than the region, so the last word's padding is still inside it. */
  uint32_t length = BOOT_IMAGE_HEADER_SIZE + report->program_size +
                    BOOT_IMAGE_SIG_SIZE;
  length = (length + 3u) & ~3u;

  uint32_t first;
  uint32_t last;
  if (!boot_flash_sectors_for(APP_IMAGE, length, &first, &last) ||
      !boot_flash_unlock()) {
    return BOOT_INSTALL_FLASH_ERROR;
  }
  bool ok = true;
  for (uint32_t s = first; ok && s <= last; s++) {
    ok = boot_flash_erase_sector(s);
  }
  const volatile uint32_t *from = (const volatile uint32_t *)source;
  for (uint32_t i = 0; ok && i < length / 4u; i++) {
    ok = boot_flash_program_word(APP_IMAGE + 4u * i, from[i]);
  }
  boot_flash_lock();
  if (!ok) {
    return BOOT_INSTALL_FLASH_ERROR;
  }

  if (boot_check(APP_IMAGE, rules, report) != BOOT_IMAGE_OK) {
    return BOOT_INSTALL_BAD_COPY;
  }
  return BOOT_INSTALL_OK;
}
