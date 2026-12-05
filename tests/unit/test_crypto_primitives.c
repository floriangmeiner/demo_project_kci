/*
 * Host unit tests for the Monocypher functions the link uses, against
 * published test vectors.
 *
 * The vectors come from tests/vectors/crypto_primitives.json, through the
 * header tests/unit/Makefile generates from it. The ground station's Python
 * tests check its own crypto library against the same file, so both ends of
 * the link are checked against the same answers. See
 * documentation/link_security.md#testing.
 */
#include <string.h>

#include "unity.h"
#include "monocypher.h"
#include "monocypher-ed25519.h"
#include "crypto_primitives_vectors.h"

void setUp(void) {}
void tearDown(void) {}

/* --- X25519 (RFC 7748) ---------------------------------------------------- */

static void test_x25519_vectors(void)
{
  for (size_t i = 0; i < CRYPTO_X25519_COUNT; i++) {
    const x25519_vector_t *v = &CRYPTO_X25519[i];
    uint8_t out[32];
    crypto_x25519(out, v->scalar, v->u);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->out, out, 32, v->source);
  }
}

static void test_x25519_iterated(void)
{
  for (size_t i = 0; i < CRYPTO_X25519_ITERATED_COUNT; i++) {
    const x25519_iterated_vector_t *v = &CRYPTO_X25519_ITERATED[i];
    /* RFC 7748 section 5.2: k and u both start as the base point, 9 */
    uint8_t k[32] = { 9 }, u[32] = { 9 }, r[32];
    for (long n = 0; n < v->iterations; n++) {
      crypto_x25519(r, k, u);
      memcpy(u, k, 32);
      memcpy(k, r, 32);
    }
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->out, k, 32, v->source);
  }
}

static void test_x25519_diffie_hellman(void)
{
  const x25519_dh_vector_t *v = &CRYPTO_X25519_DH[0];
  uint8_t pub[32], shared_a[32], shared_b[32];

  crypto_x25519_public_key(pub, v->alice_private);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(v->alice_public, pub, 32);
  crypto_x25519_public_key(pub, v->bob_private);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(v->bob_public, pub, 32);

  crypto_x25519(shared_a, v->alice_private, v->bob_public);
  crypto_x25519(shared_b, v->bob_private, v->alice_public);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(v->shared, shared_a, 32);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(v->shared, shared_b, 32);
}

/* --- Ed25519 (RFC 8032) --------------------------------------------------- */

static void test_ed25519_keys_and_signatures(void)
{
  for (size_t i = 0; i < CRYPTO_ED25519_COUNT; i++) {
    const ed25519_vector_t *v = &CRYPTO_ED25519[i];
    uint8_t seed[32], secret[64], pub[32], sig[64];

    /* crypto_ed25519_key_pair() wipes the seed it's given, so pass a copy */
    memcpy(seed, v->seed, 32);
    crypto_ed25519_key_pair(secret, pub, seed);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->public, pub, 32, v->source);

    crypto_ed25519_sign(sig, secret, v->message, v->message_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->signature, sig, 64, v->source);

    TEST_ASSERT_EQUAL_INT_MESSAGE(0, crypto_ed25519_check(v->signature,
                                  v->public, v->message, v->message_len),
                                  v->source);
    crypto_wipe(secret, sizeof(secret));
  }
}

static void test_ed25519_rejects_any_flipped_bit(void)
{
  /* Every bit of the signature, and every bit of a non-empty message */
  for (size_t i = 0; i < CRYPTO_ED25519_COUNT; i++) {
    const ed25519_vector_t *v = &CRYPTO_ED25519[i];
    uint8_t sig[64];
    for (size_t bit = 0; bit < 64u * 8u; bit++) {
      memcpy(sig, v->signature, 64);
      sig[bit / 8u] ^= (uint8_t)(1u << (bit % 8u));
      TEST_ASSERT_EQUAL_INT_MESSAGE(-1, crypto_ed25519_check(sig, v->public,
                                    v->message, v->message_len), v->source);
    }
    if (v->message_len == 0u || v->message_len > 64u) {
      continue;   /* the 1023-byte message would take long for no gain */
    }
    uint8_t msg[64];
    for (size_t bit = 0; bit < v->message_len * 8u; bit++) {
      memcpy(msg, v->message, v->message_len);
      msg[bit / 8u] ^= (uint8_t)(1u << (bit % 8u));
      TEST_ASSERT_EQUAL_INT_MESSAGE(-1, crypto_ed25519_check(v->signature,
                                    v->public, msg, v->message_len),
                                    v->source);
    }
  }
}

