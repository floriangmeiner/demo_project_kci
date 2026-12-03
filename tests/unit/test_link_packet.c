/*
 * Host unit tests for app/src/link_packet.c.
 *
 * The byte strings are the test vectors in documentation/link_protocol.md,
 * section "Test vectors". If one changes, change the spec first.
 */
#include <string.h>

#include "unity.h"
#include "link_packet.h"

void setUp(void) {}
void tearDown(void) {}

/* --- Test vectors from the spec ------------------------------------------- */

static const uint8_t STATUS_VEC[] = {
  0x08, 0x10, 0xc0, 0x05, 0x00, 0x09, 0x00, 0x01,
  0xe2, 0x40, 0x01, 0x02, 0x00, 0x03, 0x00, 0x01,
};
static const uint8_t SET_OUTPUTS_VEC[] = {
  0x10, 0x20, 0xc0, 0x07, 0x00, 0x01, 0x03, 0x01,
};
static const uint8_t CMD_ACK_VEC[] = {
  0x08, 0x21, 0xc0, 0x02, 0x00, 0x08, 0x00, 0x01,
  0xe2, 0xa4, 0x00, 0x20, 0x00, 0x07, 0x00,
};

static const pkt_status_t STATUS_VALUES = {
  .uptime_ms = 123456,
  .inputs = PKT_IO(1),
  .outputs = PKT_IO(2),
  .cmds_accepted = 3,
  .cmds_rejected = 1,
};
static const pkt_cmd_ack_t CMD_ACK_VALUES = {
  .uptime_ms = 123556,
  .tc_apid = PKT_APID_SET_OUTPUTS,
  .tc_seq = 7,
  .result = PKT_RESULT_ACCEPTED,
};

/* --- Encoders ------------------------------------------------------------- */

static void test_status_encodes_to_vector(void)
{
  uint8_t buf[PKT_MAX_LEN];
  TEST_ASSERT_EQUAL_size_t(PKT_STATUS_LEN,
                           pkt_encode_status(buf, sizeof(buf), 5,
                                             &STATUS_VALUES));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(STATUS_VEC, buf, sizeof(STATUS_VEC));
}

static void test_cmd_ack_encodes_to_vector(void)
{
  uint8_t buf[PKT_MAX_LEN];
  TEST_ASSERT_EQUAL_size_t(PKT_CMD_ACK_LEN,
                           pkt_encode_cmd_ack(buf, sizeof(buf), 2,
                                              &CMD_ACK_VALUES));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(CMD_ACK_VEC, buf, sizeof(CMD_ACK_VEC));
}

static void test_sequence_count_uses_low_14_bits(void)
{
  uint8_t buf[PKT_MAX_LEN];
  /* 0x4005 wraps to 5, and the sequence flags stay 11 */
  pkt_encode_status(buf, sizeof(buf), 0x4005u, &STATUS_VALUES);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(STATUS_VEC, buf, sizeof(STATUS_VEC));

  pkt_encode_status(buf, sizeof(buf), 0x3FFFu, &STATUS_VALUES);
  TEST_ASSERT_EQUAL_HEX8(0xFF, buf[2]);
  TEST_ASSERT_EQUAL_HEX8(0xFF, buf[3]);
}

static void test_encoders_write_nothing_if_buffer_too_small(void)
{
  uint8_t buf[PKT_MAX_LEN + 1];
  memset(buf, 0xAA, sizeof(buf));

  TEST_ASSERT_EQUAL_size_t(0, pkt_encode_status(buf, PKT_STATUS_LEN - 1u, 5,
                                                &STATUS_VALUES));
  TEST_ASSERT_EQUAL_size_t(0, pkt_encode_cmd_ack(buf, PKT_CMD_ACK_LEN - 1u,
                                                 2, &CMD_ACK_VALUES));
  TEST_ASSERT_EACH_EQUAL_HEX8(0xAA, buf, sizeof(buf));
}

static void test_encoders_write_only_their_length(void)
{
  uint8_t buf[PKT_MAX_LEN + 1];
  memset(buf, 0xAA, sizeof(buf));
  pkt_encode_cmd_ack(buf, sizeof(buf), 2, &CMD_ACK_VALUES);
  TEST_ASSERT_EACH_EQUAL_HEX8(0xAA, &buf[PKT_CMD_ACK_LEN],
                              sizeof(buf) - PKT_CMD_ACK_LEN);
}

/* --- Decoder: accepted ---------------------------------------------------- */

static void test_set_outputs_vector_is_accepted(void)
{
  pkt_tc_t tc;
  TEST_ASSERT_TRUE(pkt_decode_tc(SET_OUTPUTS_VEC, sizeof(SET_OUTPUTS_VEC),
                                 &tc));
  TEST_ASSERT_EQUAL_HEX16(PKT_APID_SET_OUTPUTS, tc.apid);
  TEST_ASSERT_EQUAL_UINT16(7, tc.seq);
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_ACCEPTED, tc.result);
  TEST_ASSERT_EQUAL_HEX8(0x03, tc.mask);
  TEST_ASSERT_EQUAL_HEX8(0x01, tc.value);
}

/* --- Decoder: discarded without an acknowledgement ------------------------ */

static void assert_discarded(const uint8_t *buf, size_t len)
{
  pkt_tc_t tc;
  TEST_ASSERT_FALSE(pkt_decode_tc(buf, len, &tc));
}

static void test_empty_datagram_is_discarded(void)
{
  assert_discarded(SET_OUTPUTS_VEC, 0);
}

static void test_short_datagram_is_discarded(void)
{
  static const uint8_t v[] = { 0x10, 0x20, 0xc0, 0x07, 0x00, 0x01 };
  assert_discarded(v, sizeof(v));
}

