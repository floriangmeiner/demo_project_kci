/*
 * Host unit tests for app/src/link_secure.c, the secured packets.
 *
 * The "secured" vectors in tests/vectors/link_handshake.json are packets
 * under the handshake vector's session keys, made by the ground station's
 * Python code. The C code must produce the same bytes and read them back.
 */
#include <string.h>

#include "unity.h"
#include "link_secure.h"
#include "link_handshake_vectors.h"

void setUp(void) {}
void tearDown(void) {}

#define BUF 64u

static const secured_vector_t *sv(size_t i)
{
  return &CRYPTO_SECURED[i];
}

static void rx_for(sec_rx_t *rx, const secured_vector_t *v)
{
  sec_rx_init(rx, v->key);
}

/* --- The vectors ---------------------------------------------------------- */

static void test_wrap_matches_the_vectors(void)
{
  for (size_t i = 0u; i < CRYPTO_SECURED_COUNT; i++) {
    const secured_vector_t *v = sv(i);
    sec_tx_t tx;
    sec_tx_init(&tx, v->key);
    tx.next_seq = (uint64_t)v->seq;
    uint8_t out[BUF];
    size_t n = sec_wrap(&tx, v->plain, v->plain_len, out, sizeof(out));
    TEST_ASSERT_EQUAL_MESSAGE(v->wire_len, n, v->source);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->wire, out, n, v->source);
    TEST_ASSERT_EQUAL_UINT64((uint64_t)v->seq + 1u, tx.next_seq);
  }
}

static void test_unwrap_matches_the_vectors(void)
{
  for (size_t i = 0u; i < CRYPTO_SECURED_COUNT; i++) {
    const secured_vector_t *v = sv(i);
    sec_rx_t rx;
    rx_for(&rx, v);
    uint8_t plain[BUF];
    size_t n = 0u;
    TEST_ASSERT_EQUAL_MESSAGE(SEC_OK, sec_unwrap(&rx, v->wire, v->wire_len,
                                                 plain, sizeof(plain), &n),
                              v->source);
    TEST_ASSERT_EQUAL_MESSAGE(v->plain_len, n, v->source);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->plain, plain, n, v->source);
    TEST_ASSERT_TRUE(rx.any);
    TEST_ASSERT_EQUAL_UINT64((uint64_t)v->seq, rx.last_seq);
  }
}

static void test_secured_status_is_46_bytes(void)
{
  TEST_ASSERT_EQUAL(22u, sv(0)->plain_len);
  TEST_ASSERT_EQUAL(46u, sv(0)->wire_len);
}

/* --- Attacks -------------------------------------------------------------- */

static void test_any_flipped_bit_is_a_bad_tag(void)
{
  /* Every bit: the header and sequence number are associated data, the
   * rest is ciphertext or tag */
  const secured_vector_t *v = sv(2);   /* Set outputs */
  for (unsigned bit = 0u; bit < v->wire_len * 8u; bit++) {
    uint8_t wire[BUF];
    memcpy(wire, v->wire, v->wire_len);
    wire[bit / 8u] ^= (uint8_t)(1u << (bit % 8u));
    sec_rx_t rx;
    rx_for(&rx, v);
    uint8_t plain[BUF];
    memset(plain, 0xee, sizeof(plain));
    size_t n = 0u;
    TEST_ASSERT_EQUAL(SEC_BAD_TAG, sec_unwrap(&rx, wire, v->wire_len, plain,
                                              sizeof(plain), &n));
    TEST_ASSERT_EQUAL_HEX8(0xee, plain[6]);   /* nothing decrypted */
    TEST_ASSERT_FALSE(rx.any);                /* nothing recorded */
  }
}

static void test_other_directions_key_is_a_bad_tag(void)
{
  /* A Status (tm_key) replayed at the STM32, which reads with tc_key */
  sec_rx_t rx;
  rx_for(&rx, sv(2));
  uint8_t plain[BUF];
  size_t n;
  TEST_ASSERT_EQUAL(SEC_BAD_TAG, sec_unwrap(&rx, sv(0)->wire, sv(0)->wire_len,
                                            plain, sizeof(plain), &n));
}

static void test_plain_packet_is_refused(void)
{
  /* An unencrypted Set outputs is too short to be secured; padded to a
   * secured packet's length, its "tag" fails */
  const secured_vector_t *v = sv(2);
  sec_rx_t rx;
  rx_for(&rx, v);
  uint8_t plain[BUF];
  size_t n;
  TEST_ASSERT_EQUAL(SEC_TOO_SHORT, sec_unwrap(&rx, v->plain, v->plain_len,
                                              plain, sizeof(plain), &n));
  uint8_t padded[SEC_MIN_LEN + 1u] = { 0 };
  memcpy(padded, v->plain, v->plain_len);
  TEST_ASSERT_EQUAL(SEC_BAD_TAG, sec_unwrap(&rx, padded, sizeof(padded),
                                            plain, sizeof(plain), &n));
}

static void test_replay_is_refused(void)
{
  const secured_vector_t *v = sv(2);
  sec_rx_t rx;
  rx_for(&rx, v);
  uint8_t plain[BUF];
  size_t n;
  TEST_ASSERT_EQUAL(SEC_OK, sec_unwrap(&rx, v->wire, v->wire_len, plain,
                                       sizeof(plain), &n));
  memset(plain, 0xee, sizeof(plain));
  TEST_ASSERT_EQUAL(SEC_REPLAY, sec_unwrap(&rx, v->wire, v->wire_len, plain,
                                           sizeof(plain), &n));
  TEST_ASSERT_EQUAL_HEX8(0x00, plain[6]);     /* decrypted, then wiped */
  TEST_ASSERT_EQUAL_HEX8(0xee, plain[0]);
}

