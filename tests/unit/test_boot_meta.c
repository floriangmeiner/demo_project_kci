/*
 * Host unit tests for boot/src/boot_meta.c: the update metadata's record
 * format, its CRC, and the choice between its two copies. The QSPI reads
 * and writes in boot_meta_flash.c run only on the board.
 */
#include <string.h>

#include "unity.h"
#include "boot_meta.h"

static boot_meta_t meta;
static uint8_t raw[BOOT_META_SIZE];

static void put_u32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)v;
  p[1] = (uint8_t)(v >> 8);
  p[2] = (uint8_t)(v >> 16);
  p[3] = (uint8_t)(v >> 24);
}

/* After changing a field by hand, so only that field is wrong */
static void fix_crc(void)
{
  put_u32(raw + 16, boot_crc32(raw, 16));
}

static boot_meta_t record(uint32_t sequence, uint8_t good, uint8_t pending,
                          uint8_t trial)
{
  boot_meta_t m = { sequence, good, pending, trial };
  return m;
}

void setUp(void)
{
  meta = record(7u, BOOT_SLOT_A, BOOT_SLOT_B, BOOT_SLOT_NONE);
  boot_meta_encode(&meta, raw);
}

void tearDown(void)
{
}

/* --- CRC-32 -------------------------------------------------------------- */

static void test_crc32_matches_the_standard_check_value(void)
{
  /* The check value every CRC-32 (IEEE) implementation gives */
  TEST_ASSERT_EQUAL_HEX32(0xCBF43926u,
                          boot_crc32((const uint8_t *)"123456789", 9));
}

static void test_crc32_of_nothing_is_zero(void)
{
  TEST_ASSERT_EQUAL_HEX32(0u, boot_crc32(NULL, 0));
}

/* --- Encoding ------------------------------------------------------------ */

static void test_the_default_uses_no_slot(void)
{
  boot_meta_t m;
  boot_meta_default(&m);
  TEST_ASSERT_EQUAL_UINT32(0, m.sequence);
  TEST_ASSERT_EQUAL_UINT8(BOOT_SLOT_NONE, m.good_slot);
  TEST_ASSERT_EQUAL_UINT8(BOOT_SLOT_NONE, m.pending_slot);
  TEST_ASSERT_EQUAL_UINT8(BOOT_SLOT_NONE, m.trial_slot);
}

static void test_fields_sit_at_the_documented_offsets(void)
{
  static const uint8_t expected[16] = {
    'K', 'P', 'M', 'D',       /* magic */
    1, 0,                     /* format */
    20, 0,                    /* size */
    7, 0, 0, 0,               /* sequence */
    BOOT_SLOT_A, BOOT_SLOT_B, BOOT_SLOT_NONE,
    0,                        /* reserved */
  };
  TEST_ASSERT_EQUAL_HEX8_ARRAY(expected, raw, sizeof expected);
  uint32_t crc = (uint32_t)raw[16] | ((uint32_t)raw[17] << 8) |
                 ((uint32_t)raw[18] << 16) | ((uint32_t)raw[19] << 24);
  TEST_ASSERT_EQUAL_HEX32(boot_crc32(raw, 16), crc);
}

static void test_a_record_reads_back_as_written(void)
{
  boot_meta_t out = {0};
  TEST_ASSERT_TRUE(boot_meta_decode(raw, &out));
  TEST_ASSERT_EQUAL_UINT32(7, out.sequence);
  TEST_ASSERT_EQUAL_UINT8(BOOT_SLOT_A, out.good_slot);
  TEST_ASSERT_EQUAL_UINT8(BOOT_SLOT_B, out.pending_slot);
  TEST_ASSERT_EQUAL_UINT8(BOOT_SLOT_NONE, out.trial_slot);
}

static void test_every_slot_combination_reads_back(void)
{
  static const uint8_t slots[] = { BOOT_SLOT_A, BOOT_SLOT_B, BOOT_SLOT_NONE };
  for (int g = 0; g < 3; g++) {
    for (int p = 0; p < 3; p++) {
      for (int t = 0; t < 3; t++) {
        boot_meta_t in = record(0xFFFFFFFEu, slots[g], slots[p], slots[t]);
        boot_meta_t out = {0};
        boot_meta_encode(&in, raw);
        TEST_ASSERT_TRUE(boot_meta_decode(raw, &out));
        TEST_ASSERT_EQUAL_MEMORY(&in, &out, sizeof in);
      }
    }
  }
}

/* --- Decoding refuses ---------------------------------------------------- */

static void test_erased_flash_is_not_a_record(void)
{
  memset(raw, 0xFF, sizeof raw);
  TEST_ASSERT_FALSE(boot_meta_decode(raw, &meta));
}

