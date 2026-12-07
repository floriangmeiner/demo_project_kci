/*
 * Host unit tests for app/src/link_handshake.c, the STM32's side of the
 * handshake.
 *
 * tests/vectors/link_handshake.json holds one complete handshake, made by
 * the ground station's Python code with RFC 8032 and RFC 7748 test keys.
 * The C code must reproduce its Hello reply byte for byte, and accept its
 * Finish with the same keys. fixtures/link_keys.h gives identity.c the
 * same identity keys as the vector: RFC 8032 TEST 1 for the device and
 * TEST 2 for the ground station.
 */
#include <string.h>

#include "unity.h"
#include "link_handshake.h"
#include "link_packet.h"
#include "link_handshake_vectors.h"

void setUp(void) {}
void tearDown(void) {}

static const handshake_vector_t *vec(void)
{
  return &CRYPTO_HANDSHAKE[0];
}

/* Answers the vector's Hello with the vector's ephemeral secret */
static hs_result_t respond(const uint8_t *hello, size_t len,
                           uint8_t reply[HS_REPLY_LEN],
                           hs_pending_t *pending)
{
  uint8_t secret[HS_KEY_LEN];
  memcpy(secret, vec()->device_eph_secret, sizeof(secret));
  return hs_respond(hello, len, secret, (uint16_t)vec()->reply_seq,
                    (uint32_t)vec()->uptime_ms, reply, pending);
}

static void respond_to_vector(hs_pending_t *pending)
{
  uint8_t reply[HS_REPLY_LEN];
  TEST_ASSERT_EQUAL(HS_OK, respond(vec()->hello, vec()->hello_len, reply,
                                   pending));
}

static void assert_wiped(const hs_pending_t *pending)
{
  static const hs_pending_t zero;
  TEST_ASSERT_FALSE(pending->active);
  TEST_ASSERT_EQUAL_MEMORY(&zero, pending, sizeof(zero));
}

/* --- The vector ----------------------------------------------------------- */

static void test_vector_sizes(void)
{
  TEST_ASSERT_EQUAL(HS_HELLO_LEN, vec()->hello_len);
  TEST_ASSERT_EQUAL(HS_REPLY_LEN, vec()->reply_len);
  TEST_ASSERT_EQUAL(HS_FINISH_LEN, vec()->finish_len);
}

static void test_reply_matches_the_vector(void)
{
  hs_pending_t pending = { 0 };
  uint8_t reply[HS_REPLY_LEN];
  TEST_ASSERT_EQUAL(HS_OK, respond(vec()->hello, vec()->hello_len, reply,
                                   &pending));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(vec()->reply, reply, HS_REPLY_LEN);
  TEST_ASSERT_TRUE(pending.active);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(vec()->th3, pending.th3, 64);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(vec()->gnd_fin, pending.gnd_fin, HS_KEY_LEN);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(vec()->tm_key, pending.keys.tm_key,
                               HS_KEY_LEN);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(vec()->tc_key, pending.keys.tc_key,
                               HS_KEY_LEN);
}

static void test_respond_wipes_the_ephemeral_secret(void)
{
  hs_pending_t pending = { 0 };
  uint8_t reply[HS_REPLY_LEN];
  uint8_t secret[HS_KEY_LEN];
  static const uint8_t zero[HS_KEY_LEN];

  memcpy(secret, vec()->device_eph_secret, sizeof(secret));
  TEST_ASSERT_EQUAL(HS_OK, hs_respond(vec()->hello, vec()->hello_len, secret,
                                      0u, 0u, reply, &pending));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(zero, secret, sizeof(secret));

  /* On a rejected Hello too */
  memcpy(secret, vec()->device_eph_secret, sizeof(secret));
  TEST_ASSERT_EQUAL(HS_BAD_PACKET, hs_respond(vec()->hello, 38u, secret, 0u,
                                              0u, reply, &pending));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(zero, secret, sizeof(secret));
}

