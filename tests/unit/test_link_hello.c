/*
 * Host unit tests for app/src/link_hello.c: answering a Hello, with the
 * real rng.c, link_handshake.c and identity.c, and a fake RNG in place of
 * rng_hw.c.
 *
 * The fake hands out the ephemeral secret from link_handshake.json, so a
 * good run must give the vector's Hello reply byte for byte. Or it fails
 * on a chosen read, which must stop the handshake: no reply, no pending
 * handshake, a failed handshake counted, and the next Hello answered.
 */
#include <string.h>

#include "unity.h"
#include "link_hello.h"
#include "rng.h"
#include "link_handshake_vectors.h"

#define GAP_MS 500u

static const handshake_vector_t *hv(void)
{
  return &CRYPTO_HANDSHAKE[0];
}

/* --- The fake RNG --------------------------------------------------------- */

static size_t reads;
static size_t fail_at;          /* 1-based read that fails; 0: none */
static rng_result_t fail_with;
static unsigned restarts;
static bool stuck;              /* every read gives the same word */

/* The vector's ephemeral secret, as rng.c builds bytes: low byte first */
rng_result_t rng_hw_read(uint32_t *word)
{
  size_t n = reads++;
  if (fail_at != 0u && reads == fail_at) {
    return fail_with;
  }
  if (stuck) {
    *word = 0x5A5A5A5Au;
    return RNG_OK;
  }
  const uint8_t *s = &hv()->device_eph_secret[(4u * n) % 32u];
  *word = (uint32_t)s[0] | ((uint32_t)s[1] << 8) | ((uint32_t)s[2] << 16) |
          ((uint32_t)s[3] << 24);
  return RNG_OK;
}

void rng_hw_restart(void)
{
  restarts++;
  reads = 0u;   /* a restarted RNG starts the script again */
}

/* The n-th read from now fails, 1 being the next one */
static void fail_on_read(size_t n, rng_result_t err)
{
  fail_at = reads + n;
  fail_with = err;
}

/* --- Helpers -------------------------------------------------------------- */

static hello_gap_t gap;
static hs_pending_t pending;
static uint8_t reply[HS_REPLY_LEN];
static unsigned why;

void setUp(void)
{
  reads = 0u;
  fail_at = 0u;
  restarts = 0u;
  stuck = false;
  memset(&gap, 0, sizeof(gap));
  memset(&pending, 0, sizeof(pending));
  memset(reply, 0xAA, sizeof(reply));
  why = 0xFFu;
}

void tearDown(void) {}

static hello_result_t answer_at(uint32_t now_ms)
{
  return hello_answer(&gap, GAP_MS, hv()->hello, hv()->hello_len, now_ms,
                      (uint16_t)hv()->reply_seq, reply, &pending, &why);
}

static void assert_nothing_sent(void)
{
  TEST_ASSERT_EACH_EQUAL_HEX8_MESSAGE(0xAA, reply, sizeof(reply),
                                      "reply written");
  TEST_ASSERT_FALSE_MESSAGE(pending.active, "handshake left pending");
}

/* --- A good Hello --------------------------------------------------------- */

static void test_good_rng_gives_the_vector_reply(void)
{
  TEST_ASSERT_EQUAL(HELLO_ANSWERED, answer_at(hv()->uptime_ms));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(hv()->reply, reply, HS_REPLY_LEN);
  TEST_ASSERT_TRUE(pending.active);
  TEST_ASSERT_EQUAL_UINT(0u, why);
  TEST_ASSERT_FALSE(hello_failed(HELLO_ANSWERED));
}

/* --- RNG errors stop the handshake ---------------------------------------- */

static void test_each_rng_error_stops_the_handshake(void)
{
  const rng_result_t errors[] = { RNG_SEED_ERROR, RNG_CLOCK_ERROR,
                                  RNG_TIMEOUT };
  for (size_t i = 0u; i < sizeof(errors) / sizeof(errors[0]); i++) {
    setUp();
    fail_on_read(1u, errors[i]);
    hello_result_t r = answer_at(1000u);
    TEST_ASSERT_EQUAL(HELLO_RNG_ERROR, r);
    TEST_ASSERT_EQUAL_UINT((unsigned)errors[i], why);
    TEST_ASSERT_TRUE(hello_failed(r));
    TEST_ASSERT_EQUAL_UINT(1u, restarts);
    assert_nothing_sent();
  }
}

static void test_error_on_the_last_word_stops_it_too(void)
{
  /* Seven good words, 28 bytes of secret, then a failure: the partial
   * secret must not be used */
  fail_on_read(8u, RNG_SEED_ERROR);
  TEST_ASSERT_EQUAL(HELLO_RNG_ERROR, answer_at(1000u));
  assert_nothing_sent();
}

static void test_stuck_rng_stops_the_handshake(void)
{
  stuck = true;              /* every read gives the same word */
  hello_result_t r = answer_at(1000u);
  TEST_ASSERT_EQUAL(HELLO_RNG_ERROR, r);
  TEST_ASSERT_EQUAL_UINT((unsigned)RNG_STUCK, why);
  TEST_ASSERT_EQUAL_UINT(1u, restarts);
  assert_nothing_sent();
}

