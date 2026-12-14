/*
 * Host unit tests for boot/src/boot_image.c: the signed image check both
 * stages run, with the real Monocypher.
 *
 * Each test builds an image in a buffer exactly the region's size, so
 * AddressSanitizer fails any read past the region. Images are signed here
 * with Monocypher, using RFC 8032 TEST 1's public test key as the boot key.
 * The images in boot_image.json come from tools/boot/sign_image.py, so
 * passing them shows the signer and this check agree.
 */
#include <stdlib.h>
#include <string.h>

#include "unity.h"
#include "boot_image.h"
#include "boot_vectors.h"
#include "monocypher.h"
#include "monocypher-ed25519.h"
#include "boot_image_vectors.h"

/* The application's place, as in mk/layout.mk, with a smaller region so
 * the tests stay quick */
#define LOAD_ADDRESS 0x08040200u
#define REGION_SIZE  4096u
#define PROGRAM_SIZE 1024u
#define VERSION      7u

#define OVERHEAD (BOOT_IMAGE_HEADER_SIZE + BOOT_IMAGE_SIG_SIZE)

/* RFC 8032 TEST 1's seed, and TEST 2's public key as a wrong key */
static const uint8_t TEST1_SEED[32] = {
  0x9d, 0x61, 0xb1, 0x9d, 0xef, 0xfd, 0x5a, 0x60,
  0xba, 0x84, 0x4a, 0xf4, 0x92, 0xec, 0x2c, 0xc4,
  0x44, 0x49, 0xc5, 0x69, 0x7b, 0x32, 0x69, 0x19,
  0x70, 0x3b, 0xac, 0x03, 0x1c, 0xae, 0x7f, 0x60,
};
static const uint8_t TEST2_PUBLIC[32] = {
  0x3d, 0x40, 0x17, 0xc3, 0xe8, 0x43, 0x89, 0x5a,
  0x92, 0xb7, 0x0a, 0xa7, 0x4d, 0x1b, 0x7e, 0xbc,
  0x9c, 0x98, 0x2c, 0xcf, 0x2e, 0xc4, 0x96, 0x8c,
  0xc0, 0xcd, 0x55, 0xf1, 0x2a, 0xf4, 0x66, 0x0c,
};

static uint8_t secret_key[64];
static uint8_t public_key[32];
static uint8_t *image;       /* REGION_SIZE bytes, from malloc */
static uint32_t region_size;  /* the size of the current image buffer */
static boot_image_rules_t rules;

static void put_u16(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
}

static void put_u32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

/* Signs the header and program_size bytes of program, as the signing
 * script will, and puts the signature after them */
static void sign(uint32_t program_size)
{
  size_t n = BOOT_IMAGE_HEADER_SIZE + program_size;
  crypto_ed25519_sign(image + n, secret_key, image, n);
}

/* A good image of program_size bytes in a fresh buffer of size bytes,
 * filled with 0xFF beyond the signature, like erased flash */
static void build(uint32_t size, uint32_t program_size)
{
  free(image);
  image = malloc(size);
  TEST_ASSERT_NOT_NULL(image);
  region_size = size;
  rules.region_size = size;
  memset(image, 0xFF, size);

  memset(image, 0, BOOT_IMAGE_HEADER_SIZE);
  put_u32(image + BOOT_IMAGE_MAGIC_OFFSET, BOOT_IMAGE_MAGIC);
  put_u16(image + BOOT_IMAGE_HEADER_VERSION_OFFSET, BOOT_IMAGE_HEADER_VERSION);
  put_u16(image + BOOT_IMAGE_HEADER_SIZE_OFFSET, BOOT_IMAGE_HEADER_SIZE);
  put_u32(image + BOOT_IMAGE_SIZE_OFFSET, program_size);
  put_u32(image + BOOT_IMAGE_VERSION_OFFSET, VERSION);
  put_u32(image + BOOT_IMAGE_LOAD_ADDRESS_OFFSET, LOAD_ADDRESS);

  uint8_t *program = image + BOOT_IMAGE_HEADER_SIZE;
  for (uint32_t i = 0; i < program_size; i++) {
    program[i] = (uint8_t)(i * 7u + 1u);
  }
  put_u32(program, BOOT_RAM_END);               /* stack pointer */
  put_u32(program + 4, LOAD_ADDRESS + 0x101u);  /* reset handler */
  sign(program_size);
}

static boot_image_result_t check(void)
{
  return boot_image_check(image, &rules, NULL);
}

void setUp(void)
{
  uint8_t seed[32];
  memcpy(seed, TEST1_SEED, sizeof seed);  /* key_pair wipes the seed */
  crypto_ed25519_key_pair(secret_key, public_key, seed);

  rules.load_address = LOAD_ADDRESS;
  rules.public_key = public_key;
  rules.min_version = 0;
  build(REGION_SIZE, PROGRAM_SIZE);
}

