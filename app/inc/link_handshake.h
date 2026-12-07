/*
 * The link handshake, STM32 side: answers a Hello and checks the Finish,
 * as specified in documentation/link_security.md#handshake.
 *
 * No I/O and no RNG: the caller passes the received packets and a fresh
 * ephemeral secret from rng_fill(), and sends the Hello reply. So the host
 * unit tests run it against the shared vectors in
 * tests/vectors/link_handshake.json. Signatures go through identity.h.
 *
 *   hs_pending_t pending;            (static, owned by linkTask)
 *   hs_keys_t keys;
 *
 *   on a Hello:   hs_respond(hello, len, secret, seq, uptime, reply,
 *                            &pending)   -> send reply if HS_OK
 *   on a Finish:  hs_finish(&pending, finish, len, &keys)
 *                                        -> session starts if HS_OK
 *
 * Every secret is wiped before these functions return, except the ones
 * the pending handshake and the session keys must keep. hs_wipe() wipes a
 * pending handshake; crypto_wipe() the keys when the session ends.
 */
#ifndef LINK_HANDSHAKE_H
#define LINK_HANDSHAKE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* Suite 1: X25519, Ed25519, HKDF-SHA-512, ChaCha20-Poly1305 */
#define HS_SUITE_1        1u
#define HS_HELLO_LEN      39u
#define HS_REPLY_LEN      139u
#define HS_FINISH_LEN     102u
#define HS_KEY_LEN        32u

/* The session's traffic keys, one per direction */
typedef struct {
  uint8_t tm_key[HS_KEY_LEN];   /* STM32 to ground */
  uint8_t tc_key[HS_KEY_LEN];   /* ground to STM32 */
} hs_keys_t;

/* A Hello reply sent, waiting for its Finish */
typedef struct {
  bool active;
  uint8_t th3[64];              /* transcript hash, for the Finish */
  uint8_t gnd_fin[HS_KEY_LEN];  /* key of the ground's Finished MAC */
  hs_keys_t keys;               /* the session's keys, if Finish checks out */
} hs_pending_t;

typedef enum {
  HS_OK = 0,
  HS_BAD_PACKET,     /* wrong length, header or Suite: discard it */
  HS_LOW_ORDER,      /* the ground's ephemeral key gives an all-zero secret */
  HS_NO_IDENTITY,    /* this build has no device key, so it can't sign */
  HS_NO_PENDING,     /* a Finish with no Hello reply waiting for it */
  HS_BAD_MAC,        /* the ground's Finished MAC is wrong */
  HS_BAD_SIGNATURE,  /* the ground's signature is wrong */
} hs_result_t;

/* Answers a Hello of len bytes, checked here from its primary header on.
 * eph_secret is the STM32's ephemeral X25519 secret, fresh from the RNG;
 * it's always wiped. On HS_OK, reply holds the Hello reply to send, with
 * sequence count reply_seq, and *pending is replaced. Otherwise *pending
 * is left as it was and reply holds nothing to send. */
hs_result_t hs_respond(const uint8_t *hello, size_t len,
                       uint8_t eph_secret[HS_KEY_LEN], uint16_t reply_seq,
                       uint32_t uptime_ms, uint8_t reply[HS_REPLY_LEN],
                       hs_pending_t *pending);

/* Checks a Finish of len bytes against *pending: its MAC, then the ground
 * station's signature. On HS_OK, *keys holds the session keys. On
 * HS_BAD_MAC or HS_BAD_SIGNATURE, the pending handshake is wiped, as the
 * spec says. A packet that isn't a well-formed Finish (HS_BAD_PACKET)
 * leaves it waiting. */
hs_result_t hs_finish(hs_pending_t *pending, const uint8_t *finish,
                      size_t len, hs_keys_t *keys);

/* Wipes a pending handshake, and marks it inactive */
void hs_wipe(hs_pending_t *pending);

#endif /* LINK_HANDSHAKE_H */