static void test_finish_gives_the_vector_keys(void)
{
  hs_pending_t pending = { 0 };
  hs_keys_t keys;
  respond_to_vector(&pending);
  TEST_ASSERT_EQUAL(HS_OK, hs_finish(&pending, vec()->finish,
                                     vec()->finish_len, &keys));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(vec()->tm_key, keys.tm_key, HS_KEY_LEN);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(vec()->tc_key, keys.tc_key, HS_KEY_LEN);
  assert_wiped(&pending);
}

/* --- A Hello that must be discarded --------------------------------------- */

static void check_bad_hello(const uint8_t *hello, size_t len,
                            hs_result_t expect)
{
  /* A pending handshake must survive a Hello that's rejected */
  hs_pending_t pending = { 0 };
  respond_to_vector(&pending);
  hs_pending_t before = pending;

  uint8_t reply[HS_REPLY_LEN];
  TEST_ASSERT_EQUAL(expect, respond(hello, len, reply, &pending));
  TEST_ASSERT_EQUAL_MEMORY(&before, &pending, sizeof(pending));
}

static void test_hello_with_another_suite_is_discarded(void)
{
  uint8_t hello[HS_HELLO_LEN];
  memcpy(hello, vec()->hello, sizeof(hello));
  hello[6] = 2u;
  check_bad_hello(hello, sizeof(hello), HS_BAD_PACKET);
}

static void test_hello_of_wrong_length_is_discarded(void)
{
  /* One byte short, with the Data length to match, so only the handshake's
   * own length check catches it */
  uint8_t hello[HS_HELLO_LEN];
  memcpy(hello, vec()->hello, sizeof(hello));
  hello[5]--;
  check_bad_hello(hello, sizeof(hello) - 1u, HS_BAD_PACKET);
}

static void test_hello_with_another_apid_is_discarded(void)
{
  uint8_t hello[HS_HELLO_LEN];
  memcpy(hello, vec()->hello, sizeof(hello));
  hello[1] = (uint8_t)PKT_APID_FINISH;
  check_bad_hello(hello, sizeof(hello), HS_BAD_PACKET);
}

static void test_hello_with_low_order_key_is_rejected(void)
{
  /* 0 is a low-order point: every secret gives an all-zero shared secret */
  uint8_t hello[HS_HELLO_LEN];
  memcpy(hello, vec()->hello, sizeof(hello));
  memset(&hello[7], 0, HS_KEY_LEN);
  check_bad_hello(hello, sizeof(hello), HS_LOW_ORDER);
}

static void test_another_hello_gives_another_reply(void)
{
  /* Each byte of the Hello is in the transcript: a flipped bit in the
   * ground's ephemeral key changes the reply's MAC */
  hs_pending_t pending = { 0 };
  uint8_t hello[HS_HELLO_LEN];
  uint8_t reply[HS_REPLY_LEN];
  memcpy(hello, vec()->hello, sizeof(hello));
  hello[HS_HELLO_LEN - 1u] ^= 0x01u;
  TEST_ASSERT_EQUAL(HS_OK, respond(hello, sizeof(hello), reply, &pending));
  TEST_ASSERT_NOT_EQUAL(0, memcmp(&reply[107], &vec()->reply[107], 32));
}

/* --- A Finish that must fail ---------------------------------------------- */

static void test_finish_rejects_any_flipped_bit(void)
{
  hs_pending_t start = { 0 };
  respond_to_vector(&start);

  /* Every bit of the signature and the MAC; the header's bits are checked
   * by the framing tests below */
  for (unsigned bit = 6u * 8u; bit < HS_FINISH_LEN * 8u; bit++) {
    uint8_t finish[HS_FINISH_LEN];
    memcpy(finish, vec()->finish, sizeof(finish));
    finish[bit / 8u] ^= (uint8_t)(1u << (bit % 8u));

    hs_pending_t pending = start;
    hs_keys_t keys;
    hs_result_t r = hs_finish(&pending, finish, sizeof(finish), &keys);
    /* The MAC is checked first, so a flipped signature bit passes the MAC
     * and fails the signature */
    TEST_ASSERT_EQUAL(bit < 70u * 8u ? HS_BAD_SIGNATURE : HS_BAD_MAC, r);
    assert_wiped(&pending);
  }
}

