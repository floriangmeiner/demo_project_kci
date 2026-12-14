/*
 * qspi_test.h: boot stage 2's QSPI flash self-test, built only with
 * make QSPI_TEST=1 flash-boot. A bring-up check for boot_qspi.c, never in
 * a normal build.
 *
 * It erases and rewrites the last 64 KB sector of the QSPI flash
 * (QSPI_TEST_SECTOR), which nothing else uses. Then it writes and reads
 * the update metadata (boot_meta.h), damages one copy, and erases both
 * copies again, so the board is left with no metadata. Its results are in
 * qspi_test_report for the J-Link. See tools/debug/README.md.
 */
#ifndef QSPI_TEST_H
#define QSPI_TEST_H

#include <stdint.h>

#define QSPI_TEST_SECTOR 0xFF0000u

/* The step the test reached; QSPI_TEST_PASSED if every step passed */
typedef enum {
  QSPI_TEST_NOT_RUN = 0,
  QSPI_TEST_READ_ID,
  QSPI_TEST_ERASE,
  QSPI_TEST_ERASED_CHECK,
  QSPI_TEST_PROGRAM,
  QSPI_TEST_MAPPED,
  QSPI_TEST_COMPARE,
  QSPI_TEST_META_CLEAR,    /* erase both copies; then none is valid */
  QSPI_TEST_META_FIRST,    /* store good = A; read back sequence 1 */
  QSPI_TEST_META_SECOND,   /* store pending = B; read back sequence 2 */
  QSPI_TEST_META_DAMAGED,  /* zero the newest copy's CRC; read sequence 1 */
  QSPI_TEST_META_ERASE,    /* erase both copies again */
  QSPI_TEST_PASSED,
} qspi_test_step_t;

typedef struct {
  uint32_t step;           /* qspi_test_step_t */
  uint32_t result;         /* qspi_result_t of the step that stopped it */
  uint32_t id;             /* READ ID's three bytes, first in the low byte */
  uint32_t mismatches;     /* bytes that read back wrong */
  uint32_t first_mismatch; /* offset in the sector, or 0xFFFFFFFF */
  uint32_t erase_cycles;   /* CPU cycles for the 64 KB erase */
  uint32_t program_cycles; /* CPU cycles to program 3,000 bytes */
  uint32_t meta_result;    /* boot_meta_result_t of the last metadata call */
  uint32_t meta_sequence;  /* the sequence number last read back */
} qspi_test_report_t;

/* Runs the test, assuming qspi_init() was called. Leaves the peripheral in
 * memory-mapped mode if it got that far. */
void qspi_test_run(void);

#endif /* QSPI_TEST_H */
