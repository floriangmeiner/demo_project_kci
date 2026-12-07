/*
 * The link handshake, STM32 side. See link_handshake.h, and the key
 * schedule in documentation/link_security.md#key-schedule:
 *
 *   TH2     = SHA-512(C || Hello || Hello reply up to its ephemeral key)
 *   TH3     = SHA-512(C || Hello || whole Hello reply)
 *   PRK     = HMAC(key = TH2, message = shared)
 *   dev_fin = Expand(PRK, "device finished")
 *   gnd_fin = Expand(PRK, "ground finished")
 *   tm_key  = Expand(PRK, "tm key" || TH3)
 *   tc_key  = Expand(PRK, "tc key" || TH3)
 */
#include "link_handshake.h"

#include <string.h>

#include "identity.h"
#include "link_packet.h"
#include "monocypher.h"
#include "monocypher-ed25519.h"

#define HASH_LEN 64u
#define MAC_LEN  32u

/* Hello reply fields */
#define REPLY_ALG    (PKT_PRIMARY_LEN + PKT_SECONDARY_LEN)   /* 10 */
#define REPLY_EPH    (REPLY_ALG + 1u)                         /* 11 */
#define REPLY_SIG    (REPLY_EPH + HS_KEY_LEN)                 /* 43 */
#define REPLY_MAC    (REPLY_SIG + IDENTITY_SIG_LEN)           /* 107 */

/* Hello and Finish fields */
#define HELLO_SUITE  PKT_PRIMARY_LEN                          /* 6 */
#define HELLO_EPH    (HELLO_SUITE + 1u)                       /* 7 */
#define FINISH_SIG   PKT_PRIMARY_LEN                          /* 6 */
#define FINISH_MAC   (FINISH_SIG + IDENTITY_SIG_LEN)          /* 70 */

_Static_assert(REPLY_MAC + MAC_LEN == HS_REPLY_LEN, "Hello reply layout");
_Static_assert(HELLO_EPH + HS_KEY_LEN == HS_HELLO_LEN, "Hello layout");
_Static_assert(FINISH_MAC + MAC_LEN == HS_FINISH_LEN, "Finish layout");

/* Labels: ASCII, no terminator */
static const uint8_t CONTEXT[] = "kepler-link v1";
static const uint8_t DEVICE_SIG_LABEL[] = "device signature";
static const uint8_t GROUND_SIG_LABEL[] = "ground signature";
static const uint8_t DEVICE_FIN_LABEL[] = "device finished";
static const uint8_t GROUND_FIN_LABEL[] = "ground finished";
static const uint8_t TM_KEY_LABEL[] = "tm key";
static const uint8_t TC_KEY_LABEL[] = "tc key";
#define LABEL_LEN(l) (sizeof(l) - 1u)

/* The signature labels are the same length, so one buffer fits either */
_Static_assert(LABEL_LEN(DEVICE_SIG_LABEL) == LABEL_LEN(GROUND_SIG_LABEL),
               "signature labels");
#define SIGNED_LEN (LABEL_LEN(DEVICE_SIG_LABEL) + HASH_LEN)

/* SHA-512(C || hello || reply[0..reply_len)) */
static void transcript_hash(uint8_t th[HASH_LEN], const uint8_t *hello,
                            const uint8_t *reply, size_t reply_len)
{
  crypto_sha512_ctx ctx;
  crypto_sha512_init(&ctx);
  crypto_sha512_update(&ctx, CONTEXT, LABEL_LEN(CONTEXT));
  crypto_sha512_update(&ctx, hello, HS_HELLO_LEN);
  crypto_sha512_update(&ctx, reply, reply_len);
  crypto_sha512_final(&ctx, th);
}

/* Expand(PRK, label || th, 32), with th optional */
static void expand(uint8_t out[HS_KEY_LEN], const uint8_t prk[HASH_LEN],
                   const uint8_t *label, size_t label_len,
                   const uint8_t *th)
{
  uint8_t info[8u + HASH_LEN];
  memcpy(info, label, label_len);
  size_t info_len = label_len;
  if (th != NULL) {
    memcpy(&info[label_len], th, HASH_LEN);
    info_len += HASH_LEN;
  }
  crypto_sha512_hkdf_expand(out, HS_KEY_LEN, prk, HASH_LEN, info, info_len);
}

/* The first 32 bytes of HMAC(key, th) */
static void finished_mac(uint8_t mac[MAC_LEN], const uint8_t key[HS_KEY_LEN],
                         const uint8_t th[HASH_LEN])
{
  uint8_t full[HASH_LEN];
  crypto_sha512_hmac(full, key, HS_KEY_LEN, th, HASH_LEN);
  memcpy(mac, full, MAC_LEN);
  crypto_wipe(full, sizeof(full));
}

static bool all_zero(const uint8_t *p, size_t len)
{
  uint8_t acc = 0u;
  for (size_t i = 0u; i < len; i++) {
    acc |= p[i];   /* no early exit, so the time doesn't depend on it */
  }
  return acc == 0u;
}

static bool is_hello(const uint8_t *buf, size_t len)
{
  uint16_t apid;
  uint16_t seq;
  return pkt_check_tc_frame(buf, len, &apid, &seq) &&
         apid == PKT_APID_HELLO && len == HS_HELLO_LEN &&
         buf[HELLO_SUITE] == HS_SUITE_1;
}

