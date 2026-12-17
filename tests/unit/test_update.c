/*
 * Host unit tests for app/src/update.c: which slot an update writes, when
 * Update and Install are refused, and how a transfer is accounted for.
 */
#include "unity.h"
#include "update.h"

void setUp(void) {}
void tearDown(void) {}

static boot_meta_t meta(uint8_t good, uint8_t pending, uint8_t trial)
{
  return (boot_meta_t){ .sequence = 1u, .good_slot = good,
                        .pending_slot = pending, .trial_slot = trial };
}

/* An update of length bytes with good A, so it writes B, made READY */
static update_t ready(uint32_t length)
{
  update_t u = { 0 };
  boot_meta_t m = meta(BOOT_SLOT_A, BOOT_SLOT_NONE, BOOT_SLOT_NONE);
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_ACCEPTED, update_begin(&u, length, &m));
  uint32_t offset;
  while (update_erase_next(&u, &offset)) {
    update_erased(&u);
  }
  u.phase = UPDATE_READY;
  return u;
}

static update_t receiving(uint32_t length)
{
  update_t u = ready(length);
  TEST_ASSERT_TRUE(update_open(&u, "octet", true));
  return u;
}

/* --- Which slot --------------------------------------------------------- */

static void test_writes_the_slot_that_isnt_good(void)
{
  boot_meta_t a = meta(BOOT_SLOT_A, BOOT_SLOT_NONE, BOOT_SLOT_NONE);
  boot_meta_t b = meta(BOOT_SLOT_B, BOOT_SLOT_NONE, BOOT_SLOT_NONE);
  TEST_ASSERT_EQUAL_HEX8(BOOT_SLOT_B, update_target_slot(&a));
  TEST_ASSERT_EQUAL_HEX8(BOOT_SLOT_A, update_target_slot(&b));
}

static void test_writes_a_with_no_good_slot(void)
{
  boot_meta_t m = meta(BOOT_SLOT_NONE, BOOT_SLOT_NONE, BOOT_SLOT_NONE);
  TEST_ASSERT_EQUAL_HEX8(BOOT_SLOT_A, update_target_slot(&m));
}

static void test_no_slot_while_one_is_on_trial(void)
{
  /* B is running, unconfirmed: writing "the slot that isn't good" would
   * erase it */
  boot_meta_t m = meta(BOOT_SLOT_A, BOOT_SLOT_NONE, BOOT_SLOT_B);
  TEST_ASSERT_EQUAL_HEX8(BOOT_SLOT_NONE, update_target_slot(&m));
}

/* --- Update ------------------------------------------------------------- */

static void test_update_starts_erasing(void)
{
  update_t u = { 0 };
  boot_meta_t m = meta(BOOT_SLOT_B, BOOT_SLOT_NONE, BOOT_SLOT_NONE);
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_ACCEPTED, update_begin(&u, 1000u, &m));
  TEST_ASSERT_EQUAL_INT(UPDATE_ERASING, u.phase);
  TEST_ASSERT_EQUAL_HEX8(BOOT_SLOT_A, u.slot);
  TEST_ASSERT_EQUAL_UINT32(1000u, u.length);
  TEST_ASSERT_EQUAL_UINT32(0u, u.received);
}

static void test_update_is_refused_while_on_trial(void)
{
  update_t u = { 0 };
  boot_meta_t m = meta(BOOT_SLOT_A, BOOT_SLOT_NONE, BOOT_SLOT_B);
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_REFUSED, update_begin(&u, 1000u, &m));
  TEST_ASSERT_EQUAL_INT(UPDATE_IDLE, u.phase);
}

