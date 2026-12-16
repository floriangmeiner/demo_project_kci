/*
 * test_fault_log.c: the fault record kept in backup SRAM, and decoding the
 * reset flags in RCC_CSR.
 */
#include <string.h>

#include "unity.h"
#include "fault_log.h"

static fault_log_t log_buf;

static const fault_regs_t MEMMANAGE = {
  .cfsr = 0x82u, .hfsr = 0u, .mmfar = 0x08000000u, .bfar = 0u,
};
static const fault_regs_t ESCALATED = {
  .cfsr = 0x92u, .hfsr = 0x40000000u, .mmfar = 0x2004F8D0u, .bfar = 0u,
};

void setUp(void)
{
  /* Backup SRAM after a power cycle holds whatever it powered up with */
  memset(&log_buf, 0xA5, sizeof log_buf);
}

void tearDown(void)
{
}

/* --- The record --------------------------------------------------------- */

static void test_random_contents_are_not_a_record(void)
{
  TEST_ASSERT_FALSE(fault_log_valid(&log_buf));
  memset(&log_buf, 0, sizeof log_buf);
  TEST_ASSERT_FALSE(fault_log_valid(&log_buf));
  TEST_ASSERT_FALSE(fault_log_unreported(&log_buf));
}

static void test_a_cleared_record_is_valid_and_empty(void)
{
  fault_log_clear(&log_buf);
  TEST_ASSERT_TRUE(fault_log_valid(&log_buf));
  TEST_ASSERT_EQUAL_HEX32(FAULT_LOG_MAGIC, log_buf.magic);
  TEST_ASSERT_EQUAL_UINT32(0u, log_buf.faults);
  TEST_ASSERT_FALSE(fault_log_unreported(&log_buf));
}

static void test_a_saved_fault_keeps_the_registers(void)
{
  fault_log_clear(&log_buf);
  fault_log_save(&log_buf, FAULT_SOURCE_MEMMANAGE, &MEMMANAGE);
  TEST_ASSERT_TRUE(fault_log_valid(&log_buf));
  TEST_ASSERT_TRUE(fault_log_unreported(&log_buf));
  TEST_ASSERT_EQUAL_UINT32(1u, log_buf.faults);
  TEST_ASSERT_EQUAL_UINT32(FAULT_SOURCE_MEMMANAGE, log_buf.source);
  TEST_ASSERT_EQUAL_HEX32(0x82u, log_buf.cfsr);
  TEST_ASSERT_EQUAL_HEX32(0x08000000u, log_buf.mmfar);
}

static void test_a_fault_into_a_never_written_record_starts_it(void)
{
  /* The fault handler can run before fault_log_init() */
  fault_log_save(&log_buf, FAULT_SOURCE_HARDFAULT, &ESCALATED);
  TEST_ASSERT_TRUE(fault_log_valid(&log_buf));
  TEST_ASSERT_EQUAL_UINT32(1u, log_buf.faults);
  TEST_ASSERT_EQUAL_HEX32(0x40000000u, log_buf.hfsr);
}

static void test_each_fault_counts_and_the_last_one_is_kept(void)
{
  fault_log_clear(&log_buf);
  fault_log_save(&log_buf, FAULT_SOURCE_MEMMANAGE, &MEMMANAGE);
  fault_log_mark_reported(&log_buf);
  fault_log_save(&log_buf, FAULT_SOURCE_HARDFAULT, &ESCALATED);
  TEST_ASSERT_EQUAL_UINT32(2u, log_buf.faults);
  TEST_ASSERT_EQUAL_UINT32(FAULT_SOURCE_HARDFAULT, log_buf.source);
  TEST_ASSERT_EQUAL_HEX32(0x92u, log_buf.cfsr);
  TEST_ASSERT_TRUE(fault_log_unreported(&log_buf));
}

static void test_a_reported_fault_is_logged_only_once(void)
{
  fault_log_clear(&log_buf);
  fault_log_save(&log_buf, FAULT_SOURCE_MEMMANAGE, &MEMMANAGE);
  fault_log_mark_reported(&log_buf);
  TEST_ASSERT_TRUE(fault_log_valid(&log_buf));
  TEST_ASSERT_FALSE(fault_log_unreported(&log_buf));
  /* The registers stay, for the debugger */
  TEST_ASSERT_EQUAL_HEX32(0x82u, log_buf.cfsr);
}

static void test_a_half_written_record_is_not_valid(void)
{
  /* A reset in the middle of a save leaves the check stale */
  fault_log_clear(&log_buf);
  fault_log_save(&log_buf, FAULT_SOURCE_MEMMANAGE, &MEMMANAGE);
  log_buf.cfsr = 0x400u;
  TEST_ASSERT_FALSE(fault_log_valid(&log_buf));
  TEST_ASSERT_FALSE(fault_log_unreported(&log_buf));
}

static void test_marking_an_invalid_record_changes_nothing(void)
{
  fault_log_t before = log_buf;
  fault_log_mark_reported(&log_buf);
  TEST_ASSERT_EQUAL_MEMORY(&before, &log_buf, sizeof log_buf);
}