static bool is_finish(const uint8_t *buf, size_t len)
{
  uint16_t apid;
  uint16_t seq;
  return pkt_check_tc_frame(buf, len, &apid, &seq) &&
         apid == PKT_APID_FINISH && len == HS_FINISH_LEN;
}

hs_result_t hs_respond(const uint8_t *hello, size_t len,
                       uint8_t eph_secret[HS_KEY_LEN], uint16_t reply_seq,
                       uint32_t uptime_ms, uint8_t reply[HS_REPLY_LEN],
                       hs_pending_t *pending)
{
  if (!is_hello(hello, len)) {
    crypto_wipe(eph_secret, HS_KEY_LEN);
    return HS_BAD_PACKET;
  }
  if (identity_device_alg() == IDENTITY_ALG_NONE) {
    crypto_wipe(eph_secret, HS_KEY_LEN);
    return HS_NO_IDENTITY;
  }

  uint8_t shared[HS_KEY_LEN];
  crypto_x25519(shared, eph_secret, &hello[HELLO_EPH]);
  /* Up to the ephemeral key, the reply is known now */
  pkt_put_tm_headers(reply, PKT_APID_HELLO_REPLY, reply_seq, HS_REPLY_LEN,
                     uptime_ms);
  reply[REPLY_ALG] = identity_device_alg();
  crypto_x25519_public_key(&reply[REPLY_EPH], eph_secret);
  crypto_wipe(eph_secret, HS_KEY_LEN);

  /* A low-order public key gives all zeros, whatever our secret was
   * (RFC 7748, section 6.1) */
  if (all_zero(shared, sizeof(shared))) {
    memset(reply, 0, HS_REPLY_LEN);
    return HS_LOW_ORDER;
  }

  uint8_t th2[HASH_LEN];
  uint8_t prk[HASH_LEN];
  uint8_t dev_fin[HS_KEY_LEN];
  transcript_hash(th2, hello, reply, REPLY_SIG);
  crypto_sha512_hmac(prk, th2, HASH_LEN, shared, sizeof(shared));
  crypto_wipe(shared, sizeof(shared));
  expand(dev_fin, prk, DEVICE_FIN_LABEL, LABEL_LEN(DEVICE_FIN_LABEL), NULL);

  hs_pending_t next;
  expand(next.gnd_fin, prk, GROUND_FIN_LABEL, LABEL_LEN(GROUND_FIN_LABEL),
         NULL);

  uint8_t signed_msg[SIGNED_LEN];
  memcpy(signed_msg, DEVICE_SIG_LABEL, LABEL_LEN(DEVICE_SIG_LABEL));
  memcpy(&signed_msg[LABEL_LEN(DEVICE_SIG_LABEL)], th2, HASH_LEN);
  bool signed_ok = identity_device_sign(&reply[REPLY_SIG], signed_msg,
                                        sizeof(signed_msg));
  finished_mac(&reply[REPLY_MAC], dev_fin, th2);
  crypto_wipe(dev_fin, sizeof(dev_fin));

  transcript_hash(next.th3, hello, reply, HS_REPLY_LEN);
  expand(next.keys.tm_key, prk, TM_KEY_LABEL, LABEL_LEN(TM_KEY_LABEL),
         next.th3);
  expand(next.keys.tc_key, prk, TC_KEY_LABEL, LABEL_LEN(TC_KEY_LABEL),
         next.th3);
  crypto_wipe(prk, sizeof(prk));

  if (!signed_ok) {
    crypto_wipe(&next, sizeof(next));
    memset(reply, 0, HS_REPLY_LEN);
    return HS_NO_IDENTITY;
  }

  /* A new Hello replaces a pending one */
  next.active = true;
  hs_wipe(pending);
  *pending = next;
  crypto_wipe(&next, sizeof(next));
  return HS_OK;
}

hs_result_t hs_finish(hs_pending_t *pending, const uint8_t *finish,
                      size_t len, hs_keys_t *keys)
{
  if (!is_finish(finish, len)) {
    return HS_BAD_PACKET;
  }
  if (!pending->active) {
    return HS_NO_PENDING;
  }

  /* The MAC first: it's cheap, and checked in constant time */
  uint8_t mac[MAC_LEN];
  finished_mac(mac, pending->gnd_fin, pending->th3);
  int mac_ok = crypto_verify32(mac, &finish[FINISH_MAC]) == 0;
  crypto_wipe(mac, sizeof(mac));
  if (!mac_ok) {
    hs_wipe(pending);
    return HS_BAD_MAC;
  }

  uint8_t signed_msg[SIGNED_LEN];
  memcpy(signed_msg, GROUND_SIG_LABEL, LABEL_LEN(GROUND_SIG_LABEL));
  memcpy(&signed_msg[LABEL_LEN(GROUND_SIG_LABEL)], pending->th3, HASH_LEN);
  if (!identity_ground_verify(&finish[FINISH_SIG], signed_msg,
                              sizeof(signed_msg))) {
    hs_wipe(pending);
    return HS_BAD_SIGNATURE;
  }

  *keys = pending->keys;
  hs_wipe(pending);
  return HS_OK;
}

void hs_wipe(hs_pending_t *pending)
{
  crypto_wipe(pending, sizeof(*pending));   /* active becomes false too */
}
