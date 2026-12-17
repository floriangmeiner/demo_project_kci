/*
 * Host unit tests for app/src/link_packet.c.
 *
 * The spec's test vectors come from tests/vectors/link_protocol.json, through
 * the header tests/unit/Makefile generates from it. The Python ground station
 * tests read the same file, so both ends check the same bytes. The tests
 * written out below cover edge cases that only matter to this C code.
 */
#include <string.h>

#include "unity.h"
#include "link_packet.h"
#include "link_protocol_vectors.h"

void setUp(void) {}
void tearDown(void) {}

static const pkt_status_t STATUS_VALUES = {
  .uptime_ms = VEC_STATUS_UPTIME_MS,
  .inputs = VEC_STATUS_INPUTS,
  .outputs = VEC_STATUS_OUTPUTS,
  .cmds_accepted = VEC_STATUS_CMDS_ACCEPTED,
  .cmds_rejected = VEC_STATUS_CMDS_REJECTED,
  .bad_tags = VEC_STATUS_BAD_TAGS,
  .replays = VEC_STATUS_REPLAYS,
  .failed_handshakes = VEC_STATUS_FAILED_HANDSHAKES,
};
static const pkt_cmd_ack_t CMD_ACK_VALUES = {
  .uptime_ms = VEC_CMD_ACK_UPTIME_MS,
  .tc_apid = VEC_CMD_ACK_TC_APID,
  .tc_seq = VEC_CMD_ACK_TC_SEQ,
  .result = VEC_CMD_ACK_RESULT,
};

static pkt_update_report_t update_report_values(void)
{
  pkt_update_report_t r = {
    .uptime_ms = VEC_UPDATE_REPORT_UPTIME_MS,
    .state = VEC_UPDATE_REPORT_STATE,
    .slot = VEC_UPDATE_REPORT_SLOT,
    .bytes_received = VEC_UPDATE_REPORT_BYTES_RECEIVED,
  };
  memcpy(r.sha512, VEC_UPDATE_REPORT_SHA512, sizeof(r.sha512));
  return r;
}

/* --- Encoders: shared vectors --------------------------------------------- */

static void test_status_encodes_to_vector(void)
{
  uint8_t buf[PKT_MAX_LEN];
  TEST_ASSERT_EQUAL_size_t(sizeof(VEC_STATUS),
                           pkt_encode_status(buf, sizeof(buf), VEC_STATUS_SEQ,
                                             &STATUS_VALUES));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(VEC_STATUS, buf, sizeof(VEC_STATUS));
}

static void test_cmd_ack_encodes_to_vector(void)
{
  uint8_t buf[PKT_MAX_LEN];
  TEST_ASSERT_EQUAL_size_t(sizeof(VEC_CMD_ACK),
                           pkt_encode_cmd_ack(buf, sizeof(buf),
                                              VEC_CMD_ACK_SEQ,
                                              &CMD_ACK_VALUES));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(VEC_CMD_ACK, buf, sizeof(VEC_CMD_ACK));
}

static void test_update_report_encodes_to_vector(void)
{
  pkt_update_report_t r = update_report_values();
  uint8_t buf[PKT_MAX_LEN];
  TEST_ASSERT_EQUAL_size_t(sizeof(VEC_UPDATE_REPORT),
                           pkt_encode_update_report(buf, sizeof(buf),
                                                    VEC_UPDATE_REPORT_SEQ,
                                                    &r));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(VEC_UPDATE_REPORT, buf,
                               sizeof(VEC_UPDATE_REPORT));
}

static pkt_slots_report_t slots_report_values(void)
{
  pkt_slots_report_t r = {
    .uptime_ms = VEC_SLOTS_REPORT_UPTIME_MS,
    .counter = VEC_SLOTS_REPORT_COUNTER,
    .running = VEC_SLOTS_REPORT_RUNNING,
    .good = VEC_SLOTS_REPORT_GOOD,
    .pending = VEC_SLOTS_REPORT_PENDING,
    .trial = VEC_SLOTS_REPORT_TRIAL,
  };
  for (size_t i = 0; i < PKT_IMAGE_COUNT; i++) {
    r.images[i].kind = VEC_SLOTS_REPORT_IMAGES[i].kind;
    r.images[i].dirty = VEC_SLOTS_REPORT_IMAGES[i].dirty != 0;
    r.images[i].version = VEC_SLOTS_REPORT_IMAGES[i].version;
    r.images[i].program_size = VEC_SLOTS_REPORT_IMAGES[i].size;
    memcpy(r.images[i].commit, VEC_SLOTS_REPORT_IMAGES[i].commit,
           PKT_COMMIT_LEN);
  }
  return r;
}