static void test_finish_after_an_rng_error_is_refused(void)
{
  fail_on_read(1u, RNG_SEED_ERROR);
  TEST_ASSERT_EQUAL(HELLO_RNG_ERROR, answer_at(1000u));
  hs_keys_t keys;
  TEST_ASSERT_EQUAL(HS_NO_PENDING,
                    hs_finish(&pending, hv()->finish, hv()->finish_len,
                              &keys));
}

static void test_rng_error_leaves_an_earlier_pending_handshake(void)
{
  TEST_ASSERT_EQUAL(HELLO_ANSWERED, answer_at(hv()->uptime_ms));
  hs_pending_t before = pending;
  fail_on_read(1u, RNG_CLOCK_ERROR);
  memset(reply, 0xAA, sizeof(reply));
  TEST_ASSERT_EQUAL(HELLO_RNG_ERROR, answer_at(hv()->uptime_ms + GAP_MS));
  TEST_ASSERT_EQUAL_MEMORY(&before, &pending, sizeof(pending));
  TEST_ASSERT_EACH_EQUAL_HEX8(0xAA, reply, sizeof(reply));
}

static void test_next_hello_after_an_rng_error_is_answered(void)
{
  fail_on_read(1u, RNG_SEED_ERROR);
  TEST_ASSERT_EQUAL(HELLO_RNG_ERROR, answer_at(1000u));
  fail_at = 0u;
  TEST_ASSERT_EQUAL(HELLO_ANSWERED, answer_at(1000u + GAP_MS));
  TEST_ASSERT_TRUE(pending.active);
}

static void test_failed_hello_still_starts_the_gap(void)
{
  fail_on_read(1u, RNG_SEED_ERROR);
  TEST_ASSERT_EQUAL(HELLO_RNG_ERROR, answer_at(1000u));
  size_t before = reads;
  TEST_ASSERT_EQUAL(HELLO_TOO_SOON, answer_at(1000u + GAP_MS - 1u));
  TEST_ASSERT_EQUAL_size_t(before, reads);
}

/* --- Hellos that never reach the RNG -------------------------------------- */

static void test_hello_within_the_gap_reads_no_rng(void)
{
  TEST_ASSERT_EQUAL(HELLO_ANSWERED, answer_at(1000u));
  size_t before = reads;
  memset(reply, 0xAA, sizeof(reply));
  hello_result_t r = answer_at(1000u + GAP_MS - 1u);
  TEST_ASSERT_EQUAL(HELLO_TOO_SOON, r);
  TEST_ASSERT_FALSE(hello_failed(r));
  TEST_ASSERT_EQUAL_size_t(before, reads);
  TEST_ASSERT_EACH_EQUAL_HEX8(0xAA, reply, sizeof(reply));
}

static void test_gap_survives_the_tick_counter_wrapping(void)
{
  TEST_ASSERT_EQUAL(HELLO_ANSWERED, answer_at(0xFFFFFF00u));
  /* 0x100 - 0xFFFFFF00 is 0x200 = 512 ms later */
  TEST_ASSERT_EQUAL(HELLO_ANSWERED, answer_at(0x100u));
  TEST_ASSERT_EQUAL(HELLO_TOO_SOON, answer_at(0x101u));
}

static void test_malformed_hello_reads_no_rng(void)
{
  uint8_t other_suite[HS_HELLO_LEN];
  memcpy(other_suite, hv()->hello, sizeof(other_suite));
  other_suite[6] = 2u;

  hello_result_t r = hello_answer(&gap, GAP_MS, other_suite,
                                  sizeof(other_suite), 1000u, 0u, reply,
                                  &pending, &why);
  TEST_ASSERT_EQUAL(HELLO_DROPPED, r);
  TEST_ASSERT_FALSE(hello_failed(r));
  r = hello_answer(&gap, GAP_MS, hv()->hello, hv()->hello_len - 1u, 1000u,
                   0u, reply, &pending, &why);
  TEST_ASSERT_EQUAL(HELLO_DROPPED, r);
  TEST_ASSERT_EQUAL_size_t(0u, reads);
  TEST_ASSERT_FALSE(gap.any);       /* a dropped Hello starts no gap */
  assert_nothing_sent();
}

int main(void)
{
  UNITY_BEGIN();

  RUN_TEST(test_good_rng_gives_the_vector_reply);

  RUN_TEST(test_each_rng_error_stops_the_handshake);
  RUN_TEST(test_error_on_the_last_word_stops_it_too);
  RUN_TEST(test_stuck_rng_stops_the_handshake);
  RUN_TEST(test_finish_after_an_rng_error_is_refused);
  RUN_TEST(test_rng_error_leaves_an_earlier_pending_handshake);
  RUN_TEST(test_next_hello_after_an_rng_error_is_answered);
  RUN_TEST(test_failed_hello_still_starts_the_gap);

  RUN_TEST(test_hello_within_the_gap_reads_no_rng);
  RUN_TEST(test_gap_survives_the_tick_counter_wrapping);
  RUN_TEST(test_malformed_hello_reads_no_rng);

  return UNITY_END();
}
