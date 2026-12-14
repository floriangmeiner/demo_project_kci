/*
 * Host unit tests for boot/src/boot_counter.c: reading the version
 * counter's records. The flash writes in boot_counter_flash.c run only on
 * the board.
 *
 * Records hold versions inverted, so erased flash (0xFFFFFFFF) is
 * version 0.
 */
#include "unity.h"
#include "boot_counter.h"

#define COUNT 8u
#define E BOOT_COUNTER_ERASED

static uint32_t records[COUNT];

void setUp(void)
{
  for (uint32_t i = 0; i < COUNT; i++) {
    records[i] = E;
  }
}

void tearDown(void)
{
}

/* --- The value ------------------------------------------------------------- */

static void test_an_erased_sector_is_zero(void)
{
  TEST_ASSERT_EQUAL_UINT32(0, boot_counter_value(records, COUNT));
}

static void test_one_record_is_its_version(void)
{
  records[0] = ~3u;
  TEST_ASSERT_EQUAL_UINT32(3, boot_counter_value(records, COUNT));
}

static void test_the_highest_record_wins(void)
{
  records[0] = ~2u;
  records[1] = ~9u;
  records[2] = ~5u;  /* written later, but lower: can't lower the counter */
  TEST_ASSERT_EQUAL_UINT32(9, boot_counter_value(records, COUNT));
}

static void test_an_erased_record_in_the_middle_is_ignored(void)
{
  records[0] = ~4u;
  records[2] = ~6u;
  TEST_ASSERT_EQUAL_UINT32(6, boot_counter_value(records, COUNT));
}

static void test_the_highest_version_is_kept(void)
{
  records[COUNT - 1u] = ~0xFFFFFFFEu;
  TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFEu, boot_counter_value(records, COUNT));
}

static void test_zeroed_flash_is_the_highest_counter(void)
{
  /* A sector holding something else, such as old code, can read as a high
   * counter and refuse every image; make counter-reset clears it */
  records[0] = 0u;
  TEST_ASSERT_EQUAL_UINT32(0xFFFFFFFFu, boot_counter_value(records, COUNT));
}

/* --- The next free record ---------------------------------------------- */

static void test_an_erased_sector_starts_at_zero(void)
{
  TEST_ASSERT_EQUAL_UINT32(0, boot_counter_next_free(records, COUNT));
}

static void test_the_next_record_follows_the_last_written(void)
{
  records[0] = ~1u;
  records[1] = ~2u;
  TEST_ASSERT_EQUAL_UINT32(2, boot_counter_next_free(records, COUNT));
}

static void test_a_gap_before_the_last_written_isnt_reused(void)
{
  records[0] = ~1u;
  records[3] = ~2u;
  TEST_ASSERT_EQUAL_UINT32(4, boot_counter_next_free(records, COUNT));
}

static void test_a_full_sector_returns_the_count(void)
{
  for (uint32_t i = 0; i < COUNT; i++) {
    records[i] = ~(i + 1u);
  }
  TEST_ASSERT_EQUAL_UINT32(COUNT, boot_counter_next_free(records, COUNT));
}

static void test_a_used_last_record_is_full(void)
{
  records[COUNT - 1u] = ~1u;
  TEST_ASSERT_EQUAL_UINT32(COUNT, boot_counter_next_free(records, COUNT));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_an_erased_sector_is_zero);
  RUN_TEST(test_one_record_is_its_version);
  RUN_TEST(test_the_highest_record_wins);
  RUN_TEST(test_an_erased_record_in_the_middle_is_ignored);
  RUN_TEST(test_the_highest_version_is_kept);
  RUN_TEST(test_zeroed_flash_is_the_highest_counter);
  RUN_TEST(test_an_erased_sector_starts_at_zero);
  RUN_TEST(test_the_next_record_follows_the_last_written);
  RUN_TEST(test_a_gap_before_the_last_written_isnt_reused);
  RUN_TEST(test_a_full_sector_returns_the_count);
  RUN_TEST(test_a_used_last_record_is_full);
  return UNITY_END();
}
