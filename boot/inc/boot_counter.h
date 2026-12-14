/*
 * boot_counter.h: the version counter, the lowest application version
 * boot stage 2 accepts.
 *
 * Kept in sector 3 of internal flash (COUNTER_START, COUNTER_SIZE and
 * COUNTER_SECTOR from mk/layout.mk) as a list of 32-bit records. Raising
 * the counter writes the new version, inverted, into the next erased
 * record; the counter is the highest version written. Inverted, so erased
 * flash (0xFFFFFFFF) reads as version 0, and an erased sector as a counter
 * of 0. When every record is used, the sector is erased and the list
 * starts again.
 *
 * This is a demo, not production: sector 3 can be erased with the J-Link
 * (make counter-reset), which lowers the counter. See
 * documentation/system_threat_model.md#10-version-counter.
 */
#ifndef BOOT_COUNTER_H
#define BOOT_COUNTER_H

#include <stdint.h>

#define BOOT_COUNTER_ERASED 0xFFFFFFFFu

typedef enum {
  BOOT_COUNTER_NOT_RAISED = 0,  /* not higher than the counter, or boot
                                   stage 1 */
  BOOT_COUNTER_RAISED,
  BOOT_COUNTER_FLASH_ERROR,     /* the write failed; the counter is lower */
} boot_counter_result_t;

/* --- Plain C over the records, for the host unit tests too --- */

/* The counter: the highest version among count records; 0 if all are
 * erased */
uint32_t boot_counter_value(const uint32_t *records, uint32_t count);

/* The record after the last one written: where the next version goes.
 * Returns count when the last record is used, so the sector is full. */
uint32_t boot_counter_next_free(const uint32_t *records, uint32_t count);

/* --- On the board, in sector 3 (boot_counter_flash.c) --- */

uint32_t boot_counter_read(void);

/*
 * Raises the counter to version, if version is higher. Erases the sector
 * first when it is full. Unlocks the flash controller for the write and
 * locks it again.
 */
boot_counter_result_t boot_counter_raise(uint32_t version);

#endif /* BOOT_COUNTER_H */