static void test_update_is_refused_while_one_runs(void)
{
  boot_meta_t m = meta(BOOT_SLOT_A, BOOT_SLOT_NONE, BOOT_SLOT_NONE);
  static const update_phase_t BUSY[] = { UPDATE_ERASING, UPDATE_READY,
                                         UPDATE_RECEIVING, UPDATE_CLOSED };
  for (size_t i = 0; i < sizeof(BUSY) / sizeof(BUSY[0]); i++) {
    update_t u = receiving(5000u);
    u.phase = BUSY[i];
    update_t before = u;
    TEST_ASSERT_EQUAL_INT(PKT_RESULT_REFUSED, update_begin(&u, 1000u, &m));
    TEST_ASSERT_EQUAL_MEMORY(&before, &u, sizeof(u));
  }
}

static void test_update_replaces_an_image_not_installed(void)
{
  update_t u = receiving(100u);
  uint32_t offset;
  TEST_ASSERT_TRUE(update_write(&u, 100u, &offset));
  update_close(&u);
  u.phase = UPDATE_RECEIVED;
  boot_meta_t m = meta(BOOT_SLOT_A, BOOT_SLOT_NONE, BOOT_SLOT_NONE);
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_ACCEPTED, update_begin(&u, 2000u, &m));
  TEST_ASSERT_EQUAL_INT(UPDATE_ERASING, u.phase);
  TEST_ASSERT_EQUAL_UINT32(0u, u.received);
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_REFUSED,
                        update_install_check(&u, BOOT_SLOT_B));
}

static void test_update_length_is_checked_again(void)
{
  update_t u = { 0 };
  boot_meta_t m = meta(BOOT_SLOT_A, BOOT_SLOT_NONE, BOOT_SLOT_NONE);
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_BAD_VALUE, update_begin(&u, 0u, &m));
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_BAD_VALUE,
                        update_begin(&u, PKT_UPDATE_MAX_BYTES + 1u, &m));
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_ACCEPTED,
                        update_begin(&u, PKT_UPDATE_MAX_BYTES, &m));
}

/* --- Erase -------------------------------------------------------------- */

static uint32_t count_erases(uint32_t length)
{
  update_t u = { 0 };
  boot_meta_t m = meta(BOOT_SLOT_A, BOOT_SLOT_NONE, BOOT_SLOT_NONE);
  update_begin(&u, length, &m);
  uint32_t n = 0u;
  uint32_t offset;
  while (update_erase_next(&u, &offset)) {
    TEST_ASSERT_EQUAL_UINT32(n * UPDATE_ERASE_SIZE, offset);
    update_erased(&u);
    n++;
  }
  return n;
}

static void test_erases_just_enough_subsectors(void)
{
  TEST_ASSERT_EQUAL_UINT32(1u, count_erases(1u));
  TEST_ASSERT_EQUAL_UINT32(1u, count_erases(UPDATE_ERASE_SIZE));
  TEST_ASSERT_EQUAL_UINT32(2u, count_erases(UPDATE_ERASE_SIZE + 1u));
  TEST_ASSERT_EQUAL_UINT32(34u, count_erases(137096u));
  TEST_ASSERT_EQUAL_UINT32(256u, count_erases(PKT_UPDATE_MAX_BYTES));
}

static void test_no_erase_unless_erasing(void)
{
  update_t u = ready(100u);
  uint32_t offset;
  TEST_ASSERT_FALSE(update_erase_next(&u, &offset));
}

/* --- TFTP open ---------------------------------------------------------- */

static void test_open_accepts_an_octet_write_when_ready(void)
{
  update_t u = ready(100u);
  TEST_ASSERT_TRUE(update_open(&u, "octet", true));
  TEST_ASSERT_EQUAL_INT(UPDATE_RECEIVING, u.phase);
}

static void test_open_ignores_the_case_of_the_mode(void)
{
  update_t u = ready(100u);
  TEST_ASSERT_TRUE(update_open(&u, "OcTeT", true));
}

