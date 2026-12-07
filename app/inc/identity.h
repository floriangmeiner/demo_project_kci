/*
 * The link's identity keys: the STM32 signs with its own, and checks the
 * ground station's signatures against the one it pins.
 *
 * The handshake only calls these functions, so Slice 8 can move the device
 * key into the ATECC608B without changing it: identity.c then signs with
 * ECDSA P-256 on the chip, and identity_device_alg() returns
 * IDENTITY_ALG_P256, the algorithm byte the Hello reply carries.
 *
 * Until then the device key is a software Ed25519 test key, built in only
 * with LINK_TEST_KEY=1, from keys/ through a generated header. With
 * LINK_TEST_KEY=0 there is no device key: identity_device_alg() returns
 * IDENTITY_ALG_NONE, signing fails, and the STM32 can't complete a
 * handshake.
 *
 * Neither function logs anything, or keeps a secret after it returns.
 * See documentation/link_security.md#keys.
 */
#ifndef IDENTITY_H
#define IDENTITY_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifndef LINK_TEST_KEY
#define LINK_TEST_KEY 0
#endif

#define IDENTITY_SIG_LEN      64u

/* The Hello reply's signature algorithm byte */
#define IDENTITY_ALG_NONE     0u   /* no device key in this build */
#define IDENTITY_ALG_ED25519  1u   /* software test key, Slice 3 */
#define IDENTITY_ALG_P256     2u   /* ATECC608B, Slice 8 */

/* The algorithm identity_device_sign() uses */
uint8_t identity_device_alg(void);

/* Signs msg with the STM32's identity key. Returns false, with sig all
 * zeros, if this build has no device key. */
bool identity_device_sign(uint8_t sig[IDENTITY_SIG_LEN],
                          const uint8_t *msg, size_t len);

/* Checks an Ed25519 signature by the ground station's pinned key */
bool identity_ground_verify(const uint8_t sig[IDENTITY_SIG_LEN],
                            const uint8_t *msg, size_t len);

#endif /* IDENTITY_H */
