/*
 * Host unit tests for boot/src/boot_update.c: what boot stage 2 does with
 * the update metadata at each boot, and how the application's confirm
 * changes it. The installs themselves run only on the board.
 */
#include "unity.h"
#include "boot_update.h"

#define A    BOOT_SLOT_A
#define B    BOOT_SLOT_B
#define NONE BOOT_SLOT_NONE

void setUp(void)
{
}

void tearDown(void)
{
}

static boot_meta_t meta(uint8_t good, uint8_t pending, uint8_t trial)
{
  boot_meta_t m = { 1u, good, pending, trial };
  return m;
}

static void assert_meta(uint8_t good, uint8_t pending, uint8_t trial,
                        const boot_meta_t *m)
{
  TEST_ASSERT_EQUAL_HEX8(good, m->good_slot);
  TEST_ASSERT_EQUAL_HEX8(pending, m->pending_slot);
  TEST_ASSERT_EQUAL_HEX8(trial, m->trial_slot);
}

/* --- boot_update_first() --- */

static void test_nothing_in_use_means_no_action(void)
{
  boot_meta_t m = meta(NONE, NONE, NONE);  /* as on a fresh board */
  uint8_t slot = A;
  TEST_ASSERT_EQUAL(BOOT_ACTION_NONE, boot_update_first(&m, &slot));
  TEST_ASSERT_EQUAL_HEX8(NONE, slot);
}

static void test_a_confirmed_image_means_no_action(void)
{
  boot_meta_t m = meta(B, NONE, NONE);
  uint8_t slot = A;
  TEST_ASSERT_EQUAL(BOOT_ACTION_NONE, boot_update_first(&m, &slot));
  TEST_ASSERT_EQUAL_HEX8(NONE, slot);
}

static void test_a_pending_slot_is_installed(void)
{
  boot_meta_t m = meta(A, B, NONE);
  uint8_t slot = NONE;
  TEST_ASSERT_EQUAL(BOOT_ACTION_INSTALL, boot_update_first(&m, &slot));
  TEST_ASSERT_EQUAL_HEX8(B, slot);
}

static void test_a_pending_slot_comes_before_a_rollback(void)
{
  boot_meta_t m = meta(A, B, B);
  uint8_t slot = NONE;
  TEST_ASSERT_EQUAL(BOOT_ACTION_INSTALL, boot_update_first(&m, &slot));
  TEST_ASSERT_EQUAL_HEX8(B, slot);
}

static void test_an_unconfirmed_trial_rolls_back_to_the_good_slot(void)
{
  boot_meta_t m = meta(A, NONE, B);
  uint8_t slot = NONE;
  TEST_ASSERT_EQUAL(BOOT_ACTION_ROLLBACK, boot_update_first(&m, &slot));
  TEST_ASSERT_EQUAL_HEX8(A, slot);
}

static void test_a_trial_without_a_good_slot_keeps_running(void)
{
  boot_meta_t m = meta(NONE, NONE, B);
  uint8_t slot = A;
  TEST_ASSERT_EQUAL(BOOT_ACTION_NONE, boot_update_first(&m, &slot));
  TEST_ASSERT_EQUAL_HEX8(NONE, slot);
}

static void test_a_trial_of_the_good_slot_does_not_roll_back_to_itself(void)
{
  boot_meta_t m = meta(B, NONE, B);
  uint8_t slot = A;
  TEST_ASSERT_EQUAL(BOOT_ACTION_NONE, boot_update_first(&m, &slot));
  TEST_ASSERT_EQUAL_HEX8(NONE, slot);
}

/* --- boot_update_restore_slot() --- */

static void test_a_refused_internal_copy_is_restored_from_the_good_slot(void)
{
  boot_meta_t m = meta(A, NONE, B);
  TEST_ASSERT_EQUAL_HEX8(A, boot_update_restore_slot(&m));
}

static void test_no_good_slot_means_nothing_to_restore(void)
{
  boot_meta_t m = meta(NONE, NONE, B);
  TEST_ASSERT_EQUAL_HEX8(NONE, boot_update_restore_slot(&m));
}

/* --- boot_update_record() --- */

static void test_an_install_puts_the_slot_on_trial(void)
{
  boot_meta_t m = meta(A, B, NONE);
  TEST_ASSERT_TRUE(boot_update_record(&m, BOOT_ACTION_INSTALL, B, true));
  assert_meta(A, NONE, B, &m);
}

static void test_a_refused_install_only_clears_pending(void)
{
  boot_meta_t m = meta(A, B, NONE);
  TEST_ASSERT_TRUE(boot_update_record(&m, BOOT_ACTION_INSTALL, B, false));
  assert_meta(A, NONE, NONE, &m);
}

static void test_a_refused_install_keeps_an_earlier_trial(void)
{
  boot_meta_t m = meta(NONE, A, B);
  TEST_ASSERT_TRUE(boot_update_record(&m, BOOT_ACTION_INSTALL, A, false));
  assert_meta(NONE, NONE, B, &m);
}

static void test_a_rollback_ends_the_trial(void)
{
  boot_meta_t m = meta(A, NONE, B);
  TEST_ASSERT_TRUE(boot_update_record(&m, BOOT_ACTION_ROLLBACK, A, true));
  assert_meta(A, NONE, NONE, &m);
}