static void test_finish_without_pending_is_rejected(void)
{
  hs_pending_t pending = { 0 };
  hs_keys_t keys;
  TEST_ASSERT_EQUAL(HS_NO_PENDING, hs_finish(&pending, vec()->finish,
                                             vec()->finish_len, &keys));
}

static void test_finish_is_single_use(void)
{
  /* A replayed Finish finds nothing pending */
  hs_pending_t pending = { 0 };
  hs_keys_t keys;
  respond_to_vector(&pending);
  TEST_ASSERT_EQUAL(HS_OK, hs_finish(&pending, vec()->finish,
                                     vec()->finish_len, &keys));
  TEST_ASSERT_EQUAL(HS_NO_PENDING, hs_finish(&pending, vec()->finish,
                                             vec()->finish_len, &keys));
}

static void test_old_finish_fails_a_new_handshake(void)
{
  /* A recorded Finish, replayed after a new Hello: the new handshake has a
   * new ephemeral key, so the old MAC fails */
  hs_pending_t pending = { 0 };
  uint8_t reply[HS_REPLY_LEN];
  uint8_t secret[HS_KEY_LEN];
  hs_keys_t keys;
  memset(secret, 0x42, sizeof(secret));
  TEST_ASSERT_EQUAL(HS_OK, hs_respond(vec()->hello, vec()->hello_len, secret,
                                      0u, 0u, reply, &pending));
  TEST_ASSERT_EQUAL(HS_BAD_MAC, hs_finish(&pending, vec()->finish,
                                          vec()->finish_len, &keys));
}

static void test_malformed_finish_leaves_pending(void)
{
  hs_pending_t pending = { 0 };
  hs_keys_t keys;
  respond_to_vector(&pending);

  /* Short, with a Data length to match */
  uint8_t finish[HS_FINISH_LEN];
  memcpy(finish, vec()->finish, sizeof(finish));
  finish[5]--;
  TEST_ASSERT_EQUAL(HS_BAD_PACKET, hs_finish(&pending, finish,
                                             sizeof(finish) - 1u, &keys));
  /* Another APID */
  memcpy(finish, vec()->finish, sizeof(finish));
  finish[1] = (uint8_t)PKT_APID_HELLO;
  TEST_ASSERT_EQUAL(HS_BAD_PACKET, hs_finish(&pending, finish,
                                             sizeof(finish), &keys));

  TEST_ASSERT_TRUE(pending.active);
  TEST_ASSERT_EQUAL(HS_OK, hs_finish(&pending, vec()->finish,
                                     vec()->finish_len, &keys));
}

/* --- Routing -------------------------------------------------------------- */

static void test_command_decoder_discards_handshake_tcs(void)
{
  /* Hello and Finish go to the handshake, and are never acknowledged */
  pkt_tc_t tc;
  TEST_ASSERT_FALSE(pkt_decode_tc(vec()->hello, vec()->hello_len, &tc));
  TEST_ASSERT_FALSE(pkt_decode_tc(vec()->finish, vec()->finish_len, &tc));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_vector_sizes);
  RUN_TEST(test_reply_matches_the_vector);
  RUN_TEST(test_respond_wipes_the_ephemeral_secret);
  RUN_TEST(test_finish_gives_the_vector_keys);
  RUN_TEST(test_hello_with_another_suite_is_discarded);
  RUN_TEST(test_hello_of_wrong_length_is_discarded);
  RUN_TEST(test_hello_with_another_apid_is_discarded);
  RUN_TEST(test_hello_with_low_order_key_is_rejected);
  RUN_TEST(test_another_hello_gives_another_reply);
  RUN_TEST(test_finish_rejects_any_flipped_bit);
  RUN_TEST(test_finish_without_pending_is_rejected);
  RUN_TEST(test_finish_is_single_use);
  RUN_TEST(test_old_finish_fails_a_new_handshake);
  RUN_TEST(test_malformed_finish_leaves_pending);
  RUN_TEST(test_command_decoder_discards_handshake_tcs);
  return UNITY_END();
}