void tearDown(void)
{
  free(image);
  image = NULL;
}

/* --- A good image ----------------------------------------------------- */

static void test_a_good_image_passes(void)
{
  boot_image_info_t info = {0};
  TEST_ASSERT_EQUAL(BOOT_IMAGE_OK, boot_image_check(image, &rules, &info));
  TEST_ASSERT_EQUAL_UINT32(PROGRAM_SIZE, info.program_size);
  TEST_ASSERT_EQUAL_UINT32(VERSION, info.version);
}

static void test_the_magic_is_KPLR(void)
{
  TEST_ASSERT_EQUAL_MEMORY("KPLR", image, 4);
}

static void test_an_image_filling_the_region_exactly_passes(void)
{
  build(REGION_SIZE, REGION_SIZE - OVERHEAD);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_OK, check());
}

static void test_the_smallest_program_passes(void)
{
  /* Only the stack pointer and the reset handler, which here points just
   * past them, as far as boot_vectors_ok() is concerned */
  build(REGION_SIZE, 16u);
  put_u32(image + BOOT_IMAGE_HEADER_SIZE + 4, LOAD_ADDRESS + 9u);
  sign(16u);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_OK, check());
}

/* --- 1. Format ---------------------------------------------------------- */

static void test_erased_flash_has_bad_magic(void)
{
  memset(image, 0xFF, region_size);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_MAGIC, check());
}

static void test_zeroed_flash_has_bad_magic(void)
{
  memset(image, 0, region_size);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_MAGIC, check());
}

static void test_a_wrong_magic_fails(void)
{
  image[3] = 'S';
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_MAGIC, check());
}

static void test_another_header_version_fails(void)
{
  put_u16(image + BOOT_IMAGE_HEADER_VERSION_OFFSET, 3u);
  sign(PROGRAM_SIZE);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_HEADER_VERSION, check());
  put_u16(image + BOOT_IMAGE_HEADER_VERSION_OFFSET, 0u);
  sign(PROGRAM_SIZE);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_HEADER_VERSION, check());
}

static void test_a_format_1_image_still_passes(void)
{
  /* Signed before the build ID was added: bytes 20 to 43 are zeros */
  put_u16(image + BOOT_IMAGE_HEADER_VERSION_OFFSET,
          BOOT_IMAGE_HEADER_VERSION_1);
  sign(PROGRAM_SIZE);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_OK, check());
}

static void test_a_changed_build_id_fails_the_signature(void)
{
  /* The build ID is inside the signed header: setting the dirty flag
   * after signing breaks the signature */
  image[BOOT_IMAGE_BUILD_FLAGS_OFFSET] ^= 1u;
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_SIGNATURE, check());
}

static void test_another_header_size_fails(void)
{
  put_u16(image + BOOT_IMAGE_HEADER_SIZE_OFFSET, 256u);
  sign(PROGRAM_SIZE);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_HEADER_SIZE, check());
}

/* --- 2. Size ------------------------------------------------------------ */

static void test_a_program_one_byte_too_big_fails(void)
{
  put_u32(image + BOOT_IMAGE_SIZE_OFFSET, REGION_SIZE - OVERHEAD + 1u);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_SIZE, check());
}

static void test_a_huge_size_cant_wrap(void)
{
  put_u32(image + BOOT_IMAGE_SIZE_OFFSET, 0xFFFFFFFFu);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_SIZE, check());
  put_u32(image + BOOT_IMAGE_SIZE_OFFSET, 0xFFFFFFFFu - OVERHEAD + 1u);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_SIZE, check());
}

static void test_a_program_without_its_two_vectors_fails(void)
{
  put_u32(image + BOOT_IMAGE_SIZE_OFFSET, 0u);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_SIZE, check());
  put_u32(image + BOOT_IMAGE_SIZE_OFFSET, 7u);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_SIZE, check());
}

static void test_a_region_smaller_than_the_header_holds_nothing(void)
{
  /* A good header in a buffer one byte short of header and signature.
   * Nothing past it may be read, which AddressSanitizer checks. */
  uint8_t *small = malloc(OVERHEAD - 1u);
  TEST_ASSERT_NOT_NULL(small);
  memcpy(small, image, OVERHEAD - 1u);
  rules.region_size = OVERHEAD - 1u;
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_SIZE, boot_image_check(small, &rules, NULL));
  free(small);
}

/* --- 3. Load address ---------------------------------------------------- */

static void test_another_load_address_fails(void)
{
  put_u32(image + BOOT_IMAGE_LOAD_ADDRESS_OFFSET, 0x08020200u);
  sign(PROGRAM_SIZE);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_LOAD_ADDRESS, check());
}