static void test_older_packet_is_refused(void)
{
  /* Out of order: number 1 arrives, then number 0 */
  const secured_vector_t *v = sv(2);
  sec_tx_t tx;
  sec_tx_init(&tx, v->key);
  uint8_t first[BUF], second[BUF], plain[BUF];
  size_t n0 = sec_wrap(&tx, v->plain, v->plain_len, first, sizeof(first));
  size_t n1 = sec_wrap(&tx, v->plain, v->plain_len, second, sizeof(second));
  sec_rx_t rx;
  rx_for(&rx, v);
  size_t n;
  TEST_ASSERT_EQUAL(SEC_OK, sec_unwrap(&rx, second, n1, plain,
                                       sizeof(plain), &n));
  TEST_ASSERT_EQUAL(SEC_REPLAY, sec_unwrap(&rx, first, n0, plain,
                                           sizeof(plain), &n));
}

static void test_gap_is_accepted(void)
{
  /* A lost packet isn't an attack: a higher number is fine */
  const secured_vector_t *v = sv(3);    /* number 2^40 + 5 */
  sec_rx_t rx;
  rx_for(&rx, v);
  rx.any = true;
  rx.last_seq = 3u;
  uint8_t plain[BUF];
  size_t n;
  TEST_ASSERT_EQUAL(SEC_OK, sec_unwrap(&rx, v->wire, v->wire_len, plain,
                                       sizeof(plain), &n));
}

static void test_short_packet_is_too_short(void)
{
  const secured_vector_t *v = sv(3);    /* 31 bytes, the smallest */
  TEST_ASSERT_EQUAL(SEC_MIN_LEN, v->wire_len);
  sec_rx_t rx;
  rx_for(&rx, v);
  uint8_t plain[BUF];
  size_t n;
  TEST_ASSERT_EQUAL(SEC_TOO_SHORT, sec_unwrap(&rx, v->wire, v->wire_len - 1u,
                                              plain, sizeof(plain), &n));
}

/* --- Nonces --------------------------------------------------------------- */

static void test_sequence_numbers_never_repeat(void)
{
  /* The same packet sent many times: each gets the next number, so a
   * nonce, and so a ciphertext, never repeats */
  const secured_vector_t *v = sv(2);
  sec_tx_t tx;
  sec_tx_init(&tx, v->key);
  uint8_t prev[BUF];
  size_t n = sec_wrap(&tx, v->plain, v->plain_len, prev, sizeof(prev));
  for (uint64_t i = 1u; i < 1000u; i++) {
    uint8_t out[BUF];
    TEST_ASSERT_EQUAL(n, sec_wrap(&tx, v->plain, v->plain_len, out,
                                  sizeof(out)));
    uint64_t seq = 0u;
    for (unsigned b = 0u; b < 8u; b++) {
      seq = (seq << 8) | out[6u + b];
    }
    TEST_ASSERT_EQUAL_UINT64(i, seq);
    TEST_ASSERT_NOT_EQUAL(0, memcmp(&out[14], &prev[14], n - 14u));
    memcpy(prev, out, n);
  }
}

static void test_last_sequence_number_is_never_sent(void)
{
  const secured_vector_t *v = sv(2);
  sec_tx_t tx;
  sec_tx_init(&tx, v->key);
  tx.next_seq = UINT64_MAX - 1u;
  uint8_t out[BUF];
  TEST_ASSERT_EQUAL(v->wire_len, sec_wrap(&tx, v->plain, v->plain_len, out,
                                          sizeof(out)));
  TEST_ASSERT_EQUAL(0u, sec_wrap(&tx, v->plain, v->plain_len, out,
                                 sizeof(out)));
  TEST_ASSERT_EQUAL_UINT64(UINT64_MAX, tx.next_seq);   /* stays used up */
}

static void test_wrap_refuses_a_small_buffer(void)
{
  const secured_vector_t *v = sv(2);
  sec_tx_t tx;
  sec_tx_init(&tx, v->key);
  uint8_t out[BUF];
  TEST_ASSERT_EQUAL(0u, sec_wrap(&tx, v->plain, v->plain_len, out,
                                 v->wire_len - 1u));
  TEST_ASSERT_EQUAL_UINT64(0u, tx.next_seq);   /* no number used */
}

static void test_wipe_zeroes(void)
{
  sec_tx_t tx;
  sec_rx_t rx;
  sec_tx_init(&tx, sv(0)->key);
  sec_rx_init(&rx, sv(0)->key);
  tx.next_seq = 9u;
  rx.any = true;
  sec_tx_wipe(&tx);
  sec_rx_wipe(&rx);
  static const sec_tx_t ztx;
  static const sec_rx_t zrx;
  TEST_ASSERT_EQUAL_MEMORY(&ztx, &tx, sizeof(tx));
  TEST_ASSERT_EQUAL_MEMORY(&zrx, &rx, sizeof(rx));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_wrap_matches_the_vectors);
  RUN_TEST(test_unwrap_matches_the_vectors);
  RUN_TEST(test_secured_status_is_46_bytes);
  RUN_TEST(test_any_flipped_bit_is_a_bad_tag);
  RUN_TEST(test_other_directions_key_is_a_bad_tag);
  RUN_TEST(test_plain_packet_is_refused);
  RUN_TEST(test_replay_is_refused);
  RUN_TEST(test_older_packet_is_refused);
  RUN_TEST(test_gap_is_accepted);
  RUN_TEST(test_short_packet_is_too_short);
  RUN_TEST(test_sequence_numbers_never_repeat);
  RUN_TEST(test_last_sequence_number_is_never_sent);
  RUN_TEST(test_wrap_refuses_a_small_buffer);
  RUN_TEST(test_wipe_zeroes);
  return UNITY_END();
}