static void test_a_watchdog_stop_keeps_the_late_threads(void)
{
  fault_log_clear(&log_buf);
  fault_log_save(&log_buf, FAULT_SOURCE_MEMMANAGE, &MEMMANAGE);
  fault_log_mark_reported(&log_buf);
  fault_log_save_watchdog(&log_buf, 0x6u);
  TEST_ASSERT_TRUE(fault_log_valid(&log_buf));
  TEST_ASSERT_TRUE(fault_log_unreported(&log_buf));
  TEST_ASSERT_EQUAL_UINT32(2u, log_buf.faults);
  TEST_ASSERT_EQUAL_UINT32(FAULT_SOURCE_WATCHDOG, log_buf.source);
  TEST_ASSERT_EQUAL_HEX32(0x6u, log_buf.late);
  /* The last fault's registers don't carry over */
  TEST_ASSERT_EQUAL_HEX32(0u, log_buf.cfsr);
  TEST_ASSERT_EQUAL_HEX32(0u, log_buf.mmfar);
  /* and a CPU fault after it clears late */
  fault_log_save(&log_buf, FAULT_SOURCE_HARDFAULT, &ESCALATED);
  TEST_ASSERT_EQUAL_HEX32(0u, log_buf.late);
  TEST_ASSERT_TRUE(fault_log_valid(&log_buf));
}

/* --- The reset reason ---------------------------------------------------- */

static void test_one_flag_gives_its_reason(void)
{
  TEST_ASSERT_EQUAL(RESET_REASON_PIN, reset_reason_from_flags(RESET_FLAG_PIN));
  TEST_ASSERT_EQUAL(RESET_REASON_BROWN_OUT,
                    reset_reason_from_flags(RESET_FLAG_BOR));
  TEST_ASSERT_EQUAL(RESET_REASON_UNKNOWN, reset_reason_from_flags(0u));
  /* RMVF and the oscillator bits below bit 24 aren't reset flags */
  TEST_ASSERT_EQUAL(RESET_REASON_UNKNOWN,
                    reset_reason_from_flags(0x01000003u));
}

static void test_the_most_specific_flag_wins(void)
{
  /* A power-on sets the brown-out and pin flags too */
  TEST_ASSERT_EQUAL(RESET_REASON_POWER_ON,
                    reset_reason_from_flags(RESET_FLAG_POR | RESET_FLAG_BOR |
                                            RESET_FLAG_PIN));
  /* A software reset pulls the reset pin */
  TEST_ASSERT_EQUAL(RESET_REASON_SOFTWARE,
                    reset_reason_from_flags(RESET_FLAG_SFT | RESET_FLAG_PIN));
  /* So does a watchdog reset */
  TEST_ASSERT_EQUAL(RESET_REASON_IWDG,
                    reset_reason_from_flags(RESET_FLAG_IWDG | RESET_FLAG_PIN));
  TEST_ASSERT_EQUAL(RESET_REASON_WWDG,
                    reset_reason_from_flags(RESET_FLAG_WWDG | RESET_FLAG_PIN));
  TEST_ASSERT_EQUAL(RESET_REASON_LOW_POWER,
                    reset_reason_from_flags(RESET_FLAG_LPWR | RESET_FLAG_SFT));
}

static void test_every_reason_has_its_own_name(void)
{
  for (int a = RESET_REASON_UNKNOWN; a <= RESET_REASON_PIN; a++) {
    for (int b = a + 1; b <= RESET_REASON_PIN; b++) {
      TEST_ASSERT_NOT_EQUAL(
          0, strcmp(reset_reason_name((reset_reason_t)a),
                    reset_reason_name((reset_reason_t)b)));
    }
  }
  TEST_ASSERT_EQUAL_STRING("independent watchdog",
                           reset_reason_name(RESET_REASON_IWDG));
}

static void test_fault_sources_have_names(void)
{
  TEST_ASSERT_EQUAL_STRING("HardFault",
                           fault_source_name(FAULT_SOURCE_HARDFAULT));
  TEST_ASSERT_EQUAL_STRING("MemManage",
                           fault_source_name(FAULT_SOURCE_MEMMANAGE));
  TEST_ASSERT_EQUAL_STRING("watchdog",
                           fault_source_name(FAULT_SOURCE_WATCHDOG));
  TEST_ASSERT_EQUAL_STRING("unknown", fault_source_name(0u));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_random_contents_are_not_a_record);
  RUN_TEST(test_a_cleared_record_is_valid_and_empty);
  RUN_TEST(test_a_saved_fault_keeps_the_registers);
  RUN_TEST(test_a_fault_into_a_never_written_record_starts_it);
  RUN_TEST(test_each_fault_counts_and_the_last_one_is_kept);
  RUN_TEST(test_a_reported_fault_is_logged_only_once);
  RUN_TEST(test_a_half_written_record_is_not_valid);
  RUN_TEST(test_marking_an_invalid_record_changes_nothing);
  RUN_TEST(test_a_watchdog_stop_keeps_the_late_threads);
  RUN_TEST(test_one_flag_gives_its_reason);
  RUN_TEST(test_the_most_specific_flag_wins);
  RUN_TEST(test_every_reason_has_its_own_name);
  RUN_TEST(test_fault_sources_have_names);
  return UNITY_END();
}
