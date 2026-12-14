/*
 * test_boot_build.c: reading an image's version and build ID from its
 * header, as tools/boot/sign_image.py writes it.
 */
#include <string.h>

#include "unity.h"
#include "boot_build.h"

static uint8_t header[BOOT_BUILD_HEADER_BYTES];

static void put_u32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

/* A format 2 header for version, with commit 3f2a9c1e 0102... */
static void make_header(uint32_t version, uint32_t flags)
{
  memset(header, 0, sizeof header);
  memcpy(header, "KPLR", 4);
  header[4] = 2;      /* header format */
  header[6] = 0x00;   /* header size 512, little-endian */
  header[7] = 0x02;
  put_u32(&header[8], 1000u);
  put_u32(&header[12], version);
  put_u32(&header[16], 0x08040200u);
  put_u32(&header[BOOT_IMAGE_BUILD_FLAGS_OFFSET], flags);
  static const uint8_t commit[4] = {0x3f, 0x2a, 0x9c, 0x1e};
  memcpy(&header[BOOT_IMAGE_COMMIT_OFFSET], commit, sizeof commit);
  for (uint32_t i = 4; i < BOOT_IMAGE_COMMIT_SIZE; i++) {
    header[BOOT_IMAGE_COMMIT_OFFSET + i] = (uint8_t)i;
  }
}

void setUp(void)
{
  make_header(0x00010002u, 0u);
}

void tearDown(void)
{
}

static void test_the_build_id_is_read_from_format_2(void)
{
  boot_build_t build;
  TEST_ASSERT_TRUE(boot_build_read(header, &build));
  TEST_ASSERT_EQUAL_HEX32(0x00010002u, build.version);
  TEST_ASSERT_TRUE(build.recorded);
  TEST_ASSERT_FALSE(build.dirty);
  TEST_ASSERT_EQUAL_HEX8(0x3f, build.commit[0]);
  TEST_ASSERT_EQUAL_HEX8(19u, build.commit[19]);
}

static void test_the_dirty_flag_is_bit_0(void)
{
  boot_build_t build;
  make_header(1u, BOOT_BUILD_DIRTY);
  TEST_ASSERT_TRUE(boot_build_read(header, &build));
  TEST_ASSERT_TRUE(build.dirty);
  make_header(1u, 0xFFFFFFFEu);   /* other bits are not the dirty flag */
  TEST_ASSERT_TRUE(boot_build_read(header, &build));
  TEST_ASSERT_FALSE(build.dirty);
}

static void test_format_1_has_a_version_but_no_build_id(void)
{
  boot_build_t build;
  header[4] = 1;
  TEST_ASSERT_TRUE(boot_build_read(header, &build));
  TEST_ASSERT_EQUAL_HEX32(0x00010002u, build.version);
  TEST_ASSERT_FALSE(build.recorded);
}

static void test_a_header_that_isnt_an_image_is_refused(void)
{
  boot_build_t build;
  header[0] = 'X';
  TEST_ASSERT_FALSE(boot_build_read(header, &build));
  make_header(1u, 0u);
  header[4] = 3;
  TEST_ASSERT_FALSE(boot_build_read(header, &build));
  make_header(1u, 0u);
  header[7] = 0x01;   /* header size 256 */
  TEST_ASSERT_FALSE(boot_build_read(header, &build));
  memset(header, 0xFF, sizeof header);   /* erased flash */
  TEST_ASSERT_FALSE(boot_build_read(header, &build));
}

static void test_the_text_gives_the_semantic_version_and_short_hash(void)
{
  boot_build_t build;
  char text[BOOT_BUILD_TEXT_SIZE];
  TEST_ASSERT_TRUE(boot_build_read(header, &build));
  boot_build_text(&build, text);
  TEST_ASSERT_EQUAL_STRING("0.1.2 3f2a9c1", text);

  build.dirty = true;
  boot_build_text(&build, text);
  TEST_ASSERT_EQUAL_STRING("0.1.2 3f2a9c1-dirty", text);

  build.recorded = false;
  build.version = 4u;
  boot_build_text(&build, text);
  TEST_ASSERT_EQUAL_STRING("0.0.4 no build ID", text);
}

static void test_the_longest_text_fits(void)
{
  boot_build_t build;
  char text[BOOT_BUILD_TEXT_SIZE + 1];
  make_header(0xFFFFFFFFu, BOOT_BUILD_DIRTY);
  TEST_ASSERT_TRUE(boot_build_read(header, &build));
  memset(text, 'X', sizeof text);
  boot_build_text(&build, text);
  TEST_ASSERT_EQUAL_STRING("255.255.65535 3f2a9c1-dirty", text);
  TEST_ASSERT_EQUAL_UINT32(BOOT_BUILD_TEXT_SIZE - 1u, strlen(text));
  TEST_ASSERT_EQUAL_CHAR('X', text[BOOT_BUILD_TEXT_SIZE]);
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_the_build_id_is_read_from_format_2);
  RUN_TEST(test_the_dirty_flag_is_bit_0);
  RUN_TEST(test_format_1_has_a_version_but_no_build_id);
  RUN_TEST(test_a_header_that_isnt_an_image_is_refused);
  RUN_TEST(test_the_text_gives_the_semantic_version_and_short_hash);
  RUN_TEST(test_the_longest_text_fits);
  return UNITY_END();
}