static void test_zeroed_flash_is_not_a_record(void)
{
  memset(raw, 0x00, sizeof raw);
  TEST_ASSERT_FALSE(boot_meta_decode(raw, &meta));
}

static void test_every_flipped_bit_is_refused(void)
{
  for (unsigned i = 0; i < BOOT_META_SIZE * 8u; i++) {
    raw[i / 8u] ^= (uint8_t)(1u << (i % 8u));
    TEST_ASSERT_FALSE_MESSAGE(boot_meta_decode(raw, &meta), "flipped bit");
    raw[i / 8u] ^= (uint8_t)(1u << (i % 8u));
  }
  TEST_ASSERT_TRUE(boot_meta_decode(raw, &meta));
}

static void test_a_wrong_magic_is_refused_even_with_its_crc(void)
{
  raw[0] = 'X';
  fix_crc();
  TEST_ASSERT_FALSE(boot_meta_decode(raw, &meta));
}

static void test_another_format_is_refused_even_with_its_crc(void)
{
  raw[4] = 2;
  fix_crc();
  TEST_ASSERT_FALSE(boot_meta_decode(raw, &meta));
}

static void test_another_size_is_refused_even_with_its_crc(void)
{
  raw[6] = 24;
  fix_crc();
  TEST_ASSERT_FALSE(boot_meta_decode(raw, &meta));
}

static void test_a_set_reserved_byte_is_refused_even_with_its_crc(void)
{
  raw[15] = 1;
  fix_crc();
  TEST_ASSERT_FALSE(boot_meta_decode(raw, &meta));
}

static void test_an_unknown_slot_is_refused_even_with_its_crc(void)
{
  for (int field = 12; field <= 14; field++) {
    setUp();
    raw[field] = 2;
    fix_crc();
    TEST_ASSERT_FALSE(boot_meta_decode(raw, &meta));
  }
}

static void test_a_refused_record_leaves_the_output_alone(void)
{
  boot_meta_t out = record(99u, BOOT_SLOT_B, BOOT_SLOT_B, BOOT_SLOT_B);
  raw[8] ^= 1u;
  TEST_ASSERT_FALSE(boot_meta_decode(raw, &out));
  TEST_ASSERT_EQUAL_UINT32(99, out.sequence);
  TEST_ASSERT_EQUAL_UINT8(BOOT_SLOT_B, out.good_slot);
}

/* --- Choosing a copy ----------------------------------------------------- */

static void test_the_higher_sequence_wins_in_either_copy(void)
{
  bool valid[2] = { true, true };
  boot_meta_t copies[2] = { record(4, 0, 0xFF, 0xFF),
                            record(5, 1, 0xFF, 0xFF) };
  TEST_ASSERT_EQUAL_INT(1, boot_meta_newest(valid, copies));
  copies[0].sequence = 6;
  TEST_ASSERT_EQUAL_INT(0, boot_meta_newest(valid, copies));
}

static void test_copy_0_wins_a_tie(void)
{
  bool valid[2] = { true, true };
  boot_meta_t copies[2] = { record(3, 0, 0xFF, 0xFF),
                            record(3, 1, 0xFF, 0xFF) };
  TEST_ASSERT_EQUAL_INT(0, boot_meta_newest(valid, copies));
}

static void test_an_invalid_copy_is_ignored_whatever_its_sequence(void)
{
  bool valid[2] = { true, false };
  boot_meta_t copies[2] = { record(1, 0, 0xFF, 0xFF),
                            record(9, 1, 0xFF, 0xFF) };
  TEST_ASSERT_EQUAL_INT(0, boot_meta_newest(valid, copies));
  valid[0] = false;
  valid[1] = true;
  TEST_ASSERT_EQUAL_INT(1, boot_meta_newest(valid, copies));
}

static void test_no_valid_copy_is_minus_one(void)
{
  bool valid[2] = { false, false };
  boot_meta_t copies[2] = { record(1, 0, 0xFF, 0xFF),
                            record(2, 1, 0xFF, 0xFF) };
  TEST_ASSERT_EQUAL_INT(-1, boot_meta_newest(valid, copies));
}

static void test_writes_go_to_the_other_copy(void)
{
  TEST_ASSERT_EQUAL_INT(1, boot_meta_write_target(0));
  TEST_ASSERT_EQUAL_INT(0, boot_meta_write_target(1));
  TEST_ASSERT_EQUAL_INT(0, boot_meta_write_target(-1));
}

/* --- Writes and power cuts, acted out on two buffers --------------------- */

static uint8_t flash[2][BOOT_META_SIZE];

static int newest_in_flash(boot_meta_t *out)
{
  bool valid[2];
  boot_meta_t copies[2];
  for (int i = 0; i < 2; i++) {
    valid[i] = boot_meta_decode(flash[i], &copies[i]);
  }
  int n = boot_meta_newest(valid, copies);
  if (n >= 0) {
    *out = copies[n];
  }
  return n;
}

