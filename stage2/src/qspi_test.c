/*
 * qspi_test.c: boot stage 2's QSPI flash self-test. See qspi_test.h.
 */
#include "qspi_test.h"

#include "boot_meta.h"
#include "boot_qspi.h"
#include "stm32f7xx.h"

/* Starts mid-page and crosses 12 page boundaries, to test the split */
#define PATTERN_OFFSET 100u
#define PATTERN_LENGTH 3000u
#define CHECKED_LENGTH 4096u

__attribute__((used)) qspi_test_report_t qspi_test_report;

static uint8_t pattern[PATTERN_LENGTH];

static uint8_t pattern_byte(uint32_t i)
{
  return (uint8_t)(i ^ (i >> 8) ^ 0x5Au);
}

/* What the first CHECKED_LENGTH bytes of the sector should hold */
static uint8_t expected(uint32_t offset)
{
  if (offset >= PATTERN_OFFSET && offset < PATTERN_OFFSET + PATTERN_LENGTH) {
    return pattern_byte(offset - PATTERN_OFFSET);
  }
  return 0xFFu;
}

static bool stop(qspi_test_step_t step, qspi_result_t result)
{
  qspi_test_report.step = step;
  qspi_test_report.result = result;
  return result != QSPI_OK;
}

/* Loads the metadata and checks what it should say */
static bool meta_is(qspi_test_step_t step, boot_meta_result_t want,
                    uint32_t sequence, uint8_t good, uint8_t pending)
{
  boot_meta_t m;
  qspi_test_report.step = step;
  boot_meta_result_t res = boot_meta_load(&m);
  qspi_test_report.meta_result = res;
  qspi_test_report.meta_sequence = m.sequence;
  return res == want && m.sequence == sequence && m.good_slot == good &&
         m.pending_slot == pending;
}

static bool meta_erase(qspi_test_step_t step)
{
  qspi_test_report.step = step;
  return !stop(step, qspi_erase_sector(QSPI_META_1)) &&
         !stop(step, qspi_erase_sector(QSPI_META_2));
}

/* The metadata's two copies on the board; see qspi_test.h */
static bool meta_test(void)
{
  if (!meta_erase(QSPI_TEST_META_CLEAR) ||
      !meta_is(QSPI_TEST_META_CLEAR, BOOT_META_EMPTY, 0u, BOOT_SLOT_NONE,
               BOOT_SLOT_NONE)) {
    return false;
  }

  boot_meta_t m;
  boot_meta_default(&m);
  m.good_slot = BOOT_SLOT_A;
  qspi_test_report.step = QSPI_TEST_META_FIRST;
  if (boot_meta_store(&m) != BOOT_META_OK ||
      !meta_is(QSPI_TEST_META_FIRST, BOOT_META_OK, 1u, BOOT_SLOT_A,
               BOOT_SLOT_NONE)) {
    return false;
  }

  m.pending_slot = BOOT_SLOT_B;
  qspi_test_report.step = QSPI_TEST_META_SECOND;
  if (boot_meta_store(&m) != BOOT_META_OK ||
      !meta_is(QSPI_TEST_META_SECOND, BOOT_META_OK, 2u, BOOT_SLOT_A,
               BOOT_SLOT_B)) {
    return false;
  }

  /* Sequence 2 went to copy 2. Zeroing its CRC, as a cut write might
   * leave it, must bring back copy 1. */
  static const uint8_t zeros[4] = {0};
  qspi_test_report.step = QSPI_TEST_META_DAMAGED;
  if (stop(QSPI_TEST_META_DAMAGED,
           qspi_program(QSPI_META_2 + 16u, zeros, sizeof zeros)) ||
      !meta_is(QSPI_TEST_META_DAMAGED, BOOT_META_OK, 1u, BOOT_SLOT_A,
               BOOT_SLOT_NONE)) {
    return false;
  }

  return meta_erase(QSPI_TEST_META_ERASE);
}

void qspi_test_run(void)
{
  qspi_test_report_t *r = &qspi_test_report;
  r->first_mismatch = 0xFFFFFFFFu;

  uint8_t id[3] = {0};
  qspi_result_t res = qspi_read_id(id);
  r->id = id[0] | ((uint32_t)id[1] << 8) | ((uint32_t)id[2] << 16);
  if (stop(QSPI_TEST_READ_ID, res)) {
    return;
  }

  uint32_t start = DWT->CYCCNT;
  res = qspi_erase_sector(QSPI_TEST_SECTOR);
  r->erase_cycles = DWT->CYCCNT - start;
  if (stop(QSPI_TEST_ERASE, res)) {
    return;
  }

  uint8_t page[QSPI_PAGE_SIZE];
  res = qspi_read(QSPI_TEST_SECTOR, page, sizeof page);
  if (stop(QSPI_TEST_ERASED_CHECK, res)) {
    return;
  }
  for (uint32_t i = 0; i < sizeof page; i++) {
    if (page[i] != 0xFFu) {
      r->mismatches++;
    }
  }
  if (r->mismatches != 0u) {
    return;
  }

  for (uint32_t i = 0; i < PATTERN_LENGTH; i++) {
    pattern[i] = pattern_byte(i);
  }
  start = DWT->CYCCNT;
  res = qspi_program(QSPI_TEST_SECTOR + PATTERN_OFFSET, pattern,
                     PATTERN_LENGTH);
  r->program_cycles = DWT->CYCCNT - start;
  if (stop(QSPI_TEST_PROGRAM, res)) {
    return;
  }

  res = qspi_memory_mapped();
  if (stop(QSPI_TEST_MAPPED, res)) {
    return;
  }
  const volatile uint8_t *mapped =
      (const volatile uint8_t *)(QSPI_MAPPED_BASE + QSPI_TEST_SECTOR);
  qspi_test_report.step = QSPI_TEST_COMPARE;
  for (uint32_t i = 0; i < CHECKED_LENGTH; i++) {
    if (mapped[i] != expected(i)) {
      if (r->mismatches == 0u) {
        r->first_mismatch = i;
      }
      r->mismatches++;
    }
  }
  if (r->mismatches == 0u && meta_test()) {
    qspi_test_report.step = QSPI_TEST_PASSED;
  }
}
