/*
 * Host unit tests for boot/src/boot_vectors.c: the vector table check both
 * stages run before jumping.
 */
#include "unity.h"
#include "boot_vectors.h"

/* The application's place, as in mk/layout.mk */
#define CODE_START  0x08040200u
#define CODE_LENGTH 785856u

/* What the application's linker script gives: the top of RAM, and a reset
 * handler somewhere in its code */
#define GOOD_SP    BOOT_RAM_END
#define GOOD_RESET (CODE_START + 0x1235u)

void setUp(void) {}
void tearDown(void) {}

static bool ok(uint32_t sp, uint32_t reset)
{
  return boot_vectors_ok(sp, reset, CODE_START, CODE_LENGTH);
}

static void test_a_linked_program_passes(void)
{
  TEST_ASSERT_TRUE(ok(GOOD_SP, GOOD_RESET));
}

static void test_erased_flash_fails(void)
{
  TEST_ASSERT_FALSE(ok(0xFFFFFFFFu, 0xFFFFFFFFu));
  TEST_ASSERT_FALSE(ok(GOOD_SP, 0xFFFFFFFFu));
  TEST_ASSERT_FALSE(ok(0xFFFFFFFFu, GOOD_RESET));
}

static void test_zeroed_flash_fails(void)
{
  TEST_ASSERT_FALSE(ok(0u, 0u));
}

static void test_stack_pointer_must_be_in_ram(void)
{
  TEST_ASSERT_FALSE(ok(BOOT_RAM_START, GOOD_RESET));
  TEST_ASSERT_TRUE(ok(BOOT_RAM_START + 4u, GOOD_RESET));
  TEST_ASSERT_FALSE(ok(BOOT_RAM_END + 4u, GOOD_RESET));
  TEST_ASSERT_FALSE(ok(0x08040000u, GOOD_RESET));
}

static void test_stack_pointer_must_be_word_aligned(void)
{
  TEST_ASSERT_FALSE(ok(GOOD_SP - 2u, GOOD_RESET));
  TEST_ASSERT_FALSE(ok(GOOD_SP - 1u, GOOD_RESET));
}

static void test_reset_handler_needs_the_thumb_bit(void)
{
  TEST_ASSERT_FALSE(ok(GOOD_SP, GOOD_RESET & ~1u));
}

static void test_reset_handler_must_be_inside_the_program(void)
{
  /* Its vector table's first two words aren't code */
  TEST_ASSERT_FALSE(ok(GOOD_SP, CODE_START + 1u));
  TEST_ASSERT_FALSE(ok(GOOD_SP, CODE_START + 5u));
  TEST_ASSERT_TRUE(ok(GOOD_SP, CODE_START + 9u));

  /* Before it: boot stage 2's sector, or the image header */
  TEST_ASSERT_FALSE(ok(GOOD_SP, 0x08020201u));
  TEST_ASSERT_FALSE(ok(GOOD_SP, CODE_START - 1u));

  /* After it: the last byte is in, one past it isn't */
  TEST_ASSERT_TRUE(ok(GOOD_SP, CODE_START + CODE_LENGTH - 1u));
  TEST_ASSERT_FALSE(ok(GOOD_SP, CODE_START + CODE_LENGTH + 1u));
}

static void test_a_program_at_the_top_of_memory_cant_wrap(void)
{
  TEST_ASSERT_FALSE(
      boot_vectors_ok(GOOD_SP, 0x00000101u, 0xFFFFFF00u, 0x200u));
  TEST_ASSERT_TRUE(
      boot_vectors_ok(GOOD_SP, 0xFFFFFF41u, 0xFFFFFF00u, 0x100u));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_a_linked_program_passes);
  RUN_TEST(test_erased_flash_fails);
  RUN_TEST(test_zeroed_flash_fails);
  RUN_TEST(test_stack_pointer_must_be_in_ram);
  RUN_TEST(test_stack_pointer_must_be_word_aligned);
  RUN_TEST(test_reset_handler_needs_the_thumb_bit);
  RUN_TEST(test_reset_handler_must_be_inside_the_program);
  RUN_TEST(test_a_program_at_the_top_of_memory_cant_wrap);
  return UNITY_END();
}