static void test_slots_report_encodes_to_vector(void)
{
  pkt_slots_report_t r = slots_report_values();
  uint8_t buf[PKT_MAX_LEN];
  TEST_ASSERT_EQUAL_size_t(sizeof(VEC_SLOTS_REPORT),
                           pkt_encode_slots_report(buf, sizeof(buf),
                                                   VEC_SLOTS_REPORT_SEQ, &r));
  TEST_ASSERT_EQUAL_HEX8_ARRAY(VEC_SLOTS_REPORT, buf,
                               sizeof(VEC_SLOTS_REPORT));
}

/* --- Decoder: shared vectors ---------------------------------------------- */

static void test_valid_tcs_are_accepted(void)
{
  for (size_t i = 0; i < TC_VALID_COUNT; i++) {
    const tc_vector_t *v = &TC_VALID[i];
    pkt_tc_t tc;
    TEST_ASSERT_TRUE_MESSAGE(pkt_decode_tc(v->bytes, v->len, &tc), v->name);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(v->apid, tc.apid, v->name);
    TEST_ASSERT_EQUAL_UINT16_MESSAGE(v->seq, tc.seq, v->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(PKT_RESULT_ACCEPTED, tc.result, v->name);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(v->mask, tc.mask, v->name);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(v->value, tc.value, v->name);
    TEST_ASSERT_EQUAL_UINT32_MESSAGE(v->length, tc.length, v->name);
    TEST_ASSERT_EQUAL_HEX8_MESSAGE(v->slot, tc.slot, v->name);
  }
}

static void test_bad_datagrams_are_discarded(void)
{
  for (size_t i = 0; i < TC_DISCARD_COUNT; i++) {
    const tc_vector_t *v = &TC_DISCARD[i];
    pkt_tc_t tc;
    TEST_ASSERT_FALSE_MESSAGE(pkt_decode_tc(v->bytes, v->len, &tc), v->name);
  }
}

static void test_bad_tcs_are_rejected(void)
{
  for (size_t i = 0; i < TC_REJECT_COUNT; i++) {
    const tc_vector_t *v = &TC_REJECT[i];
    pkt_tc_t tc;
    TEST_ASSERT_TRUE_MESSAGE(pkt_decode_tc(v->bytes, v->len, &tc), v->name);
    TEST_ASSERT_EQUAL_HEX16_MESSAGE(v->apid, tc.apid, v->name);
    TEST_ASSERT_EQUAL_UINT16_MESSAGE(v->seq, tc.seq, v->name);
    TEST_ASSERT_EQUAL_INT_MESSAGE(v->result, tc.result, v->name);
    TEST_ASSERT_TRUE_MESSAGE(pkt_tc_needs_ack(&tc), v->name);
  }
}

/* Every valid TC but the Keep-alive is acknowledged */
static void test_only_valid_keepalive_skips_ack(void)
{
  for (size_t i = 0; i < TC_VALID_COUNT; i++) {
    const tc_vector_t *v = &TC_VALID[i];
    pkt_tc_t tc;
    pkt_decode_tc(v->bytes, v->len, &tc);
    TEST_ASSERT_EQUAL_MESSAGE(v->apid != PKT_APID_KEEPALIVE,
                              pkt_tc_needs_ack(&tc), v->name);
  }
}

/* --- Encoders: edge cases ------------------------------------------------- */

static void test_sequence_count_uses_low_14_bits(void)
{
  uint8_t buf[PKT_MAX_LEN];
  /* Adding 0x4000 wraps back to the same count, and the flags stay 11 */
  pkt_encode_status(buf, sizeof(buf), 0x4000u + VEC_STATUS_SEQ,
                    &STATUS_VALUES);
  TEST_ASSERT_EQUAL_HEX8_ARRAY(VEC_STATUS, buf, sizeof(VEC_STATUS));

  pkt_encode_status(buf, sizeof(buf), 0x3FFFu, &STATUS_VALUES);
  TEST_ASSERT_EQUAL_HEX8(0xFF, buf[2]);
  TEST_ASSERT_EQUAL_HEX8(0xFF, buf[3]);
}

static void test_security_counters_stop_at_65535(void)
{
  pkt_status_t s = STATUS_VALUES;
  s.bad_tags = 0xFFFFu;          /* the last value that fits */
  s.replays = 0x10000u;          /* one past it: stays at 0xFFFF, not 0 */
  s.failed_handshakes = 0xFFFFFFFFu;
  uint8_t buf[PKT_MAX_LEN];
  TEST_ASSERT_EQUAL_size_t(PKT_STATUS_LEN,
                           pkt_encode_status(buf, sizeof(buf), 5, &s));
  TEST_ASSERT_EACH_EQUAL_HEX8(0xFF, &buf[PKT_STATUS_LEN - 6u], 6);
  /* The fields before them are unchanged */
  TEST_ASSERT_EQUAL_HEX8_ARRAY(VEC_STATUS, buf, PKT_STATUS_LEN - 6u);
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

/* Only Received carries the hash: any other State sends zeros, whatever is
 * in the struct, so a stale hash can't go out with a failure */
static void test_update_report_sends_hash_only_when_received(void)
{
  pkt_update_report_t r = update_report_values();
  r.state = PKT_UPDATE_INCOMPLETE;
  uint8_t buf[PKT_MAX_LEN];
  TEST_ASSERT_EQUAL_size_t(PKT_UPDATE_REPORT_LEN,
                           pkt_encode_update_report(buf, sizeof(buf), 1, &r));
  TEST_ASSERT_EQUAL_HEX8(PKT_UPDATE_INCOMPLETE, buf[10]);
  TEST_ASSERT_EACH_EQUAL_HEX8(0x00, &buf[16], PKT_SHA512_LEN);
}

static void test_update_report_needs_80_bytes(void)
{
  pkt_update_report_t r = update_report_values();
  uint8_t buf[PKT_MAX_LEN + 1];
  memset(buf, 0xAA, sizeof(buf));
  TEST_ASSERT_EQUAL_size_t(0, pkt_encode_update_report(
                                  buf, PKT_UPDATE_REPORT_LEN - 1u, 1, &r));
  TEST_ASSERT_EACH_EQUAL_HEX8(0xAA, buf, sizeof(buf));
}

/* Fields an image's Kind doesn't have go out as zeros, so stale bytes in
 * the struct can't break the spec's rules */
static void test_slots_report_zeros_what_kind_lacks(void)
{
  pkt_slots_report_t r = slots_report_values();
  r.images[PKT_IMAGE_SLOT_A].kind = PKT_IMAGE_NONE;   /* version etc. set */
  r.images[PKT_IMAGE_SLOT_B].dirty = true;            /* format 1 */
  memset(r.images[PKT_IMAGE_SLOT_B].commit, 0xAA, PKT_COMMIT_LEN);
  uint8_t buf[PKT_MAX_LEN];
  pkt_encode_slots_report(buf, sizeof(buf), 3, &r);
  TEST_ASSERT_EACH_EQUAL_HEX8(0x00, &buf[48], 30);    /* slot A */
  TEST_ASSERT_EQUAL_HEX8(PKT_IMAGE_FORMAT_1, buf[78]);
  TEST_ASSERT_EQUAL_HEX8(0x00, buf[79]);              /* no dirty flag */
  TEST_ASSERT_EACH_EQUAL_HEX8(0x00, &buf[88], PKT_COMMIT_LEN);
}

static void test_slots_report_unknown_kind_goes_as_none(void)
{
  pkt_slots_report_t r = slots_report_values();
  r.images[PKT_IMAGE_INTERNAL].kind = 7u;
  uint8_t buf[PKT_MAX_LEN];
  pkt_encode_slots_report(buf, sizeof(buf), 3, &r);
  TEST_ASSERT_EACH_EQUAL_HEX8(0x00, &buf[18], 30);
}

/* --- Decoder: edge cases -------------------------------------------------- */

static void assert_discarded(const uint8_t *buf, size_t len)
{
  pkt_tc_t tc;
  TEST_ASSERT_FALSE(pkt_decode_tc(buf, len, &tc));
}

static void assert_rejected(const uint8_t *buf, size_t len, uint16_t apid,
                            uint16_t seq, pkt_result_t result)
{
  pkt_tc_t tc;
  TEST_ASSERT_TRUE(pkt_decode_tc(buf, len, &tc));
  TEST_ASSERT_EQUAL_HEX16(apid, tc.apid);
  TEST_ASSERT_EQUAL_UINT16(seq, tc.seq);
  TEST_ASSERT_EQUAL_INT(result, tc.result);
}

static void test_empty_datagram_is_discarded(void)
{
  assert_discarded(TC_VALID[0].bytes, 0);
}

static void test_largest_data_length_is_discarded(void)
{
  /* Data length 0xFFFF claims 65536 data bytes; only 2 are there */
  static const uint8_t v[] = { 0x10, 0x20, 0xc0, 0x07, 0xff, 0xff, 0x03,
                               0x01 };
  assert_discarded(v, sizeof(v));
}

static void test_tc_with_secondary_header_flag_is_discarded(void)
{
  static const uint8_t v[] = { 0x18, 0x20, 0xc0, 0x07, 0x00, 0x01, 0x03,
                               0x01 };
  assert_discarded(v, sizeof(v));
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

static void test_keepalive_with_set_outputs_length_is_rejected(void)
{
  /* A Keep-alive carrying 2 data bytes, the length of Set outputs */
  static const uint8_t v[] = { 0x10, 0x22, 0xc0, 0x07, 0x00, 0x01, 0x00,
                               0x00 };
  assert_rejected(v, sizeof(v), PKT_APID_KEEPALIVE, 7,
                  PKT_RESULT_BAD_LENGTH);
}

static void test_update_of_one_byte_is_accepted(void)
{
  static const uint8_t v[] = { 0x10, 0x23, 0xc0, 0x11, 0x00, 0x03, 0x00,
                               0x00, 0x00, 0x01 };
  pkt_tc_t tc;
  TEST_ASSERT_TRUE(pkt_decode_tc(v, sizeof(v), &tc));
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_ACCEPTED, tc.result);
  TEST_ASSERT_EQUAL_UINT32(1u, tc.length);
}

static void test_install_of_slot_a_is_accepted(void)
{
  static const uint8_t v[] = { 0x10, 0x25, 0xc0, 0x12, 0x00, 0x00, 0x00 };
  pkt_tc_t tc;
  TEST_ASSERT_TRUE(pkt_decode_tc(v, sizeof(v), &tc));
  TEST_ASSERT_EQUAL_INT(PKT_RESULT_ACCEPTED, tc.result);
  TEST_ASSERT_EQUAL_HEX8(PKT_SLOT_A, tc.slot);
}

static void test_short_set_outputs_is_rejected(void)
{
  /* A Set outputs carrying 1 data byte, the length of a Keep-alive */
  static const uint8_t v[] = { 0x10, 0x20, 0xc0, 0x0d, 0x00, 0x00, 0x03 };
  assert_rejected(v, sizeof(v), PKT_APID_SET_OUTPUTS, 13,
                  PKT_RESULT_BAD_LENGTH);
}

int main(void)
{
  UNITY_BEGIN();

  RUN_TEST(test_status_encodes_to_vector);
  RUN_TEST(test_cmd_ack_encodes_to_vector);
  RUN_TEST(test_update_report_encodes_to_vector);
  RUN_TEST(test_slots_report_encodes_to_vector);
  RUN_TEST(test_valid_tcs_are_accepted);
  RUN_TEST(test_bad_datagrams_are_discarded);
  RUN_TEST(test_bad_tcs_are_rejected);
  RUN_TEST(test_only_valid_keepalive_skips_ack);

  RUN_TEST(test_sequence_count_uses_low_14_bits);
  RUN_TEST(test_security_counters_stop_at_65535);
  RUN_TEST(test_encoders_write_nothing_if_buffer_too_small);
  RUN_TEST(test_encoders_write_only_their_length);
  RUN_TEST(test_update_report_sends_hash_only_when_received);
  RUN_TEST(test_update_report_needs_80_bytes);
  RUN_TEST(test_slots_report_zeros_what_kind_lacks);
  RUN_TEST(test_slots_report_unknown_kind_goes_as_none);

  RUN_TEST(test_empty_datagram_is_discarded);
  RUN_TEST(test_largest_data_length_is_discarded);
  RUN_TEST(test_tc_with_secondary_header_flag_is_discarded);
  RUN_TEST(test_all_six_outputs_are_accepted);
  RUN_TEST(test_reserved_bit_in_value_alone_is_rejected);
  RUN_TEST(test_keepalive_with_set_outputs_length_is_rejected);
  RUN_TEST(test_update_of_one_byte_is_accepted);
  RUN_TEST(test_install_of_slot_a_is_accepted);
  RUN_TEST(test_short_set_outputs_is_rejected);

  return UNITY_END();
}