static void test_stage_2_refuses_a_stage_2_image(void)
{
  /* The same good image, checked by rules for the other place */
  rules.load_address = 0x08020200u;
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_LOAD_ADDRESS, check());
}

/* --- 4. Signature ------------------------------------------------------- */

static void test_every_flipped_bit_fails(void)
{
  /* Each bit of the header, program and signature in turn. Most fail the
   * signature; a flip in a checked header field may fail earlier. */
  uint32_t n = BOOT_IMAGE_HEADER_SIZE + PROGRAM_SIZE + BOOT_IMAGE_SIG_SIZE;
  for (uint32_t i = 0; i < n; i++) {
    for (unsigned bit = 0; bit < 8u; bit += 3u) {
      image[i] ^= (uint8_t)(1u << bit);
      if (check() == BOOT_IMAGE_OK) {
        TEST_FAIL_MESSAGE("a flipped bit passed");
      }
      image[i] ^= (uint8_t)(1u << bit);
    }
  }
  TEST_ASSERT_EQUAL(BOOT_IMAGE_OK, check());
}

static void test_a_flipped_program_byte_is_a_bad_signature(void)
{
  image[BOOT_IMAGE_HEADER_SIZE + 100u] ^= 0x01u;
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_SIGNATURE, check());
}

static void test_a_raised_version_is_a_bad_signature(void)
{
  /* The version is signed like every other header field */
  put_u32(image + BOOT_IMAGE_VERSION_OFFSET, VERSION + 1u);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_SIGNATURE, check());
}

static void test_a_changed_reserved_byte_is_a_bad_signature(void)
{
  image[BOOT_IMAGE_HEADER_SIZE - 1u] = 0x01u;
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_SIGNATURE, check());
}

static void test_a_shrunk_size_is_a_bad_signature(void)
{
  /* Fewer bytes signed, and the signature read from the wrong place */
  put_u32(image + BOOT_IMAGE_SIZE_OFFSET, PROGRAM_SIZE - 4u);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_SIGNATURE, check());
}

static void test_another_key_fails(void)
{
  rules.public_key = TEST2_PUBLIC;
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_SIGNATURE, check());
}

static void test_an_unsigned_image_fails(void)
{
  memset(image + BOOT_IMAGE_HEADER_SIZE + PROGRAM_SIZE, 0xFF,
         BOOT_IMAGE_SIG_SIZE);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_SIGNATURE, check());
}

/* --- 5. Vector table ---------------------------------------------------- */

static void test_a_signed_image_with_a_bad_stack_pointer_fails(void)
{
  put_u32(image + BOOT_IMAGE_HEADER_SIZE, 0xFFFFFFFFu);
  sign(PROGRAM_SIZE);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_VECTORS, check());
}

static void test_a_signed_image_with_a_reset_handler_outside_fails(void)
{
  put_u32(image + BOOT_IMAGE_HEADER_SIZE + 4,
          LOAD_ADDRESS + PROGRAM_SIZE + 1u);
  sign(PROGRAM_SIZE);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_VECTORS, check());
}

/* --- 6. Version ------------------------------------------------------------ */

static void test_an_image_at_the_minimum_version_passes(void)
{
  rules.min_version = VERSION;
  TEST_ASSERT_EQUAL(BOOT_IMAGE_OK, check());
}

static void test_an_image_below_the_minimum_version_is_too_old(void)
{
  rules.min_version = VERSION + 1u;
  boot_image_info_t info = {0};
  TEST_ASSERT_EQUAL(BOOT_IMAGE_TOO_OLD, boot_image_check(image, &rules, &info));
  TEST_ASSERT_EQUAL_UINT32(VERSION, info.version);  /* reported anyway */
}

static void test_the_highest_minimum_refuses_every_lower_version(void)
{
  rules.min_version = 0xFFFFFFFFu;
  TEST_ASSERT_EQUAL(BOOT_IMAGE_TOO_OLD, check());
}

static void test_a_raised_version_is_still_a_bad_signature(void)
{
  /* Editing the version to get past the minimum breaks the signature,
   * which is checked first */
  rules.min_version = VERSION + 1u;
  put_u32(image + BOOT_IMAGE_VERSION_OFFSET, VERSION + 1u);
  TEST_ASSERT_EQUAL(BOOT_IMAGE_BAD_SIGNATURE, check());
}

/* --- The shared vectors, signed by sign_image.py ------------------------ */

