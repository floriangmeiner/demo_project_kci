/*
 * boot_install.h: install an application image from a QSPI slot into
 * internal flash. Boot stage 2 only.
 *
 * The image is checked where it lies in QSPI, through memory-mapped reads,
 * with the same rules as the running copy: signature, load address and the
 * version counter. Only then are the internal sectors it needs erased and
 * the image copied, word by word. The copy is checked again where it will
 * run, because QSPI can't be trusted between the two reads, and the copy
 * itself could fail. See documentation/system_boot.md#updates-and-recovery.
 */
#ifndef BOOT_INSTALL_H
#define BOOT_INSTALL_H

#include <stdint.h>

#include "boot_check.h"

typedef enum {
  BOOT_INSTALL_OK = 0,
  BOOT_INSTALL_BAD_IMAGE,    /* the slot's image was refused; internal
                                flash wasn't touched */
  BOOT_INSTALL_FLASH_ERROR,  /* erasing or programming failed; internal
                                flash holds no good image */
  BOOT_INSTALL_BAD_COPY,     /* the copy was refused; internal flash holds
                                no good image */
  BOOT_INSTALL_NONE = 0xFF,  /* no install was tried */
} boot_install_result_t;

/*
 * Installs the image in the QSPI slot at slot_offset (QSPI_SLOT_A or
 * QSPI_SLOT_B) to APP_IMAGE, checked against rules, whose region_size must
 * be APP_REGION. Expects the QSPI peripheral initialised; leaves it in
 * memory-mapped mode. report ends up describing the copy's check, or the
 * slot's check if that failed.
 */
boot_install_result_t boot_install(uint32_t slot_offset,
                                   const boot_image_rules_t *rules,
                                   boot_report_t *report);

#endif /* BOOT_INSTALL_H */
