/*
 * Answering a Hello, the STM32's side: the checks before the handshake,
 * an ephemeral secret from the RNG, then hs_respond().
 *
 * Split out of link.c, which only sends the reply and logs, so the host
 * unit tests can inject each RNG error and check that it stops the
 * handshake. No RTOS or lwIP. See documentation/link_security.md,
 * "What each side does".
 *
 *   hello_result_t r = hello_answer(&gap, LINK_HELLO_GAP_MS, buf, len, now,
 *                                   seq, reply, &pending, &why);
 *   if (r == HELLO_ANSWERED) ... send reply ...
 *   if (hello_failed(r))     ... count a failed handshake ...
 */
#ifndef LINK_HELLO_H
#define LINK_HELLO_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "link_handshake.h"

typedef enum {
  HELLO_ANSWERED = 0,  /* reply holds the Hello reply; send it */
  HELLO_DROPPED,       /* wrong length or suite; not a failed handshake */
  HELLO_TOO_SOON,      /* within the gap after the last answered Hello */
  HELLO_RNG_ERROR,     /* no ephemeral secret; *why is the rng_result_t */
  HELLO_REFUSED,       /* hs_respond() refused it; *why is the hs_result_t */
} hello_result_t;

/* When the last Hello was let through to the RNG, for the gap */
typedef struct {
  uint32_t last_ms;
  bool any;
} hello_gap_t;

/* Answers the Hello in hello[0..len), received at now_ms, unless it's
 * malformed or less than gap_ms after the last one let through. A Hello
 * that reaches the RNG starts a new gap, even if it then fails.
 *
 * Only on HELLO_ANSWERED is reply written and *pending replaced. On
 * HELLO_RNG_ERROR nothing is written: the RNG has wiped and restarted, and
 * the ground station's next Hello reads from it again. *why gives the
 * underlying result for the logs; 0 unless RNG_ERROR or REFUSED. */
hello_result_t hello_answer(hello_gap_t *gap, uint32_t gap_ms,
                            const uint8_t *hello, size_t len,
                            uint32_t now_ms, uint16_t reply_seq,
                            uint8_t reply[HS_REPLY_LEN],
                            hs_pending_t *pending, unsigned *why);

/* True if r counts as a failed handshake in Status */
static inline bool hello_failed(hello_result_t r)
{
  return r == HELLO_RNG_ERROR || r == HELLO_REFUSED;
}

#endif /* LINK_HELLO_H */
