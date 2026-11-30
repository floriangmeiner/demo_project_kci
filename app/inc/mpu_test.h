/*
 * MPU violation tests: each one breaks one MPU rule on purpose, so the fault
 * handlers can be checked on the board.
 *
 * Choose one test at build time with `make MPU_TEST=n` (run `make clean`
 * first). The default, MPU_TEST=0, builds no test code, so a normal or
 * release build never contains one.
 *
 *   1  Read address 0x0                 region 5, null guard
 *   2  Execute an instruction from RAM  region 3, RAM is never executable
 *   3  Write to internal flash          region 4, read-only
 *   4  Write to the QSPI flash window   region 2, read-only
 *   5  Overflow the main stack in an
 *      interrupt handler                region 6, main stack guard
 *
 * The result is in fault_record (stm32f7xx_it.c) and the SCB fault
 * registers. See documentation/core_cortexM7.md, "Tests".
 */
#ifndef MPU_TEST_H
#define MPU_TEST_H

#include "main.h"   /* HAL handle types */

#ifndef MPU_TEST
#define MPU_TEST 0
#endif

#if MPU_TEST

/* Run from a thread after the scheduler has started. Prints which test it
 * is to the UART, then breaks the rule; it only returns if no fault came. */
void mpu_test_run(UART_HandleTypeDef *huart);

#else

static inline void mpu_test_run(UART_HandleTypeDef *huart) { (void)huart; }

#endif /* MPU_TEST */

#endif /* MPU_TEST_H */
