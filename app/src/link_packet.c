/*
 * Link packets. See link_packet.h and documentation/link_protocol.md.
 *
 * Every field is written and read a byte at a time, big-endian, so the code
 * doesn't depend on the CPU's byte order or on struct layout.
 */
#include "link_packet.h"

#define PRIMARY_LEN     PKT_PRIMARY_LEN
#define SECONDARY_LEN   PKT_SECONDARY_LEN
#define MIN_LEN         (PRIMARY_LEN + 1u)

#define TYPE_TM         0u
#define TYPE_TC         1u
#define SEQ_FLAGS_UNSEG 3u
#define APID_MASK       0x07FFu
#define SEQ_MASK        0x3FFFu

static void put_u16(uint8_t *p, uint16_t v)
{
  p[0] = (uint8_t)(v >> 8);
  p[1] = (uint8_t)v;
}

static void put_u32(uint8_t *p, uint32_t v)
{
  p[0] = (uint8_t)(v >> 24);
  p[1] = (uint8_t)(v >> 16);
  p[2] = (uint8_t)(v >> 8);
  p[3] = (uint8_t)v;
}

/* The security counters stop at 65535 rather than wrap, so a flood can't
 * bring one back to a small number */
static uint16_t saturate_u16(uint32_t v)
{
  return v > 0xFFFFu ? 0xFFFFu : (uint16_t)v;
}

static uint16_t get_u16(const uint8_t *p)
{
  return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t get_u32(const uint8_t *p)
{
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) |
         ((uint32_t)p[2] << 8) | p[3];
}

/* A TM packet always has a secondary header */
void pkt_put_tm_headers(uint8_t *buf, uint16_t apid, uint16_t seq,
                        size_t total_len, uint32_t uptime_ms)
{
  put_u16(&buf[0], (uint16_t)((TYPE_TM << 12) | (1u << 11) |
                              (apid & APID_MASK)));
  put_u16(&buf[2], (uint16_t)((SEQ_FLAGS_UNSEG << 14) | (seq & SEQ_MASK)));
  put_u16(&buf[4], (uint16_t)(total_len - PRIMARY_LEN - 1u));
  put_u32(&buf[PRIMARY_LEN], uptime_ms);
}

size_t pkt_encode_status(uint8_t *buf, size_t cap, uint16_t seq,
                         const pkt_status_t *status)
{
  if (cap < PKT_STATUS_LEN) {
    return 0;
  }
  pkt_put_tm_headers(buf, PKT_APID_STATUS, seq, PKT_STATUS_LEN,
                 status->uptime_ms);
  uint8_t *d = &buf[PRIMARY_LEN + SECONDARY_LEN];
  d[0] = status->inputs;
  d[1] = status->outputs;
  put_u16(&d[2], status->cmds_accepted);
  put_u16(&d[4], status->cmds_rejected);
  put_u16(&d[6], saturate_u16(status->bad_tags));
  put_u16(&d[8], saturate_u16(status->replays));
  put_u16(&d[10], saturate_u16(status->failed_handshakes));
  return PKT_STATUS_LEN;
}

size_t pkt_encode_cmd_ack(uint8_t *buf, size_t cap, uint16_t seq,
                          const pkt_cmd_ack_t *ack)
{
  if (cap < PKT_CMD_ACK_LEN) {
    return 0;
  }
  pkt_put_tm_headers(buf, PKT_APID_CMD_ACK, seq, PKT_CMD_ACK_LEN,
                 ack->uptime_ms);
  uint8_t *d = &buf[PRIMARY_LEN + SECONDARY_LEN];
  put_u16(&d[0], (uint16_t)(ack->tc_apid & APID_MASK));
  put_u16(&d[2], (uint16_t)(ack->tc_seq & SEQ_MASK));
  d[4] = (uint8_t)ack->result;
  return PKT_CMD_ACK_LEN;
}

size_t pkt_encode_update_report(uint8_t *buf, size_t cap, uint16_t seq,
                                const pkt_update_report_t *report)
{
  if (cap < PKT_UPDATE_REPORT_LEN) {
    return 0;
  }
  pkt_put_tm_headers(buf, PKT_APID_UPDATE_REPORT, seq, PKT_UPDATE_REPORT_LEN,
                     report->uptime_ms);
  uint8_t *d = &buf[PRIMARY_LEN + SECONDARY_LEN];
  d[0] = (uint8_t)report->state;
  d[1] = report->slot;
  put_u32(&d[2], report->bytes_received);
  bool hashed = report->state == PKT_UPDATE_RECEIVED;
  for (size_t i = 0; i < PKT_SHA512_LEN; i++) {
    d[6u + i] = hashed ? report->sha512[i] : 0u;
  }
  return PKT_UPDATE_REPORT_LEN;
}