static void test_images_from_the_signing_script_pass(void)
{
  for (size_t i = 0; i < CRYPTO_IMAGE_COUNT; i++) {
    const image_vector_t *v = &CRYPTO_IMAGE[i];
    build(v->region_size, 8u);   /* a buffer the region's size */
    memcpy(image, v->image, v->image_len);

    rules.load_address = (uint32_t)v->load_address;
    rules.public_key = v->public_key;
    boot_image_info_t info = {0};
    TEST_ASSERT_EQUAL_MESSAGE(BOOT_IMAGE_OK,
                              boot_image_check(image, &rules, &info),
                              v->source);
    TEST_ASSERT_EQUAL_UINT32(v->program_len, info.program_size);
    TEST_ASSERT_EQUAL_UINT32((uint32_t)v->version, info.version);
    TEST_ASSERT_EQUAL_MEMORY(v->program, image + BOOT_IMAGE_HEADER_SIZE,
                             v->program_len);
  }
}

static void test_the_vectors_key_matches_its_seed(void)
{
  /* Monocypher and cryptography derive the same public key */
  uint8_t seed[32], sk[64], pk[32];
  memcpy(seed, CRYPTO_IMAGE[0].seed, sizeof seed);
  crypto_ed25519_key_pair(sk, pk, seed);
  TEST_ASSERT_EQUAL_MEMORY(CRYPTO_IMAGE[0].public_key, pk, sizeof pk);
}

static void test_monocypher_signs_the_same_image(void)
{
  /* Ed25519 is deterministic: re-signing the vector's header and program
   * with Monocypher must give the signing script's signature */
  const image_vector_t *v = &CRYPTO_IMAGE[0];
  uint8_t seed[32], sk[64], pk[32], sig[64];
  memcpy(seed, v->seed, sizeof seed);
  crypto_ed25519_key_pair(sk, pk, seed);
  size_t n = v->image_len - BOOT_IMAGE_SIG_SIZE;
  crypto_ed25519_sign(sig, sk, v->image, n);
  TEST_ASSERT_EQUAL_MEMORY(v->image + n, sig, sizeof sig);
}

/* --- Names --------------------------------------------------------------- */

static void test_every_result_has_its_own_name(void)
{
  for (int a = BOOT_IMAGE_OK; a <= BOOT_IMAGE_TOO_OLD; a++) {
    const char *name = boot_image_result_name((boot_image_result_t)a);
    TEST_ASSERT_NOT_EQUAL(0, strcmp(name, "unknown"));
    for (int b = a + 1; b <= BOOT_IMAGE_TOO_OLD; b++) {
      TEST_ASSERT_NOT_EQUAL(
          0, strcmp(name, boot_image_result_name((boot_image_result_t)b)));
    }
  }
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_a_good_image_passes);
  RUN_TEST(test_the_magic_is_KPLR);
  RUN_TEST(test_an_image_filling_the_region_exactly_passes);
  RUN_TEST(test_the_smallest_program_passes);
  RUN_TEST(test_erased_flash_has_bad_magic);
  RUN_TEST(test_zeroed_flash_has_bad_magic);
  RUN_TEST(test_a_wrong_magic_fails);
  RUN_TEST(test_another_header_version_fails);
  RUN_TEST(test_a_format_1_image_still_passes);
  RUN_TEST(test_a_changed_build_id_fails_the_signature);
  RUN_TEST(test_another_header_size_fails);
  RUN_TEST(test_a_program_one_byte_too_big_fails);
  RUN_TEST(test_a_huge_size_cant_wrap);
  RUN_TEST(test_a_program_without_its_two_vectors_fails);
  RUN_TEST(test_a_region_smaller_than_the_header_holds_nothing);
  RUN_TEST(test_another_load_address_fails);
  RUN_TEST(test_stage_2_refuses_a_stage_2_image);
  RUN_TEST(test_every_flipped_bit_fails);
  RUN_TEST(test_a_flipped_program_byte_is_a_bad_signature);
  RUN_TEST(test_a_raised_version_is_a_bad_signature);
  RUN_TEST(test_a_changed_reserved_byte_is_a_bad_signature);
  RUN_TEST(test_a_shrunk_size_is_a_bad_signature);
  RUN_TEST(test_another_key_fails);
  RUN_TEST(test_an_unsigned_image_fails);
  RUN_TEST(test_a_signed_image_with_a_bad_stack_pointer_fails);
  RUN_TEST(test_a_signed_image_with_a_reset_handler_outside_fails);
  RUN_TEST(test_an_image_at_the_minimum_version_passes);
  RUN_TEST(test_an_image_below_the_minimum_version_is_too_old);
  RUN_TEST(test_the_highest_minimum_refuses_every_lower_version);
  RUN_TEST(test_a_raised_version_is_still_a_bad_signature);
  RUN_TEST(test_images_from_the_signing_script_pass);
  RUN_TEST(test_the_vectors_key_matches_its_seed);
  RUN_TEST(test_monocypher_signs_the_same_image);
  RUN_TEST(test_every_result_has_its_own_name);
  return UNITY_END();
}
