/*
 * Link packets: CCSDS Space Packets between the STM32 and the ground station.
 *
 * Encodes the telemetry (TM) the STM32 sends, and decodes and checks the
 * telecommands (TC) it receives, as defined in documentation/link_protocol.md.
 * Plain C with no HAL, RTOS or lwIP, so the host unit tests in tests/unit/
 * build it too.
 *
 * Sequence counts are kept by the caller, one per APID. The encoders use the
 * low 14 bits, so the caller can simply increment a uint16_t.
 */
#ifndef LINK_PACKET_H
#define LINK_PACKET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* APIDs (application process IDs) */
#define PKT_APID_STATUS       0x010u  /* TM */
#define PKT_APID_SET_OUTPUTS  0x020u  /* TC */
#define PKT_APID_CMD_ACK      0x021u  /* TM */
#define PKT_APID_KEEPALIVE    0x022u  /* TC */
#define PKT_APID_UPDATE       0x023u  /* TC */
#define PKT_APID_UPDATE_REPORT 0x024u /* TM */
#define PKT_APID_INSTALL      0x025u  /* TC */
#define PKT_APID_SLOTS        0x026u  /* TC */
#define PKT_APID_SLOTS_REPORT 0x027u  /* TM */
#define PKT_APID_HELLO        0x030u  /* TC, handshake */
#define PKT_APID_HELLO_REPLY  0x031u  /* TM, handshake */
#define PKT_APID_FINISH       0x032u  /* TC, handshake */

/* Whole packet sizes, headers included */
#define PKT_STATUS_LEN        22u
#define PKT_SET_OUTPUTS_LEN   8u
#define PKT_CMD_ACK_LEN       15u
#define PKT_KEEPALIVE_LEN     7u
#define PKT_UPDATE_LEN        10u
#define PKT_UPDATE_REPORT_LEN 80u
#define PKT_INSTALL_LEN       7u
#define PKT_SLOTS_LEN         7u
#define PKT_SLOTS_REPORT_LEN  108u
#define PKT_MAX_LEN           108u  /* of the packets above */

/* Update: the largest Length, the size of a QSPI slot */
#define PKT_UPDATE_MAX_BYTES  1048576u
/* Update report: the SHA-512's size */
#define PKT_SHA512_LEN        64u
/* Update report and Install: the slots */
#define PKT_SLOT_A            0u
#define PKT_SLOT_B            1u
#define PKT_SLOT_NONE         0xFFu   /* Slots report only */

/* Slots report: the images, in this order, and each one's Kind */
#define PKT_IMAGE_INTERNAL    0u
#define PKT_IMAGE_SLOT_A      1u
#define PKT_IMAGE_SLOT_B      2u
#define PKT_IMAGE_COUNT       3u
#define PKT_IMAGE_NONE        0u   /* erased, or not a signed image */
#define PKT_IMAGE_FORMAT_1    1u   /* signed, no build ID */
#define PKT_IMAGE_BUILD_ID    2u   /* signed, with a build ID */
#define PKT_COMMIT_LEN        20u

/* Header sizes */
#define PKT_PRIMARY_LEN       6u
#define PKT_SECONDARY_LEN     4u   /* TM only: the uptime */

/* Inputs and Outputs of Status, and Mask and Value of Set outputs: the CAN
 * module's digital inputs or outputs 1 to 6, as bits 0x01 to 0x20, the same
 * as in its PDOs. PKT_IO(n) is input or output n. */
#define PKT_IO(n)             (1u << ((n) - 1u))
#define PKT_IO_ALL            0x3Fu

/* Result field of Command acknowledgement */
typedef enum {
  PKT_RESULT_ACCEPTED     = 0,
  PKT_RESULT_UNKNOWN_APID = 1,
  PKT_RESULT_BAD_LENGTH   = 2,
  PKT_RESULT_BAD_VALUE    = 3,
  PKT_RESULT_REFUSED      = 4,  /* valid, but not possible now */
} pkt_result_t;

/* State field of Update report */
typedef enum {
  PKT_UPDATE_READY        = 0,  /* slot erased, TFTP server on */
  PKT_UPDATE_RECEIVED     = 1,  /* Length bytes written and read back */
  PKT_UPDATE_ERASE_FAILED = 2,
  PKT_UPDATE_WRITE_FAILED = 3,
  PKT_UPDATE_INCOMPLETE   = 4,  /* ended or stopped short of Length */
  PKT_UPDATE_TOO_LONG     = 5,  /* more than Length bytes sent */
  PKT_UPDATE_TIMED_OUT    = 6,  /* no transfer started after Ready */
} pkt_update_state_t;