static void test_open_refuses_reads_and_other_modes(void)
{
  update_t u = ready(100u);
  TEST_ASSERT_FALSE(update_open(&u, "octet", false));
  TEST_ASSERT_FALSE(update_open(&u, "netascii", true));
  TEST_ASSERT_FALSE(update_open(&u, "mail", true));
  TEST_ASSERT_FALSE(update_open(&u, "", true));
  TEST_ASSERT_EQUAL_INT(UPDATE_READY, u.phase);
}

/* The update gate: with no Update first, the server is off; and even if a
 * request reached the callback, it's refused */
static void test_open_refuses_unless_ready(void)
{
  static const update_phase_t NOT_READY[] = {
    UPDATE_IDLE, UPDATE_ERASING, UPDATE_RECEIVING, UPDATE_CLOSED,
    UPDATE_RECEIVED };
  for (size_t i = 0; i < sizeof(NOT_READY) / sizeof(NOT_READY[0]); i++) {
    update_t u = ready(100u);
    u.phase = NOT_READY[i];
    TEST_ASSERT_FALSE(update_open(&u, "octet", true));
    TEST_ASSERT_EQUAL_INT(NOT_READY[i], u.phase);
  }
}

/* --- TFTP write and close ----------------------------------------------- */

static void test_blocks_go_one_after_another(void)
{
  update_t u = receiving(1200u);
  uint32_t offset;
  TEST_ASSERT_TRUE(update_write(&u, 512u, &offset));
  TEST_ASSERT_EQUAL_UINT32(0u, offset);
  TEST_ASSERT_TRUE(update_write(&u, 512u, &offset));
  TEST_ASSERT_EQUAL_UINT32(512u, offset);
  TEST_ASSERT_TRUE(update_write(&u, 176u, &offset));
  TEST_ASSERT_EQUAL_UINT32(1024u, offset);
  update_close(&u);
  TEST_ASSERT_EQUAL_INT(UPDATE_CLOSED, u.phase);
  TEST_ASSERT_EQUAL_INT(PKT_UPDATE_RECEIVED, update_outcome(&u));
}

static void test_empty_last_block_ends_a_multiple_of_512(void)
{
  update_t u = receiving(1024u);
  uint32_t offset;
  TEST_ASSERT_TRUE(update_write(&u, 512u, &offset));
  TEST_ASSERT_TRUE(update_write(&u, 512u, &offset));
  TEST_ASSERT_TRUE(update_write(&u, 0u, &offset));
  update_close(&u);
  TEST_ASSERT_EQUAL_INT(PKT_UPDATE_RECEIVED, update_outcome(&u));
}

static void test_a_block_past_the_length_is_refused(void)
{
  update_t u = receiving(600u);
  uint32_t offset = 0xDEADu;
  TEST_ASSERT_TRUE(update_write(&u, 512u, &offset));
  TEST_ASSERT_FALSE(update_write(&u, 512u, &offset));
  TEST_ASSERT_EQUAL_UINT32(512u, u.received);   /* nothing counted */
  update_close(&u);
  TEST_ASSERT_EQUAL_INT(PKT_UPDATE_TOO_LONG, update_outcome(&u));
}

static void test_a_short_transfer_is_incomplete(void)
{
  update_t u = receiving(2000u);
  uint32_t offset;
  TEST_ASSERT_TRUE(update_write(&u, 512u, &offset));
  update_close(&u);   /* a timeout closes the same way */
  TEST_ASSERT_EQUAL_INT(PKT_UPDATE_INCOMPLETE, update_outcome(&u));
}

static void test_a_failed_write_wins(void)
{
  update_t u = receiving(512u);
  uint32_t offset;
  TEST_ASSERT_TRUE(update_write(&u, 512u, &offset));
  u.write_failed = true;
  update_close(&u);
  TEST_ASSERT_EQUAL_INT(PKT_UPDATE_WRITE_FAILED, update_outcome(&u));
}

static void test_no_write_unless_receiving(void)
{
  update_t u = ready(512u);
  uint32_t offset;
  TEST_ASSERT_FALSE(update_write(&u, 512u, &offset));
  TEST_ASSERT_FALSE(u.too_long);
  TEST_ASSERT_EQUAL_UINT32(0u, u.received);
}

