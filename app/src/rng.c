/*
 * Hardware RNG wrapper: the part that doesn't touch registers, so the host
 * unit tests can check it with a fake RNG. See rng.h.
 */
#include "rng.h"

static uint32_t errors;

/* Zeroes in a way the compiler can't drop, even though buf isn't read
 * again. Monocypher's crypto_wipe() does the same; this file doesn't use
 * Monocypher, so its unit test doesn't need it. */
static void wipe(void *buf, size_t len)
{
  volatile uint8_t *p = buf;
  while (len--) {
    *p++ = 0u;
  }
}

rng_result_t rng_fill(void *buf, size_t len)
{
  uint8_t *out = buf;
  uint32_t word = 0u;
  uint32_t prev = 0u;
  rng_result_t result = RNG_OK;

  for (size_t i = 0u; i < len && result == RNG_OK; ) {
    result = rng_hw_read(&word);
    /* A continuous test, as FIPS 140-2 asked for: a generator stuck on one
     * value repeats it. A good one repeats a word once in 2^32 reads, so
     * a false alarm costs one handshake that rarely. */
    if (result == RNG_OK && i > 0u && word == prev) {
      result = RNG_STUCK;
    }
    prev = word;
    for (unsigned b = 0u; b < 4u && i < len && result == RNG_OK; b++) {
      out[i++] = (uint8_t)(word >> (8u * b));
    }
  }
  wipe(&word, sizeof(word));
  wipe(&prev, sizeof(prev));

  if (result != RNG_OK) {
    wipe(buf, len);
    errors++;
    rng_hw_restart();
  }
  return result;
}

uint32_t rng_error_count(void)
{
  return errors;
}
