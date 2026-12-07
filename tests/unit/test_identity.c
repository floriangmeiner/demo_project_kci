/*
 * Host unit tests for app/src/identity.c, built with LINK_TEST_KEY=1.
 *
 * fixtures/link_keys.h replaces the generated key header with RFC 8032's
 * public test keys, so signatures can be checked against the RFC's: the
 * device key is TEST 1 and the ground station's is TEST 2.
 */
#include <string.h>

#include "unity.h"
#include "identity.h"
#include "link_keys.h"
#include "crypto_primitives_vectors.h"

void setUp(void) {}
void tearDown(void) {}

static const ed25519_vector_t *device_vector(void)
{
  return &CRYPTO_ED25519[0];   /* TEST 1 */
}

static const ed25519_vector_t *ground_vector(void)
{
  return &CRYPTO_ED25519[1];   /* TEST 2 */
}

static void test_fixture_keys_match_the_vectors(void)
{
  TEST_ASSERT_EQUAL_STRING("RFC 8032 section 7.1, TEST 1",
                           device_vector()->source);
  TEST_ASSERT_EQUAL_STRING("RFC 8032 section 7.1, TEST 2",
                           ground_vector()->source);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(device_vector()->seed, LINK_DEVICE_TEST_SEED,
                               32);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(ground_vector()->public,
                               LINK_GROUND_PUBLIC_KEY, 32);
}

static void test_device_alg_is_ed25519(void)
{
  TEST_ASSERT_EQUAL_UINT8(IDENTITY_ALG_ED25519, identity_device_alg());
}

static void test_device_signs_as_rfc8032(void)
{
  const ed25519_vector_t *v = device_vector();
  uint8_t sig[IDENTITY_SIG_LEN];
  TEST_ASSERT_TRUE(identity_device_sign(sig, v->message, v->message_len));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(v->signature, sig, IDENTITY_SIG_LEN);
}

static void test_device_signs_again_the_same(void)
{
  /* The seed is copied for each signature, and Monocypher wipes the copy,
   * so a second signature must still use the right key */
  const ed25519_vector_t *v = device_vector();
  uint8_t sig[IDENTITY_SIG_LEN];
  TEST_ASSERT_TRUE(identity_device_sign(sig, v->message, v->message_len));
  TEST_ASSERT_TRUE(identity_device_sign(sig, v->message, v->message_len));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(v->signature, sig, IDENTITY_SIG_LEN);
}

static void test_ground_signature_verifies(void)
{
  const ed25519_vector_t *v = ground_vector();
  TEST_ASSERT_TRUE(identity_ground_verify(v->signature, v->message,
                                          v->message_len));
}

static void test_ground_rejects_any_flipped_bit(void)
{
  const ed25519_vector_t *v = ground_vector();
  for (unsigned bit = 0u; bit < IDENTITY_SIG_LEN * 8u; bit++) {
    uint8_t sig[IDENTITY_SIG_LEN];
    memcpy(sig, v->signature, sizeof(sig));
    sig[bit / 8u] ^= (uint8_t)(1u << (bit % 8u));
    TEST_ASSERT_FALSE(identity_ground_verify(sig, v->message,
                                             v->message_len));
  }
  uint8_t msg[1];
  memcpy(msg, v->message, 1u);
  msg[0] ^= 1u;
  TEST_ASSERT_FALSE(identity_ground_verify(v->signature, msg, 1u));
}

static void test_ground_rejects_the_device_key(void)
{
  /* A valid signature, but by the device key: a man in the middle who
   * replays the STM32's own signature mustn't pass as the ground station */
  const ed25519_vector_t *v = device_vector();
  TEST_ASSERT_FALSE(identity_ground_verify(v->signature, v->message,
                                           v->message_len));
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_fixture_keys_match_the_vectors);
  RUN_TEST(test_device_alg_is_ed25519);
  RUN_TEST(test_device_signs_as_rfc8032);
  RUN_TEST(test_device_signs_again_the_same);
  RUN_TEST(test_ground_signature_verifies);
  RUN_TEST(test_ground_rejects_any_flipped_bit);
  RUN_TEST(test_ground_rejects_the_device_key);
  return UNITY_END();
}