static void test_close_only_ends_a_transfer(void)
{
  update_t u = ready(512u);
  update_close(&u);
  TEST_ASSERT_EQUAL_INT(UPDATE_READY, u.phase);
}

/* --- Ready timeout ------------------------------------------------------ */

static void test_ready_expires_after_the_timeout(void)
{
  update_t u = ready(100u);
  u.ready_ms = 1000u;
  TEST_ASSERT_FALSE(update_ready_expired(&u, 1000u));
  TEST_ASSERT_FALSE(update_ready_expired(&u,
                                         1000u + UPDATE_READY_TIMEOUT_MS - 1u));
  TEST_ASSERT_TRUE(update_ready_expired(&u, 1000u + UPDATE_READY_TIMEOUT_MS));
}

static void test_ready_timeout_survives_tick_wrap(void)
{
  update_t u = ready(100u);
  u.ready_ms = 0xFFFFFFF0u;
  TEST_ASSERT_FALSE(update_ready_expired(&u, 0x10u));
  TEST_ASSERT_TRUE(update_ready_expired(&u, UPDATE_READY_TIMEOUT_MS - 0x10u));
}

static void test_only_ready_expires(void)
{
  update_t u = receiving(100u);
  u.ready_ms = 0u;
  TEST_ASSERT_FALSE(update_ready_expired(&u, UPDATE_READY_TIMEOUT_MS * 2u));
}

/* --- Install ------------------------------------------------------------ */

static void test_install_needs_the_received_slot(void)
{
  update_t u = receiving(100u);
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_REFUSED,
                        update_install_check(&u, BOOT_SLOT_B));
  u.phase = UPDATE_RECEIVED;
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_ACCEPTED,
                        update_install_check(&u, BOOT_SLOT_B));
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_REFUSED,
                        update_install_check(&u, BOOT_SLOT_A));
}

static void test_install_is_refused_with_no_update(void)
{
  update_t u = { 0 };
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_REFUSED,
                        update_install_check(&u, BOOT_SLOT_A));
}

int main(void)
{
  UNITY_BEGIN();

  RUN_TEST(test_writes_the_slot_that_isnt_good);
  RUN_TEST(test_writes_a_with_no_good_slot);
  RUN_TEST(test_no_slot_while_one_is_on_trial);

  RUN_TEST(test_update_starts_erasing);
  RUN_TEST(test_update_is_refused_while_on_trial);
  RUN_TEST(test_update_is_refused_while_one_runs);
  RUN_TEST(test_update_replaces_an_image_not_installed);
  RUN_TEST(test_update_length_is_checked_again);

  RUN_TEST(test_erases_just_enough_subsectors);
  RUN_TEST(test_no_erase_unless_erasing);

  RUN_TEST(test_open_accepts_an_octet_write_when_ready);
  RUN_TEST(test_open_ignores_the_case_of_the_mode);
  RUN_TEST(test_open_refuses_reads_and_other_modes);
  RUN_TEST(test_open_refuses_unless_ready);

  RUN_TEST(test_blocks_go_one_after_another);
  RUN_TEST(test_empty_last_block_ends_a_multiple_of_512);
  RUN_TEST(test_a_block_past_the_length_is_refused);
  RUN_TEST(test_a_short_transfer_is_incomplete);
  RUN_TEST(test_a_failed_write_wins);
  RUN_TEST(test_no_write_unless_receiving);
  RUN_TEST(test_close_only_ends_a_transfer);

  RUN_TEST(test_ready_expires_after_the_timeout);
  RUN_TEST(test_ready_timeout_survives_tick_wrap);
  RUN_TEST(test_only_ready_expires);

  RUN_TEST(test_install_needs_the_received_slot);
  RUN_TEST(test_install_is_refused_with_no_update);

  return UNITY_END();
}
