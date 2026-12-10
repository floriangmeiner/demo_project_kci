/*
 * Secured packets. See link_secure.h.
 *
 * Monocypher's crypto_aead_write() and _read() change the context's key
 * after each message. A new context per packet, from crypto_aead_init_ietf()
 * with the packet's own nonce, gives plain RFC 8439 ChaCha20-Poly1305,
 * which is what the ground station's library does.
 */
#include "link_secure.h"

#include <string.h>

#include "link_packet.h"
#include "monocypher.h"

#define PRIMARY_LEN  PKT_PRIMARY_LEN
#define AAD_LEN      (PRIMARY_LEN + SEC_SEQ_LEN)
#define NONCE_LEN    12u

static void put_u64(uint8_t *p, uint64_t v)
{
  for (unsigned i = 0u; i < 8u; i++) {
    p[i] = (uint8_t)(v >> (56u - 8u * i));
  }
}

static uint64_t get_u64(const uint8_t *p)
{
  uint64_t v = 0u;
  for (unsigned i = 0u; i < 8u; i++) {
    v = (v << 8) | p[i];
  }
  return v;
}

/* A packet's Data length field: its length after the primary header,
 * minus 1 */
static void put_data_len(uint8_t *header, size_t total_len)
{
  uint16_t dl = (uint16_t)(total_len - PRIMARY_LEN - 1u);
  header[4] = (uint8_t)(dl >> 8);
  header[5] = (uint8_t)dl;
}

static void nonce_of(uint8_t nonce[NONCE_LEN], const uint8_t seq[SEC_SEQ_LEN])
{
  memset(nonce, 0, NONCE_LEN - SEC_SEQ_LEN);
  memcpy(&nonce[NONCE_LEN - SEC_SEQ_LEN], seq, SEC_SEQ_LEN);
}

void sec_tx_init(sec_tx_t *tx, const uint8_t key[SEC_KEY_LEN])
{
  memcpy(tx->key, key, SEC_KEY_LEN);
  tx->next_seq = 0u;
}

void sec_rx_init(sec_rx_t *rx, const uint8_t key[SEC_KEY_LEN])
{
  memcpy(rx->key, key, SEC_KEY_LEN);
  rx->last_seq = 0u;
  rx->any = false;
}

void sec_tx_wipe(sec_tx_t *tx)
{
  crypto_wipe(tx, sizeof(*tx));
}

void sec_rx_wipe(sec_rx_t *rx)
{
  crypto_wipe(rx, sizeof(*rx));
}

size_t sec_wrap(sec_tx_t *tx, const uint8_t *plain, size_t plain_len,
                uint8_t *out, size_t cap)
{
  size_t len = plain_len + SEC_OVERHEAD;
  if (plain_len < PRIMARY_LEN + 1u || cap < len ||
      tx->next_seq == UINT64_MAX) {
    return 0u;
  }

  memcpy(out, plain, PRIMARY_LEN);
  put_data_len(out, len);
  put_u64(&out[PRIMARY_LEN], tx->next_seq);
  tx->next_seq++;

  uint8_t nonce[NONCE_LEN];
  nonce_of(nonce, &out[PRIMARY_LEN]);
  size_t body_len = plain_len - PRIMARY_LEN;
  crypto_aead_ctx ctx;
  crypto_aead_init_ietf(&ctx, tx->key, nonce);
  crypto_aead_write(&ctx, &out[AAD_LEN], &out[AAD_LEN + body_len],
                    out, AAD_LEN, &plain[PRIMARY_LEN], body_len);
  crypto_wipe(&ctx, sizeof(ctx));
  return len;
}

sec_result_t sec_unwrap(sec_rx_t *rx, const uint8_t *in, size_t len,
                        uint8_t *plain, size_t cap, size_t *plain_len)
{
  if (len < SEC_MIN_LEN || cap < len - SEC_OVERHEAD) {
    return SEC_TOO_SHORT;
  }

  size_t body_len = len - AAD_LEN - SEC_TAG_LEN;
  uint8_t nonce[NONCE_LEN];
  nonce_of(nonce, &in[PRIMARY_LEN]);
  crypto_aead_ctx ctx;
  crypto_aead_init_ietf(&ctx, rx->key, nonce);
  int bad = crypto_aead_read(&ctx, &plain[PRIMARY_LEN], &in[len - SEC_TAG_LEN],
                             in, AAD_LEN, &in[AAD_LEN], body_len);
  crypto_wipe(&ctx, sizeof(ctx));
  if (bad) {
    return SEC_BAD_TAG;   /* Monocypher has written nothing to plain */
  }

  uint64_t seq = get_u64(&in[PRIMARY_LEN]);
  if (rx->any && seq <= rx->last_seq) {
    crypto_wipe(&plain[PRIMARY_LEN], body_len);
    return SEC_REPLAY;
  }
  rx->last_seq = seq;
  rx->any = true;

  memcpy(plain, in, PRIMARY_LEN);
  *plain_len = PRIMARY_LEN + body_len;
  put_data_len(plain, *plain_len);
  return SEC_OK;
}
