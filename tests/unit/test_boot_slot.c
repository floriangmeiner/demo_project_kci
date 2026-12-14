/*
 * Host unit tests for boot/src/boot_slot.c: finding where an image's
 * signature is, and telling whether two images are the same, for the slot
 * LEDs. The flash reads in boot_slot_flash.c run only on the board.
 */
#include <string.h>

#include "unity.h"
#include "boot_slot.h"

/* The application's region, as in mk/layout.mk */
#define REGION 786432u

static uint8_t header[BOOT_SLOT_HEADER_BYTES];

static void put_u32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

/* A header as tools/boot/sign_image.py writes it */
static void make_header(uint32_t program_size, uint32_t version)
{
  memset(header, 0, sizeof header);
  memcpy(header, "KPLR", 4);
  header[4] = 2;      /* header format */
  header[6] = 0x00;   /* header size 512, little-endian */
  header[7] = 0x02;
  put_u32(&header[8], program_size);
  put_u32(&header[12], version);
  put_u32(&header[16], 0x08040200u);
}

void setUp(void)
{
  make_header(133328u, 3u);
}

void tearDown(void)
{
}

static void test_the_signature_follows_the_header_and_program(void)
{
  uint32_t offset = 0;
  TEST_ASSERT_TRUE(boot_slot_signature_offset(header, REGION, &offset));
  TEST_ASSERT_EQUAL_UINT32(512u + 133328u, offset);
}

static void test_an_image_that_fills_the_region_exactly_fits(void)
{
  make_header(REGION - 512u - 64u, 3u);
  uint32_t offset = 0;
  TEST_ASSERT_TRUE(boot_slot_signature_offset(header, REGION, &offset));
  TEST_ASSERT_EQUAL_UINT32(REGION - 64u, offset);
}

static void test_an_image_one_byte_too_big_is_refused(void)
{
  make_header(REGION - 512u - 64u + 1u, 3u);
  uint32_t offset = 0;
  TEST_ASSERT_FALSE(boot_slot_signature_offset(header, REGION, &offset));
}

static void test_a_huge_program_size_cannot_wrap(void)
{
  make_header(0xFFFFFFFFu, 3u);
  uint32_t offset = 0;
  TEST_ASSERT_FALSE(boot_slot_signature_offset(header, REGION, &offset));
}

static void test_erased_flash_is_not_an_image(void)
{
  memset(header, 0xFF, sizeof header);
  uint32_t offset = 0;
  TEST_ASSERT_FALSE(boot_slot_signature_offset(header, REGION, &offset));
}

static void test_a_wrong_magic_format_or_header_size_is_refused(void)
{
  uint32_t offset = 0;
  header[0] = 'X';
  TEST_ASSERT_FALSE(boot_slot_signature_offset(header, REGION, &offset));
  make_header(1000u, 3u);
  header[4] = 3;
  TEST_ASSERT_FALSE(boot_slot_signature_offset(header, REGION, &offset));
  make_header(1000u, 3u);
  header[7] = 0x01;  /* 256 */
  TEST_ASSERT_FALSE(boot_slot_signature_offset(header, REGION, &offset));
}

static void test_a_format_1_header_still_gives_its_signature_offset(void)
{
  /* Images signed before the build ID was added */
  uint32_t offset = 0;
  make_header(1000u, 3u);
  header[4] = 1;
  TEST_ASSERT_TRUE(boot_slot_signature_offset(header, REGION, &offset));
  TEST_ASSERT_EQUAL_UINT32(512u + 1000u, offset);
}

static void test_the_same_header_and_signature_are_the_same_image(void)
{
  uint8_t sig[BOOT_IMAGE_SIG_SIZE];
  memset(sig, 0x5A, sizeof sig);
  uint8_t header_copy[BOOT_SLOT_HEADER_BYTES];
  uint8_t sig_copy[BOOT_IMAGE_SIG_SIZE];
  memcpy(header_copy, header, sizeof header);
  memcpy(sig_copy, sig, sizeof sig);
  TEST_ASSERT_TRUE(boot_slot_same_image(header, sig, header_copy, sig_copy));
}

static void test_any_different_byte_is_a_different_image(void)
{
  uint8_t sig[BOOT_IMAGE_SIG_SIZE];
  memset(sig, 0x5A, sizeof sig);
  for (unsigned i = 0; i < BOOT_SLOT_HEADER_BYTES; i++) {
    uint8_t other[BOOT_SLOT_HEADER_BYTES];
    memcpy(other, header, sizeof other);
    other[i] ^= 1u;
    TEST_ASSERT_FALSE(boot_slot_same_image(header, sig, other, sig));
  }
  for (unsigned i = 0; i < BOOT_IMAGE_SIG_SIZE; i++) {
    uint8_t other[BOOT_IMAGE_SIG_SIZE];
    memcpy(other, sig, sizeof other);
    other[i] ^= 1u;
    TEST_ASSERT_FALSE(boot_slot_same_image(header, sig, header, other));
  }
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_the_signature_follows_the_header_and_program);
  RUN_TEST(test_an_image_that_fills_the_region_exactly_fits);
  RUN_TEST(test_an_image_one_byte_too_big_is_refused);
  RUN_TEST(test_a_huge_program_size_cannot_wrap);
  RUN_TEST(test_erased_flash_is_not_an_image);
  RUN_TEST(test_a_wrong_magic_format_or_header_size_is_refused);
  RUN_TEST(test_a_format_1_header_still_gives_its_signature_offset);
  RUN_TEST(test_the_same_header_and_signature_are_the_same_image);
  RUN_TEST(test_any_different_byte_is_a_different_image);
  return UNITY_END();
}