static void test_ed25519_rejects_another_key(void)
{
  const ed25519_vector_t *a = &CRYPTO_ED25519[0];
  const ed25519_vector_t *b = &CRYPTO_ED25519[1];
  TEST_ASSERT_EQUAL_INT(-1, crypto_ed25519_check(a->signature, b->public,
                                                 a->message, a->message_len));
}

/* --- ChaCha20-Poly1305 (RFC 8439) ----------------------------------------- */

/* The link's way of using it: one message per crypto_aead_init_ietf() call,
 * with the nonce given explicitly (link_security.md, Secured packets) */
static void test_aead_encrypts_to_vector(void)
{
  for (size_t i = 0; i < CRYPTO_CHACHA20_POLY1305_COUNT; i++) {
    const chacha20_poly1305_vector_t *v = &CRYPTO_CHACHA20_POLY1305[i];
    uint8_t ct[512], tag[16];
    crypto_aead_ctx ctx;
    TEST_ASSERT_TRUE(v->plaintext_len <= sizeof(ct));

    crypto_aead_init_ietf(&ctx, v->key, v->nonce);
    crypto_aead_write(&ctx, ct, tag, v->aad, v->aad_len,
                      v->plaintext, v->plaintext_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->ciphertext, ct, v->ciphertext_len,
                                         v->source);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->tag, tag, 16, v->source);
    crypto_wipe(&ctx, sizeof(ctx));
  }
}

static void test_aead_decrypts_vector(void)
{
  for (size_t i = 0; i < CRYPTO_CHACHA20_POLY1305_COUNT; i++) {
    const chacha20_poly1305_vector_t *v = &CRYPTO_CHACHA20_POLY1305[i];
    uint8_t pt[512];
    crypto_aead_ctx ctx;

    crypto_aead_init_ietf(&ctx, v->key, v->nonce);
    TEST_ASSERT_EQUAL_INT_MESSAGE(0, crypto_aead_read(&ctx, pt, v->tag,
                                  v->aad, v->aad_len, v->ciphertext,
                                  v->ciphertext_len), v->source);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->plaintext, pt, v->plaintext_len,
                                         v->source);
    crypto_wipe(&ctx, sizeof(ctx));
  }
}

/* A flipped bit anywhere the tag covers must fail the check */
static int aead_read_with_flip(const chacha20_poly1305_vector_t *v,
                               int part, size_t bit)
{
  uint8_t ct[512], aad[64], tag[16], pt[512];
  memcpy(ct, v->ciphertext, v->ciphertext_len);
  memcpy(aad, v->aad, v->aad_len);
  memcpy(tag, v->tag, 16);
  uint8_t *target = part == 0 ? ct : part == 1 ? aad : tag;
  target[bit / 8u] ^= (uint8_t)(1u << (bit % 8u));

  crypto_aead_ctx ctx;
  crypto_aead_init_ietf(&ctx, v->key, v->nonce);
  return crypto_aead_read(&ctx, pt, tag, aad, v->aad_len, ct,
                          v->ciphertext_len);
}

static void test_aead_rejects_any_flipped_bit(void)
{
  const chacha20_poly1305_vector_t *v = &CRYPTO_CHACHA20_POLY1305[0];
  TEST_ASSERT_TRUE(v->aad_len <= 64u);
  const size_t bits[3] = { v->ciphertext_len * 8u, v->aad_len * 8u, 128u };
  for (int part = 0; part < 3; part++) {
    for (size_t bit = 0; bit < bits[part]; bit++) {
      TEST_ASSERT_EQUAL_INT(-1, aead_read_with_flip(v, part, bit));
    }
  }
}

