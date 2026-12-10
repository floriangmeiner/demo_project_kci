/*
 * Secured packets: ChaCha20-Poly1305 around a link packet, as specified in
 * documentation/link_security.md#secured-packets.
 *
 *   wire:  primary header | sequence number | encrypted data | tag
 *          6 bytes          8 bytes            (as plain)       16 bytes
 *          '--- associated data ---------'
 *
 * The packet layer (link_packet.c) still builds and checks the plain
 * packet: sec_wrap() turns a plain packet into a secured one, and
 * sec_unwrap() a secured one back, with its Data length set to match. No
 * I/O, so the host unit tests run it against tests/vectors/.
 *
 * Each direction has its own key and its own 64-bit sequence number, which
 * is also the nonce: 4 zero bytes, then the number, big-endian. A sender's
 * number only goes up, so a nonce never repeats under one key.
 */
#ifndef LINK_SECURE_H
#define LINK_SECURE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define SEC_KEY_LEN      32u
#define SEC_SEQ_LEN      8u
#define SEC_TAG_LEN      16u
#define SEC_OVERHEAD     (SEC_SEQ_LEN + SEC_TAG_LEN)

/* The smallest secured packet: a primary header, one data byte, and the
 * overhead */
#define SEC_MIN_LEN      (6u + 1u + SEC_OVERHEAD)

typedef struct {
  uint8_t key[SEC_KEY_LEN];
  uint64_t next_seq;   /* the number the next packet gets */
} sec_tx_t;

typedef struct {
  uint8_t key[SEC_KEY_LEN];
  uint64_t last_seq;   /* the highest number accepted */
  bool any;            /* false until one packet is accepted */
} sec_rx_t;

typedef enum {
  SEC_OK = 0,
  SEC_TOO_SHORT,   /* no room for a security header, data and a tag */
  SEC_BAD_TAG,     /* forged, corrupted, or under another key */
  SEC_REPLAY,      /* authentic, but its number isn't above the last one */
} sec_result_t;

/* Start a direction with a session key; sec_wipe_*() when it ends */
void sec_tx_init(sec_tx_t *tx, const uint8_t key[SEC_KEY_LEN]);
void sec_rx_init(sec_rx_t *rx, const uint8_t key[SEC_KEY_LEN]);
void sec_tx_wipe(sec_tx_t *tx);
void sec_rx_wipe(sec_rx_t *rx);

/* Secures the plain packet of plain_len bytes (at least 7) into out, and
 * returns its length, plain_len + SEC_OVERHEAD. Returns 0 if out is too
 * small, or if the sequence numbers are used up: the session must then
 * end, rather than send number 2^64 - 1. */
size_t sec_wrap(sec_tx_t *tx, const uint8_t *plain, size_t plain_len,
                uint8_t *out, size_t cap);

/* Checks and decrypts a secured packet of len bytes that has passed checks
 * 1 to 5 of the packet spec. On SEC_OK, plain holds the plain packet and
 * *plain_len its length; cap must be at least len - SEC_OVERHEAD. The tag
 * is checked before the sequence number, so only an authentic packet can
 * count as a replay. On any error, plain holds nothing. */
sec_result_t sec_unwrap(sec_rx_t *rx, const uint8_t *in, size_t len,
                        uint8_t *plain, size_t cap, size_t *plain_len);

#endif /* LINK_SECURE_H */