static void test_a_failed_rollback_changes_nothing(void)
{
  boot_meta_t m = meta(A, NONE, B);
  TEST_ASSERT_FALSE(boot_update_record(&m, BOOT_ACTION_ROLLBACK, A, false));
  assert_meta(A, NONE, B, &m);
}

static void test_a_restore_ends_any_trial(void)
{
  boot_meta_t m = meta(A, NONE, B);
  TEST_ASSERT_TRUE(boot_update_record(&m, BOOT_ACTION_RESTORE, A, true));
  assert_meta(A, NONE, NONE, &m);
}

static void test_a_restore_without_a_trial_needs_no_write(void)
{
  boot_meta_t m = meta(A, NONE, NONE);
  TEST_ASSERT_FALSE(boot_update_record(&m, BOOT_ACTION_RESTORE, A, true));
  assert_meta(A, NONE, NONE, &m);
}

static void test_no_action_changes_nothing(void)
{
  boot_meta_t m = meta(A, NONE, B);
  TEST_ASSERT_FALSE(boot_update_record(&m, BOOT_ACTION_NONE, NONE, true));
  assert_meta(A, NONE, B, &m);
}

/* --- boot_update_confirm() --- */

static void test_a_confirm_makes_the_trial_slot_good(void)
{
  boot_meta_t m = meta(A, NONE, B);
  TEST_ASSERT_TRUE(boot_update_confirm(&m));
  assert_meta(B, NONE, NONE, &m);
}

static void test_a_confirm_without_a_trial_needs_no_write(void)
{
  boot_meta_t m = meta(B, NONE, NONE);
  TEST_ASSERT_FALSE(boot_update_confirm(&m));
  assert_meta(B, NONE, NONE, &m);
}

/* --- Whole updates, boot by boot --- */

static void test_an_update_that_confirms_becomes_the_good_slot(void)
{
  boot_meta_t m = meta(A, B, NONE);
  uint8_t slot;
  /* Boot 1: install B, then the application confirms */
  TEST_ASSERT_EQUAL(BOOT_ACTION_INSTALL, boot_update_first(&m, &slot));
  boot_update_record(&m, BOOT_ACTION_INSTALL, slot, true);
  TEST_ASSERT_TRUE(boot_update_confirm(&m));
  /* Boot 2: nothing to do */
  TEST_ASSERT_EQUAL(BOOT_ACTION_NONE, boot_update_first(&m, &slot));
  assert_meta(B, NONE, NONE, &m);
}

static void test_an_update_that_never_confirms_is_rolled_back(void)
{
  boot_meta_t m = meta(A, B, NONE);
  uint8_t slot;
  /* Boot 1: install B; the application resets without confirming */
  TEST_ASSERT_EQUAL(BOOT_ACTION_INSTALL, boot_update_first(&m, &slot));
  boot_update_record(&m, BOOT_ACTION_INSTALL, slot, true);
  /* Boot 2: roll back to A */
  TEST_ASSERT_EQUAL(BOOT_ACTION_ROLLBACK, boot_update_first(&m, &slot));
  TEST_ASSERT_EQUAL_HEX8(A, slot);
  boot_update_record(&m, BOOT_ACTION_ROLLBACK, slot, true);
  /* Boot 3: A runs as before */
  TEST_ASSERT_EQUAL(BOOT_ACTION_NONE, boot_update_first(&m, &slot));
  assert_meta(A, NONE, NONE, &m);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_nothing_in_use_means_no_action);
  RUN_TEST(test_a_confirmed_image_means_no_action);
  RUN_TEST(test_a_pending_slot_is_installed);
  RUN_TEST(test_a_pending_slot_comes_before_a_rollback);
  RUN_TEST(test_an_unconfirmed_trial_rolls_back_to_the_good_slot);
  RUN_TEST(test_a_trial_without_a_good_slot_keeps_running);
  RUN_TEST(test_a_trial_of_the_good_slot_does_not_roll_back_to_itself);
  RUN_TEST(test_a_refused_internal_copy_is_restored_from_the_good_slot);
  RUN_TEST(test_no_good_slot_means_nothing_to_restore);
  RUN_TEST(test_an_install_puts_the_slot_on_trial);
  RUN_TEST(test_a_refused_install_only_clears_pending);
  RUN_TEST(test_a_refused_install_keeps_an_earlier_trial);
  RUN_TEST(test_a_rollback_ends_the_trial);
  RUN_TEST(test_a_failed_rollback_changes_nothing);
  RUN_TEST(test_a_restore_ends_any_trial);
  RUN_TEST(test_a_restore_without_a_trial_needs_no_write);
  RUN_TEST(test_no_action_changes_nothing);
  RUN_TEST(test_a_confirm_makes_the_trial_slot_good);
  RUN_TEST(test_a_confirm_without_a_trial_needs_no_write);
  RUN_TEST(test_an_update_that_confirms_becomes_the_good_slot);
  RUN_TEST(test_an_update_that_never_confirms_is_rolled_back);
  return UNITY_END();
}
