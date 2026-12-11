/*
 * Answering a Hello. See link_hello.h.
 */
#include "link_hello.h"

#include "link_packet.h"
#include "monocypher.h"
#include "rng.h"

hello_result_t hello_answer(hello_gap_t *gap, uint32_t gap_ms,
                            const uint8_t *hello, size_t len,
                            uint32_t now_ms, uint16_t reply_seq,
                            uint8_t reply[HS_REPLY_LEN],
                            hs_pending_t *pending, unsigned *why)
{
  *why = 0u;

  /* Step 1 of "STM32, on a Hello": cheap checks first, so a flood of
   * malformed Hellos costs no RNG reads or X25519 */
  if (len != HS_HELLO_LEN || hello[PKT_PRIMARY_LEN] != HS_SUITE_1) {
    return HELLO_DROPPED;
  }
  /* Unsigned subtraction, so the tick counter wrapping doesn't matter */
  if (gap->any && now_ms - gap->last_ms < gap_ms) {
    return HELLO_TOO_SOON;
  }
  gap->any = true;
  gap->last_ms = now_ms;

  uint8_t secret[HS_KEY_LEN];
  rng_result_t rng = rng_fill(secret, sizeof(secret));
  if (rng != RNG_OK) {
    /* rng_fill() has zeroed secret; nothing else was touched */
    *why = (unsigned)rng;
    return HELLO_RNG_ERROR;
  }

  hs_result_t hs = hs_respond(hello, len, secret, reply_seq, now_ms, reply,
                              pending);
  crypto_wipe(secret, sizeof(secret));   /* hs_respond() did; to be sure */
  if (hs != HS_OK) {
    *why = (unsigned)hs;
    return HELLO_REFUSED;
  }
  return HELLO_ANSWERED;
}
