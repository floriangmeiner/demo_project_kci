/*
 * ATECC608 probe: checks that the chip answers on I2C1, without changing it.
 *
 * Build it in with `make ATECC_PROBE=1` (run `make clean` first). The
 * default, ATECC_PROBE=0, builds no probe code.
 *
 * It wakes the chip, checks the wake response, reads the revision with the
 * Info command and puts the chip back to sleep. It never writes the
 * configuration or data zones and never locks anything, so it's safe to run
 * on an unconfigured chip. The revision isn't secret, so printing it is fine.
 *
 * Wiring: I2C1, SCL on PB8 (CN7 pin 10), SDA on PB9 (CN7 pin 9), 7-bit
 * address 0x60. See documentation/system_connections.md.
 */
#ifndef ATECC_PROBE_H
#define ATECC_PROBE_H

#include "main.h"   /* HAL handle types */

#ifndef ATECC_PROBE
#define ATECC_PROBE 0
#endif

#if ATECC_PROBE

/* Run from a thread after the scheduler has started. Prints each step and
 * PASS or FAIL to the UART, then returns. */
void atecc_probe_run(I2C_HandleTypeDef *hi2c, UART_HandleTypeDef *huart);

#else

static inline void atecc_probe_run(I2C_HandleTypeDef *hi2c,
                                   UART_HandleTypeDef *huart)
{
  (void)hi2c;
  (void)huart;
}

#endif /* ATECC_PROBE */

#endif /* ATECC_PROBE_H */