typedef struct {
  uint32_t uptime_ms;
  uint8_t  inputs;         /* PKT_IO bits */
  uint8_t  outputs;        /* PKT_IO bits */
  uint16_t cmds_accepted;
  uint16_t cmds_rejected;
  /* Security counters: the encoder stops each at 65535 */
  uint32_t bad_tags;
  uint32_t replays;
  uint32_t failed_handshakes;
} pkt_status_t;

typedef struct {
  uint32_t     uptime_ms;
  uint16_t     tc_apid;
  uint16_t     tc_seq;
  pkt_result_t result;
} pkt_cmd_ack_t;

/* One image in a Slots report, as its header says */
typedef struct {
  uint8_t  kind;                   /* PKT_IMAGE_NONE, _FORMAT_1, _BUILD_ID */
  bool     dirty;                  /* with PKT_IMAGE_BUILD_ID only */
  uint32_t version;                /* MAJOR << 24 | MINOR << 16 | PATCH */
  uint32_t program_size;
  uint8_t  commit[PKT_COMMIT_LEN]; /* with PKT_IMAGE_BUILD_ID only */
} pkt_image_t;

typedef struct {
  uint32_t    uptime_ms;
  uint32_t    counter;   /* the version counter */
  uint8_t     running;   /* PKT_SLOT_A, PKT_SLOT_B or PKT_SLOT_NONE */
  uint8_t     good;
  uint8_t     pending;
  uint8_t     trial;
  pkt_image_t images[PKT_IMAGE_COUNT];
} pkt_slots_report_t;

typedef struct {
  uint32_t           uptime_ms;
  pkt_update_state_t state;
  uint8_t            slot;            /* PKT_SLOT_A or PKT_SLOT_B */
  uint32_t           bytes_received;
  /* Sent only with PKT_UPDATE_RECEIVED; zeros otherwise, whatever is here */
  uint8_t            sha512[PKT_SHA512_LEN];
} pkt_update_report_t;

/* A received TC, after checking */
typedef struct {
  uint16_t     apid;
  uint16_t     seq;
  pkt_result_t result;  /* PKT_RESULT_ACCEPTED: the fields below are valid */
  uint8_t      mask;    /* Set outputs */
  uint8_t      value;   /* Set outputs */
  uint32_t     length;  /* Update */
  uint8_t      slot;    /* Install */
} pkt_tc_t;

/* True if a TC that pkt_decode_tc() kept must be acknowledged: every TC but
 * a valid Keep-alive, which is neither acknowledged nor counted. */
static inline bool pkt_tc_needs_ack(const pkt_tc_t *tc)
{
  return !(tc->apid == PKT_APID_KEEPALIVE &&
           tc->result == PKT_RESULT_ACCEPTED);
}

/* Each encoder writes one packet to buf and returns its length, or returns 0
 * and writes nothing if cap is too small. */
size_t pkt_encode_status(uint8_t *buf, size_t cap, uint16_t seq,
                         const pkt_status_t *status);
size_t pkt_encode_cmd_ack(uint8_t *buf, size_t cap, uint16_t seq,
                          const pkt_cmd_ack_t *ack);
size_t pkt_encode_update_report(uint8_t *buf, size_t cap, uint16_t seq,
                                const pkt_update_report_t *report);
/* Writes zeros for the fields an image's Kind doesn't have, whatever is in
 * the struct */
size_t pkt_encode_slots_report(uint8_t *buf, size_t cap, uint16_t seq,
                               const pkt_slots_report_t *report);

/* Writes a TM packet's primary header, for a packet of total_len bytes,
 * and its secondary header. For TM built elsewhere, such as the Hello
 * reply in link_handshake.c. */
void pkt_put_tm_headers(uint8_t *buf, uint16_t apid, uint16_t seq,
                        size_t total_len, uint32_t uptime_ms);

/* Checks 2 to 5 of the spec on a datagram received by the STM32: a single,
 * unsegmented version 0 TC. Returns false if it must be discarded;
 * otherwise sets *apid and *seq. */
bool pkt_check_tc_frame(const uint8_t *buf, size_t len, uint16_t *apid,
                        uint16_t *seq);

/* Checks a datagram received by the STM32, in the order the spec gives
 * (checks 2 to 8; the caller does check 1, the sender's address).
 * Handshake TCs (Hello and Finish) are discarded here: the caller routes
 * them to link_handshake.c first, and they're never acknowledged.
 *
 * Returns false if the packet must be discarded without an acknowledgement.
 * Returns true if it passed those framing checks: tc->apid, tc->seq and
 * tc->result are then set. Carry the command out only if tc->result is
 * PKT_RESULT_ACCEPTED, and acknowledge it if pkt_tc_needs_ack() says so. */
bool pkt_decode_tc(const uint8_t *buf, size_t len, pkt_tc_t *tc);

#endif /* LINK_PACKET_H */