size_t pkt_encode_slots_report(uint8_t *buf, size_t cap, uint16_t seq,
                               const pkt_slots_report_t *report)
{
  if (cap < PKT_SLOTS_REPORT_LEN) {
    return 0;
  }
  pkt_put_tm_headers(buf, PKT_APID_SLOTS_REPORT, seq, PKT_SLOTS_REPORT_LEN,
                     report->uptime_ms);
  uint8_t *d = &buf[PRIMARY_LEN + SECONDARY_LEN];
  put_u32(&d[0], report->counter);
  d[4] = report->running;
  d[5] = report->good;
  d[6] = report->pending;
  d[7] = report->trial;
  for (size_t i = 0; i < PKT_IMAGE_COUNT; i++) {
    const pkt_image_t *img = &report->images[i];
    uint8_t *e = &d[8u + i * 30u];
    bool any = img->kind == PKT_IMAGE_FORMAT_1 ||
               img->kind == PKT_IMAGE_BUILD_ID;
    bool build_id = img->kind == PKT_IMAGE_BUILD_ID;
    e[0] = any ? img->kind : PKT_IMAGE_NONE;
    e[1] = build_id && img->dirty ? 1u : 0u;
    put_u32(&e[2], any ? img->version : 0u);
    put_u32(&e[6], any ? img->program_size : 0u);
    for (size_t j = 0; j < PKT_COMMIT_LEN; j++) {
      e[10u + j] = build_id ? img->commit[j] : 0u;
    }
  }
  return PKT_SLOTS_REPORT_LEN;
}

bool pkt_check_tc_frame(const uint8_t *buf, size_t len, uint16_t *apid,
                        uint16_t *seq)
{
  /* 2: room for a primary header and one data byte */
  if (len < MIN_LEN) {
    return false;
  }

  uint16_t id = get_u16(&buf[0]);
  uint16_t seq_ctl = get_u16(&buf[2]);
  size_t data_len = (size_t)get_u16(&buf[4]) + 1u;

  /* 3: version 0, unsegmented */
  if ((id >> 13) != 0u || (seq_ctl >> 14) != SEQ_FLAGS_UNSEG) {
    return false;
  }
  /* 4: the datagram is exactly one packet */
  if (len != PRIMARY_LEN + data_len) {
    return false;
  }
  /* 5: a TC, which has no secondary header */
  if (((id >> 12) & 1u) != TYPE_TC || ((id >> 11) & 1u) != 0u) {
    return false;
  }

  *apid = (uint16_t)(id & APID_MASK);
  *seq = (uint16_t)(seq_ctl & SEQ_MASK);
  return true;
}

bool pkt_decode_tc(const uint8_t *buf, size_t len, pkt_tc_t *tc)
{
  uint16_t apid;
  uint16_t seq;
  if (!pkt_check_tc_frame(buf, len, &apid, &seq)) {
    return false;
  }
  /* The handshake has its own checks, and no acknowledgements */
  if (apid == PKT_APID_HELLO || apid == PKT_APID_FINISH) {
    return false;
  }

  /* From here on, every packet is acknowledged */
  tc->apid = apid;
  tc->seq = seq;
  tc->mask = 0;
  tc->value = 0;
  tc->length = 0;
  tc->slot = 0;

  /* 6: known APID, and 7: its length */
  size_t want_len;
  switch (tc->apid) {
  case PKT_APID_SET_OUTPUTS: want_len = PKT_SET_OUTPUTS_LEN; break;
  case PKT_APID_KEEPALIVE:   want_len = PKT_KEEPALIVE_LEN;   break;
  case PKT_APID_UPDATE:      want_len = PKT_UPDATE_LEN;      break;
  case PKT_APID_INSTALL:     want_len = PKT_INSTALL_LEN;     break;
  case PKT_APID_SLOTS:       want_len = PKT_SLOTS_LEN;       break;
  default:
    tc->result = PKT_RESULT_UNKNOWN_APID;
    return true;
  }
  if (len != want_len) {
    tc->result = PKT_RESULT_BAD_LENGTH;
    return true;
  }

  /* 8: no reserved bits, and values in range */
  const uint8_t *d = &buf[PRIMARY_LEN];
  if (tc->apid == PKT_APID_KEEPALIVE || tc->apid == PKT_APID_SLOTS) {
    tc->result = d[0] == 0u ? PKT_RESULT_ACCEPTED : PKT_RESULT_BAD_VALUE;
    return true;
  }
  if (tc->apid == PKT_APID_UPDATE) {
    uint32_t length = get_u32(d);
    if (length == 0u || length > PKT_UPDATE_MAX_BYTES) {
      tc->result = PKT_RESULT_BAD_VALUE;
      return true;
    }
    tc->length = length;
    tc->result = PKT_RESULT_ACCEPTED;
    return true;
  }
  if (tc->apid == PKT_APID_INSTALL) {
    if (d[0] != PKT_SLOT_A && d[0] != PKT_SLOT_B) {
      tc->result = PKT_RESULT_BAD_VALUE;
      return true;
    }
    tc->slot = d[0];
    tc->result = PKT_RESULT_ACCEPTED;
    return true;
  }
  if (((d[0] | d[1]) & (uint8_t)~PKT_IO_ALL) != 0u) {
    tc->result = PKT_RESULT_BAD_VALUE;
    return true;
  }
  tc->mask = d[0];
  tc->value = d[1];
  tc->result = PKT_RESULT_ACCEPTED;
  return true;
}
