/*
 * Host unit tests for app/src/rng.c, with a fake RNG in place of rng_hw.c.
 *
 * Each test scripts what the fake hands out, word by word, including the
 * errors the real RNG can raise, and checks that an error always leaves the
 * caller with zeros and a restarted RNG.
 */
#include <string.h>

#include "unity.h"
#include "rng.h"

/* --- The fake RNG --------------------------------------------------------- */

typedef struct {
  rng_result_t result;
  uint32_t word;
} fake_read_t;

#define FAKE_MAX 16u

static fake_read_t script[FAKE_MAX];
static size_t script_len;
static size_t reads;
static unsigned restarts;

static void fake(const fake_read_t *s, size_t n)
{
  memcpy(script, s, n * sizeof(*s));
  script_len = n;
}

rng_result_t rng_hw_read(uint32_t *word)
{
  TEST_ASSERT_TRUE_MESSAGE(reads < script_len, "read past the script");
  const fake_read_t *r = &script[reads++];
  if (r->result == RNG_OK) {
    *word = r->word;
  }
  return r->result;
}

void rng_hw_restart(void)
{
  restarts++;
}

void setUp(void)
{
  script_len = 0u;
  reads = 0u;
  restarts = 0u;
}

void tearDown(void) {}

static void assert_all_zero(const uint8_t *buf, size_t len)
{
  for (size_t i = 0u; i < len; i++) {
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(0u, buf[i], "byte not wiped");
  }
}

/* --- Tests ---------------------------------------------------------------- */

static void test_fills_words_low_byte_first(void)
{
  static const fake_read_t s[] = {
    { RNG_OK, 0x44332211u }, { RNG_OK, 0x88776655u },
  };
  fake(s, 2u);
  uint8_t buf[8];
  TEST_ASSERT_EQUAL(RNG_OK, rng_fill(buf, sizeof(buf)));
  static const uint8_t expect[] = {
    0x11, 0x22, 0x33, 0x44, 0x55, 0x66, 0x77, 0x88,
  };
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(0u, restarts);
}

static void test_fills_a_length_not_a_multiple_of_four(void)
{
  static const fake_read_t s[] = {
    { RNG_OK, 0x44332211u }, { RNG_OK, 0x88776655u },
  };
  fake(s, 2u);
  uint8_t buf[6] = { 0 };
  TEST_ASSERT_EQUAL(RNG_OK, rng_fill(buf, 5u));
  /* The last byte is past len, so it must stay 0 */
  static const uint8_t expect[] = { 0x11, 0x22, 0x33, 0x44, 0x55, 0x00 };
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, buf, sizeof(buf));
  TEST_ASSERT_EQUAL(2u, reads);
}

static void test_zero_length_reads_nothing(void)
{
  uint8_t buf[1] = { 0x5a };
  TEST_ASSERT_EQUAL(RNG_OK, rng_fill(buf, 0u));
  TEST_ASSERT_EQUAL(0u, reads);
  TEST_ASSERT_EQUAL_HEX8(0x5au, buf[0]);
}

/* An error after some good words: the good bytes must not survive either */
static void check_error_mid_fill(rng_result_t error)
{
  const fake_read_t s[] = {
    { RNG_OK, 0x44332211u }, { RNG_OK, 0x88776655u }, { error, 0u },
  };
  fake(s, 3u);
  uint32_t before = rng_error_count();
  uint8_t buf[32];
  memset(buf, 0xee, sizeof(buf));
  TEST_ASSERT_EQUAL(error, rng_fill(buf, sizeof(buf)));
  assert_all_zero(buf, sizeof(buf));
  TEST_ASSERT_EQUAL(1u, restarts);
  TEST_ASSERT_EQUAL(3u, reads);   /* stops at the error, no retry */
  TEST_ASSERT_EQUAL(before + 1u, rng_error_count());
}

static void test_seed_error_wipes_and_restarts(void)
{
  check_error_mid_fill(RNG_SEED_ERROR);
}

static void test_clock_error_wipes_and_restarts(void)
{
  check_error_mid_fill(RNG_CLOCK_ERROR);
}

static void test_timeout_wipes_and_restarts(void)
{
  check_error_mid_fill(RNG_TIMEOUT);
}

static void test_error_on_first_word(void)
{
  static const fake_read_t s[] = { { RNG_SEED_ERROR, 0u } };
  fake(s, 1u);
  uint8_t buf[4] = { 1, 2, 3, 4 };
  TEST_ASSERT_EQUAL(RNG_SEED_ERROR, rng_fill(buf, sizeof(buf)));
  assert_all_zero(buf, sizeof(buf));
  TEST_ASSERT_EQUAL(1u, restarts);
}

static void test_repeated_word_is_stuck(void)
{
  static const fake_read_t s[] = {
    { RNG_OK, 0x12345678u }, { RNG_OK, 0x9abcdef0u },
    { RNG_OK, 0x9abcdef0u },
  };
  fake(s, 3u);
  uint8_t buf[32];
  TEST_ASSERT_EQUAL(RNG_STUCK, rng_fill(buf, sizeof(buf)));
  assert_all_zero(buf, sizeof(buf));
  TEST_ASSERT_EQUAL(1u, restarts);
}

static void test_stuck_check_ignores_words_of_earlier_calls(void)
{
  /* Nothing of an earlier call is kept, so no random word outlives the
   * call; the same word starting the next call is fine */
  static const fake_read_t s[] = {
    { RNG_OK, 0x12345678u }, { RNG_OK, 0x12345678u },
  };
  fake(s, 2u);
  uint8_t buf[4];
  TEST_ASSERT_EQUAL(RNG_OK, rng_fill(buf, sizeof(buf)));
  TEST_ASSERT_EQUAL(RNG_OK, rng_fill(buf, sizeof(buf)));
}

static void test_works_again_after_an_error(void)
{
  static const fake_read_t s[] = {
    { RNG_CLOCK_ERROR, 0u }, { RNG_OK, 0x04030201u },
  };
  fake(s, 2u);
  uint8_t buf[4];
  TEST_ASSERT_EQUAL(RNG_CLOCK_ERROR, rng_fill(buf, sizeof(buf)));
  TEST_ASSERT_EQUAL(RNG_OK, rng_fill(buf, sizeof(buf)));
  static const uint8_t expect[] = { 0x01, 0x02, 0x03, 0x04 };
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expect, buf, sizeof(buf));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_fills_words_low_byte_first);
  RUN_TEST(test_fills_a_length_not_a_multiple_of_four);
  RUN_TEST(test_zero_length_reads_nothing);
  RUN_TEST(test_seed_error_wipes_and_restarts);
  RUN_TEST(test_clock_error_wipes_and_restarts);
  RUN_TEST(test_timeout_wipes_and_restarts);
  RUN_TEST(test_error_on_first_word);
  RUN_TEST(test_repeated_word_is_stuck);
  RUN_TEST(test_stuck_check_ignores_words_of_earlier_calls);
  RUN_TEST(test_works_again_after_an_error);
  return UNITY_END();
}
