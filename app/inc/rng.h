/*
 * Random bytes from the STM32's hardware RNG, with its error flags checked.
 *
 * The link's ephemeral X25519 keys come from here, so a fault must stop key
 * generation rather than hand out weak bytes. HAL_RNG_GenerateRandomNumber()
 * only waits for data ready; it doesn't look at the seed and clock error
 * flags, so this code reads the RNG's registers itself.
 *
 *   uint8_t secret[32];
 *   if (rng_fill(secret, sizeof(secret)) != RNG_OK) {
 *     ... give up on this handshake; secret is all zeros ...
 *   }
 *
 * On any error, rng_fill() zeroes the whole buffer, restarts the RNG and
 * returns the error. It doesn't retry: the caller abandons what it was
 * doing, and the next attempt (the ground station's next Hello) reads
 * again from the restarted RNG.
 *
 * Only linkTask calls it, so it has no lock. See
 * documentation/link_security.md#handling-secrets.
 */
#ifndef RNG_H
#define RNG_H

#include <stddef.h>
#include <stdint.h>

typedef enum {
  RNG_OK = 0,
  RNG_SEED_ERROR,    /* the noise source failed its health check */
  RNG_CLOCK_ERROR,   /* the RNG clock is too slow */
  RNG_TIMEOUT,       /* no data within RNG_HW_WAIT_MS */
  RNG_STUCK,         /* the same 32-bit word twice in a row */
} rng_result_t;

/* Fills buf with len random bytes. On error, buf is all zeros. */
rng_result_t rng_fill(void *buf, size_t len);

/* Errors since boot, for the logs and the security counters */
uint32_t rng_error_count(void);

/* --- Hardware hooks -------------------------------------------------------
 * Implemented in rng_hw.c, which touches the registers. The host unit tests
 * replace them with fakes, so rng.c is tested without the hardware. */

#define RNG_HW_WAIT_MS 2u

/* One 32-bit word, or the error that stopped it */
rng_result_t rng_hw_read(uint32_t *word);

/* Clears the error flags and restarts the RNG after an error */
void rng_hw_restart(void);

#endif /* RNG_H */