/* As boot_meta_store() does it, stopping after cut_after bytes of the
 * record are programmed, like a power cut; BOOT_META_SIZE for none */
static void store(boot_meta_t m, unsigned cut_after)
{
  boot_meta_t current;
  int newest = newest_in_flash(&current);
  int target = boot_meta_write_target(newest);
  m.sequence = newest < 0 ? 1u : current.sequence + 1u;
  uint8_t bytes[BOOT_META_SIZE];
  boot_meta_encode(&m, bytes);
  memset(flash[target], 0xFF, BOOT_META_SIZE);  /* the erase */
  memcpy(flash[target], bytes, cut_after);
}

static void test_writes_alternate_between_the_copies(void)
{
  boot_meta_t out;
  memset(flash, 0xFF, sizeof flash);
  TEST_ASSERT_EQUAL_INT(-1, newest_in_flash(&out));

  store(record(0, BOOT_SLOT_A, BOOT_SLOT_NONE, BOOT_SLOT_NONE),
        BOOT_META_SIZE);
  TEST_ASSERT_EQUAL_INT(0, newest_in_flash(&out));
  TEST_ASSERT_EQUAL_UINT32(1, out.sequence);

  store(record(0, BOOT_SLOT_A, BOOT_SLOT_B, BOOT_SLOT_NONE), BOOT_META_SIZE);
  TEST_ASSERT_EQUAL_INT(1, newest_in_flash(&out));
  TEST_ASSERT_EQUAL_UINT32(2, out.sequence);
  TEST_ASSERT_EQUAL_UINT8(BOOT_SLOT_B, out.pending_slot);

  store(record(0, BOOT_SLOT_A, BOOT_SLOT_NONE, BOOT_SLOT_B), BOOT_META_SIZE);
  TEST_ASSERT_EQUAL_INT(0, newest_in_flash(&out));
  TEST_ASSERT_EQUAL_UINT32(3, out.sequence);
}

static void test_a_power_cut_at_any_byte_keeps_the_last_record(void)
{
  for (unsigned cut = 0; cut < BOOT_META_SIZE; cut++) {
    boot_meta_t out;
    memset(flash, 0xFF, sizeof flash);
    store(record(0, BOOT_SLOT_A, BOOT_SLOT_NONE, BOOT_SLOT_NONE),
          BOOT_META_SIZE);
    store(record(0, BOOT_SLOT_A, BOOT_SLOT_B, BOOT_SLOT_NONE), BOOT_META_SIZE);

    /* The third write is cut short: the second record must still win */
    store(record(0, BOOT_SLOT_B, BOOT_SLOT_NONE, BOOT_SLOT_NONE), cut);
    TEST_ASSERT_EQUAL_INT(1, newest_in_flash(&out));
    TEST_ASSERT_EQUAL_UINT32(2, out.sequence);
    TEST_ASSERT_EQUAL_UINT8(BOOT_SLOT_B, out.pending_slot);
  }
}

int main(void)
{
  UNITY_BEGIN();
  RUN_TEST(test_crc32_matches_the_standard_check_value);
  RUN_TEST(test_crc32_of_nothing_is_zero);
  RUN_TEST(test_the_default_uses_no_slot);
  RUN_TEST(test_fields_sit_at_the_documented_offsets);
  RUN_TEST(test_a_record_reads_back_as_written);
  RUN_TEST(test_every_slot_combination_reads_back);
  RUN_TEST(test_erased_flash_is_not_a_record);
  RUN_TEST(test_zeroed_flash_is_not_a_record);
  RUN_TEST(test_every_flipped_bit_is_refused);
  RUN_TEST(test_a_wrong_magic_is_refused_even_with_its_crc);
  RUN_TEST(test_another_format_is_refused_even_with_its_crc);
  RUN_TEST(test_another_size_is_refused_even_with_its_crc);
  RUN_TEST(test_a_set_reserved_byte_is_refused_even_with_its_crc);
  RUN_TEST(test_an_unknown_slot_is_refused_even_with_its_crc);
  RUN_TEST(test_a_refused_record_leaves_the_output_alone);
  RUN_TEST(test_the_higher_sequence_wins_in_either_copy);
  RUN_TEST(test_copy_0_wins_a_tie);
  RUN_TEST(test_an_invalid_copy_is_ignored_whatever_its_sequence);
  RUN_TEST(test_no_valid_copy_is_minus_one);
  RUN_TEST(test_writes_go_to_the_other_copy);
  RUN_TEST(test_writes_alternate_between_the_copies);
  RUN_TEST(test_a_power_cut_at_any_byte_keeps_the_last_record);
  return UNITY_END();
}