static void test_wrong_version_is_discarded(void)
{
  static const uint8_t v[] = { 0x30, 0x20, 0xc0, 0x07, 0x00, 0x01, 0x03,
                               0x01 };
  assert_discarded(v, sizeof(v));
}

static void test_segmented_packet_is_discarded(void)
{
  static const uint8_t v[] = { 0x10, 0x20, 0x00, 0x07, 0x00, 0x01, 0x03,
                               0x01 };
  assert_discarded(v, sizeof(v));
}

static void test_length_mismatch_is_discarded(void)
{
  static const uint8_t v[] = { 0x10, 0x20, 0xc0, 0x07, 0x00, 0x02, 0x03,
                               0x01 };
  assert_discarded(v, sizeof(v));
}

static void test_trailing_byte_is_discarded(void)
{
  /* A valid Set outputs packet followed by one byte too many */
  static const uint8_t v[] = { 0x10, 0x20, 0xc0, 0x07, 0x00, 0x01, 0x03,
                               0x01, 0x00 };
  assert_discarded(v, sizeof(v));
}

static void test_largest_data_length_is_discarded(void)
{
  /* Data length 0xFFFF claims 65536 data bytes; only 2 are there */
  static const uint8_t v[] = { 0x10, 0x20, 0xc0, 0x07, 0xff, 0xff, 0x03,
                               0x01 };
  assert_discarded(v, sizeof(v));
}

static void test_telemetry_is_discarded(void)
{
  assert_discarded(STATUS_VEC, sizeof(STATUS_VEC));
}

static void test_tc_with_secondary_header_flag_is_discarded(void)
{
  static const uint8_t v[] = { 0x18, 0x20, 0xc0, 0x07, 0x00, 0x01, 0x03,
                               0x01 };
  assert_discarded(v, sizeof(v));
}

/* --- Decoder: rejected with an acknowledgement ---------------------------- */

static void assert_rejected(const uint8_t *buf, size_t len, uint16_t apid,
                            uint16_t seq, pkt_result_t result)
{
  pkt_tc_t tc;
  TEST_ASSERT_TRUE(pkt_decode_tc(buf, len, &tc));
  TEST_ASSERT_EQUAL_HEX16(apid, tc.apid);
  TEST_ASSERT_EQUAL_UINT16(seq, tc.seq);
  TEST_ASSERT_EQUAL_INT(result, tc.result);
}

static void test_unknown_apid_is_rejected(void)
{
  static const uint8_t v[] = { 0x10, 0x30, 0xc0, 0x08, 0x00, 0x01, 0x03,
                               0x01 };
  assert_rejected(v, sizeof(v), 0x030, 8, PKT_RESULT_UNKNOWN_APID);
}

static void test_wrong_length_for_apid_is_rejected(void)
{
  static const uint8_t v[] = { 0x10, 0x20, 0xc0, 0x09, 0x00, 0x02, 0x03,
                               0x01, 0x00 };
  assert_rejected(v, sizeof(v), PKT_APID_SET_OUTPUTS, 9,
                  PKT_RESULT_BAD_LENGTH);
}

static void test_reserved_bits_are_rejected(void)
{
  static const uint8_t v[] = { 0x10, 0x20, 0xc0, 0x0a, 0x00, 0x01, 0x40,
                               0x40 };
  assert_rejected(v, sizeof(v), PKT_APID_SET_OUTPUTS, 10,
                  PKT_RESULT_BAD_VALUE);
}

static void test_all_six_outputs_are_accepted(void)
{
  static const uint8_t v[] = { 0x10, 0x20, 0xc0, 0x0c, 0x00, 0x01, 0x3f,
                               0x2a };
  pkt_tc_t tc;
  TEST_ASSERT_TRUE(pkt_decode_tc(v, sizeof(v), &tc));
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_ACCEPTED, tc.result);
  TEST_ASSERT_EQUAL_HEX8(0x3f, tc.mask);
  TEST_ASSERT_EQUAL_HEX8(0x2a, tc.value);
}

static void test_reserved_bit_in_value_alone_is_rejected(void)
{
  static const uint8_t v[] = { 0x10, 0x20, 0xc0, 0x0b, 0x00, 0x01, 0x01,
                               0x81 };
  assert_rejected(v, sizeof(v), PKT_APID_SET_OUTPUTS, 11,
                  PKT_RESULT_BAD_VALUE);
}

int main(void)
{
  UNITY_BEGIN();

  RUN_TEST(test_status_encodes_to_vector);
  RUN_TEST(test_cmd_ack_encodes_to_vector);
  RUN_TEST(test_sequence_count_uses_low_14_bits);
  RUN_TEST(test_encoders_write_nothing_if_buffer_too_small);
  RUN_TEST(test_encoders_write_only_their_length);

  RUN_TEST(test_set_outputs_vector_is_accepted);
  RUN_TEST(test_all_six_outputs_are_accepted);

  RUN_TEST(test_empty_datagram_is_discarded);
  RUN_TEST(test_short_datagram_is_discarded);
  RUN_TEST(test_wrong_version_is_discarded);
  RUN_TEST(test_segmented_packet_is_discarded);
  RUN_TEST(test_length_mismatch_is_discarded);
  RUN_TEST(test_trailing_byte_is_discarded);
  RUN_TEST(test_largest_data_length_is_discarded);
  RUN_TEST(test_telemetry_is_discarded);
  RUN_TEST(test_tc_with_secondary_header_flag_is_discarded);

  RUN_TEST(test_unknown_apid_is_rejected);
  RUN_TEST(test_wrong_length_for_apid_is_rejected);
  RUN_TEST(test_reserved_bits_are_rejected);
  RUN_TEST(test_reserved_bit_in_value_alone_is_rejected);

  return UNITY_END();
}
