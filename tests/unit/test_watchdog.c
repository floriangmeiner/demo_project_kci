/*
 * test_watchdog.c: the watchdog supervisor's deadlines.
 */
#include <string.h>

#include "unity.h"
#include "watchdog.h"

static watchdog_state_t st;

void setUp(void)
{
  memset(&st, 0, sizeof st);
}

void tearDown(void)
{
}

static void checkin_all(uint32_t now)
{
  for (unsigned i = 0u; i < WATCHDOG_COUNT; i++) {
    watchdog_state_checkin(&st, (watchdog_id_t)i, now);
  }
}

static void test_threads_that_never_checked_in_are_late(void)
{
  TEST_ASSERT_FALSE(watchdog_all_seen(&st));
  TEST_ASSERT_EQUAL_HEX32((1u << WATCHDOG_COUNT) - 1u, watchdog_late(&st, 0u));
  watchdog_state_checkin(&st, WATCHDOG_LINK, 100u);
  TEST_ASSERT_EQUAL_HEX32(((1u << WATCHDOG_COUNT) - 1u) &
                          ~(1u << WATCHDOG_LINK), watchdog_late(&st, 100u));
}

static void test_all_on_time_is_not_late(void)
{
  checkin_all(1000u);
  TEST_ASSERT_TRUE(watchdog_all_seen(&st));
  TEST_ASSERT_EQUAL_HEX32(0u, watchdog_late(&st, 1000u));
  TEST_ASSERT_EQUAL_HEX32(0u, watchdog_late(&st, 1500u));
}

static void test_a_thread_is_late_only_past_its_own_deadline(void)
{
  checkin_all(0u);
  uint32_t can = watchdog_deadline_ms(WATCHDOG_CANOPEN);
  TEST_ASSERT_EQUAL_HEX32(0u, watchdog_late(&st, can));
  TEST_ASSERT_EQUAL_HEX32(1u << WATCHDOG_CANOPEN, watchdog_late(&st, can + 1u));
}

static void test_the_default_task_has_time_for_a_sector_erase(void)
{
  /* The update confirm's QSPI erase takes up to about 3 s */
  checkin_all(0u);
  for (unsigned i = 0u; i < WATCHDOG_COUNT; i++) {
    if (i != WATCHDOG_DEFAULT) {
      watchdog_state_checkin(&st, (watchdog_id_t)i, 3500u);
    }
  }
  TEST_ASSERT_GREATER_THAN_UINT32(3500u,
                                  watchdog_deadline_ms(WATCHDOG_DEFAULT));
  TEST_ASSERT_EQUAL_HEX32(0u, watchdog_late(&st, 3500u));
}

static void test_a_checkin_resets_the_age(void)
{
  checkin_all(0u);
  watchdog_state_checkin(&st, WATCHDOG_CANOPEN, 900u);
  uint32_t late = watchdog_late(&st, 1500u);
  TEST_ASSERT_EQUAL_HEX32(0u, late & (1u << WATCHDOG_CANOPEN));
}

static void test_the_tick_counter_can_wrap(void)
{
  checkin_all(0xFFFFFF00u);
  TEST_ASSERT_EQUAL_HEX32(0u, watchdog_late(&st, 0x00000100u));
  TEST_ASSERT_EQUAL_HEX32(1u << WATCHDOG_CANOPEN,
                          watchdog_late(&st, 0x00000100u + 1000u) &
                          (1u << WATCHDOG_CANOPEN));
}

static void test_every_deadline_outlasts_the_supervisor_round(void)
{
  /* The tcpip thread checks in once a round, so a deadline of two rounds
   * survives one missed callback */
  for (unsigned i = 0u; i < WATCHDOG_COUNT; i++) {
    TEST_ASSERT_GREATER_OR_EQUAL_UINT32(
        2u * WATCHDOG_PERIOD_MS, watchdog_deadline_ms((watchdog_id_t)i));
  }
}

static void test_names_and_unknown_ids(void)
{
  TEST_ASSERT_EQUAL_STRING("canOpenTask", watchdog_name(WATCHDOG_CANOPEN));
  TEST_ASSERT_EQUAL_STRING("tcpip_thread", watchdog_name(WATCHDOG_TCPIP));
  TEST_ASSERT_EQUAL_STRING("unknown", watchdog_name(WATCHDOG_COUNT));
  TEST_ASSERT_EQUAL_UINT32(0u, watchdog_deadline_ms(WATCHDOG_COUNT));
  /* An unknown id changes nothing */
  watchdog_state_checkin(&st, WATCHDOG_COUNT, 5u);
  TEST_ASSERT_FALSE(watchdog_all_seen(&st));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_threads_that_never_checked_in_are_late);
  RUN_TEST(test_all_on_time_is_not_late);
  RUN_TEST(test_a_thread_is_late_only_past_its_own_deadline);
  RUN_TEST(test_the_default_task_has_time_for_a_sector_erase);
  RUN_TEST(test_a_checkin_resets_the_age);
  RUN_TEST(test_the_tick_counter_can_wrap);
  RUN_TEST(test_every_deadline_outlasts_the_supervisor_round);
  RUN_TEST(test_names_and_unknown_ids);
  return UNITY_END();
}
