/*
 * Hardware RNG registers, for rng.c. Firmware only: the host unit tests
 * replace these two functions with fakes. See rng.h.
 *
 * CubeMX's MX_RNG_Init() turns on the RNG's clock (48 MHz, from PLLQ) and
 * sets RNGEN before the scheduler starts. Per RM0385's RNG chapter:
 *   - SECS (seed error current status) means the noise source failed its
 *     health check, and DR must not be used.
 *   - CECS (clock error current status) means the RNG clock is too slow
 *     against the AHB clock.
 *   - SEIS and CEIS latch those errors until software writes them to 0.
 *   - A seed error needs RNGEN cleared and set again to restart.
 */
#include "rng.h"

#include "main.h"   /* RNG registers, HAL_GetTick() */

#define SEED_ERRORS  (RNG_SR_SECS | RNG_SR_SEIS)
#define CLOCK_ERRORS (RNG_SR_CECS | RNG_SR_CEIS)

static rng_result_t check(uint32_t sr)
{
  if ((sr & SEED_ERRORS) != 0u) {
    return RNG_SEED_ERROR;
  }
  if ((sr & CLOCK_ERRORS) != 0u) {
    return RNG_CLOCK_ERROR;
  }
  return RNG_OK;
}

rng_result_t rng_hw_read(uint32_t *word)
{
  uint32_t start = HAL_GetTick();

  for (;;) {
    uint32_t sr = RNG->SR;
    rng_result_t result = check(sr);
    if (result != RNG_OK) {
      return result;
    }
    if ((sr & RNG_SR_DRDY) != 0u) {
      uint32_t value = RNG->DR;
      /* An error raised while this word was made means it can't be
       * trusted either, so check again after reading it */
      result = check(RNG->SR);
      if (result == RNG_OK) {
        *word = value;
      }
      return result;
    }
    /* A new word takes about 40 RNG clocks, under 1 us, so this only
     * trips if the RNG has stopped */
    if (HAL_GetTick() - start > RNG_HW_WAIT_MS) {
      return RNG_TIMEOUT;
    }
  }
}

void rng_hw_restart(void)
{
  RNG->SR = 0u;   /* clears SEIS and CEIS; the other bits are read-only */
  RNG->CR &= ~RNG_CR_RNGEN;
  RNG->CR |= RNG_CR_RNGEN;
}
