/*
 * Host unit tests for boot/src/boot_flash.c: the STM32F746's internal flash
 * sectors, which decide what an install erases. The erases and writes in
 * boot_flash_hw.c run only on the board.
 */
#include "unity.h"
#include "boot_flash.h"

/* The application's image, as in mk/layout.mk */
#define APP_IMAGE_START 0x08040000u

void setUp(void)
{
}

void tearDown(void)
{
}

static void test_sectors_start_where_rm0385_puts_them(void)
{
  static const uint32_t starts[] = {
    0x08000000u, 0x08008000u, 0x08010000u, 0x08018000u,
    0x08020000u, 0x08040000u, 0x08080000u, 0x080C0000u, 0x08100000u,
  };
  for (uint32_t s = 0; s <= BOOT_FLASH_SECTORS; s++) {
    TEST_ASSERT_EQUAL_HEX32(starts[s], boot_flash_sector_start(s));
  }
}

static void test_each_sector_holds_its_first_and_last_byte(void)
{
  for (uint32_t s = 0; s < BOOT_FLASH_SECTORS; s++) {
    TEST_ASSERT_EQUAL_UINT32(s, boot_flash_sector_of(boot_flash_sector_start(s)));
    TEST_ASSERT_EQUAL_UINT32(
        s, boot_flash_sector_of(boot_flash_sector_start(s + 1u) - 1u));
  }
}

static void test_addresses_outside_the_flash_have_no_sector(void)
{
  TEST_ASSERT_EQUAL_UINT32(BOOT_FLASH_SECTORS,
                           boot_flash_sector_of(0x07FFFFFFu));
  TEST_ASSERT_EQUAL_UINT32(BOOT_FLASH_SECTORS,
                           boot_flash_sector_of(0x08100000u));
  TEST_ASSERT_EQUAL_UINT32(BOOT_FLASH_SECTORS,
                           boot_flash_sector_of(0x90000000u));
}

static void test_a_small_application_needs_only_sector_5(void)
{
  uint32_t first = 0, last = 0;
  /* Today's image: 131,936 bytes */
  TEST_ASSERT_TRUE(boot_flash_sectors_for(APP_IMAGE_START, 131936u, &first,
                                          &last));
  TEST_ASSERT_EQUAL_UINT32(5, first);
  TEST_ASSERT_EQUAL_UINT32(5, last);
}

static void test_one_byte_past_a_sector_needs_the_next(void)
{
  uint32_t first = 0, last = 0;
  TEST_ASSERT_TRUE(boot_flash_sectors_for(APP_IMAGE_START, 262144u, &first,
                                          &last));
  TEST_ASSERT_EQUAL_UINT32(5, last);
  TEST_ASSERT_TRUE(boot_flash_sectors_for(APP_IMAGE_START, 262145u, &first,
                                          &last));
  TEST_ASSERT_EQUAL_UINT32(6, last);
}

static void test_a_full_application_region_is_sectors_5_to_7(void)
{
  uint32_t first = 0, last = 0;
  TEST_ASSERT_TRUE(boot_flash_sectors_for(APP_IMAGE_START, 786432u, &first,
                                          &last));
  TEST_ASSERT_EQUAL_UINT32(5, first);
  TEST_ASSERT_EQUAL_UINT32(7, last);
}

static void test_an_install_can_never_reach_the_stages_or_the_counter(void)
{
  /* Anything starting at the application's image begins at sector 5, so
   * boot stage 1 (0 and 1), the counter (3) and boot stage 2 (4) are
   * never erased */
  uint32_t first = 0, last = 0;
  for (uint32_t length = 1u; length <= 786432u; length += 4093u) {
    TEST_ASSERT_TRUE(boot_flash_sectors_for(APP_IMAGE_START, length, &first,
                                            &last));
    TEST_ASSERT_EQUAL_UINT32(5, first);
  }
}

static void test_ranges_past_the_flash_are_refused(void)
{
  uint32_t first = 0, last = 0;
  TEST_ASSERT_FALSE(boot_flash_sectors_for(APP_IMAGE_START, 786433u, &first,
                                           &last));
  TEST_ASSERT_FALSE(boot_flash_sectors_for(APP_IMAGE_START, 0xFFFFFFFFu,
                                           &first, &last));
  TEST_ASSERT_FALSE(boot_flash_sectors_for(0x90000000u, 4u, &first, &last));
  TEST_ASSERT_FALSE(boot_flash_sectors_for(0x07FFFFFCu, 8u, &first, &last));
}

static void test_an_empty_range_is_refused(void)
{
  uint32_t first = 0, last = 0;
  TEST_ASSERT_FALSE(boot_flash_sectors_for(APP_IMAGE_START, 0u, &first,
                                           &last));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_sectors_start_where_rm0385_puts_them);
  RUN_TEST(test_each_sector_holds_its_first_and_last_byte);
  RUN_TEST(test_addresses_outside_the_flash_have_no_sector);
  RUN_TEST(test_a_small_application_needs_only_sector_5);
  RUN_TEST(test_one_byte_past_a_sector_needs_the_next);
  RUN_TEST(test_a_full_application_region_is_sectors_5_to_7);
  RUN_TEST(test_an_install_can_never_reach_the_stages_or_the_counter);
  RUN_TEST(test_ranges_past_the_flash_are_refused);
  RUN_TEST(test_an_empty_range_is_refused);
  return UNITY_END();
}