static void test_aead_rejects_another_nonce(void)
{
  const chacha20_poly1305_vector_t *v = &CRYPTO_CHACHA20_POLY1305[0];
  uint8_t nonce[12], pt[512];
  memcpy(nonce, v->nonce, 12);
  nonce[11] ^= 1u;   /* the next sequence number, as the link would use */

  crypto_aead_ctx ctx;
  crypto_aead_init_ietf(&ctx, v->key, nonce);
  TEST_ASSERT_EQUAL_INT(-1, crypto_aead_read(&ctx, pt, v->tag, v->aad,
                                             v->aad_len, v->ciphertext,
                                             v->ciphertext_len));
}

/* --- HMAC-SHA-512 (RFC 4231) and HKDF-SHA-512 ----------------------------- */

static void test_hmac_sha512_vectors(void)
{
  for (size_t i = 0; i < CRYPTO_HMAC_SHA512_COUNT; i++) {
    const hmac_sha512_vector_t *v = &CRYPTO_HMAC_SHA512[i];
    uint8_t mac[64];
    crypto_sha512_hmac(mac, v->key, v->key_len, v->data, v->data_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->hmac_sha512, mac, 64, v->source);
  }
}

static void test_hkdf_sha512_vectors(void)
{
  for (size_t i = 0; i < CRYPTO_HKDF_SHA512_COUNT; i++) {
    const hkdf_sha512_vector_t *v = &CRYPTO_HKDF_SHA512[i];
    uint8_t prk[64], okm[128];
    TEST_ASSERT_TRUE(v->okm_len <= sizeof(okm));

    /* Extract then expand separately, as the key schedule does */
    crypto_sha512_hmac(prk, v->salt, v->salt_len, v->ikm, v->ikm_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->prk, prk, 64, v->source);
    crypto_sha512_hkdf_expand(okm, v->okm_len, prk, sizeof(prk),
                              v->info, v->info_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->okm, okm, v->okm_len, v->source);

    /* And in one call */
    memset(okm, 0, sizeof(okm));
    crypto_sha512_hkdf(okm, v->okm_len, v->ikm, v->ikm_len, v->salt,
                       v->salt_len, v->info, v->info_len);
    TEST_ASSERT_EQUAL_HEX8_ARRAY_MESSAGE(v->okm, okm, v->okm_len, v->source);
  }
}

/* --- Wiping and comparing ------------------------------------------------- */

static void test_wipe_zeroes(void)
{
  uint8_t secret[32];
  memset(secret, 0xa5, sizeof(secret));
  crypto_wipe(secret, sizeof(secret));
  for (size_t i = 0; i < sizeof(secret); i++) {
    TEST_ASSERT_EQUAL_HEX8(0, secret[i]);
  }
}

static void test_verify32_finds_any_difference(void)
{
  uint8_t a[32], b[32];
  memset(a, 0x5a, sizeof(a));
  memcpy(b, a, sizeof(b));
  TEST_ASSERT_EQUAL_INT(0, crypto_verify32(a, b));
  for (size_t bit = 0; bit < 256u; bit++) {
    memcpy(b, a, sizeof(b));
    b[bit / 8u] ^= (uint8_t)(1u << (bit % 8u));
    TEST_ASSERT_EQUAL_INT(-1, crypto_verify32(a, b));
  }
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_x25519_vectors);
  RUN_TEST(test_x25519_iterated);
  RUN_TEST(test_x25519_diffie_hellman);
  RUN_TEST(test_ed25519_keys_and_signatures);
  RUN_TEST(test_ed25519_rejects_any_flipped_bit);
  RUN_TEST(test_ed25519_rejects_another_key);
  RUN_TEST(test_aead_encrypts_to_vector);
  RUN_TEST(test_aead_decrypts_vector);
  RUN_TEST(test_aead_rejects_any_flipped_bit);
  RUN_TEST(test_aead_rejects_another_nonce);
  RUN_TEST(test_hmac_sha512_vectors);
  RUN_TEST(test_hkdf_sha512_vectors);
  RUN_TEST(test_wipe_zeroes);
  RUN_TEST(test_verify32_finds_any_difference);
  return UNITY_END();
}
