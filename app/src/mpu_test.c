/*
 * MPU violation tests. See app/inc/mpu_test.h for how to choose one, and
 * documentation/core_cortexM7.md for the expected results.
 *
 * Each address comes from a volatile variable, so the compiler can't see a
 * constant bad address and replace the access with a trap instruction,
 * which would raise a UsageFault instead of testing the MPU.
 */
#include "mpu_test.h"

#if MPU_TEST

#include <stdint.h>

#include "cmsis_os.h"

#if MPU_TEST < 1 || MPU_TEST > 5
#error "MPU_TEST must be 0 (off) or 1 to 5"
#endif

static UART_HandleTypeDef *uart;

static void say(const char *s)
{
  uint16_t n = 0u;
  while (s[n] != '\0')
  {
    n++;
  }
  /* Polled, and returns once the last bit is out, before the fault */
  (void)HAL_UART_Transmit(uart, (const uint8_t *)s, n, 100u);
}

#if MPU_TEST == 2
/* Two Thumb "bx lr" instructions, in RAM (.data) */
static uint16_t ram_code[2] __attribute__((aligned(4))) = { 0x4770u, 0x4770u };
#endif

#if MPU_TEST == 5
/* Each call keeps 64 bytes of its own on the stack, and uses the result
 * after the call, so the compiler can't turn it into a loop. The depth limit
 * is far past the 1 KB main stack; it only keeps -Winfinite-recursion quiet. */
static uint32_t __attribute__((noinline)) recurse(uint32_t depth)
{
  volatile uint32_t pad[16];
  pad[0] = depth;
  if (depth > 100000u)
  {
    return 0u;
  }
  return recurse(depth + 1u) + pad[0];
}

/* The FMC isn't used, so its interrupt is free for the test. Interrupt
 * handlers run on the main stack, which region 6 guards. */
void FMC_IRQHandler(void)
{
  (void)recurse(0u);
}
#endif

void mpu_test_run(UART_HandleTypeDef *huart)
{
  uart = huart;

  /* Let the boot finish, and the boot line and SystemView start go out */
  osDelay(1000);

#if MPU_TEST == 1
  say("MPU test 1: read 0x00000000 (null guard); expect MemManage, "
      "DACCVIOL, MMFAR 0x00000000\r\n");
  volatile uintptr_t addr = 0x00000000u;
  volatile uint32_t value = *(volatile uint32_t *)addr;
  (void)value;
#elif MPU_TEST == 2
  say("MPU test 2: execute from RAM; expect MemManage, IACCVIOL\r\n");
  volatile uintptr_t addr = (uintptr_t)ram_code | 1u;   /* Thumb bit */
  void (*fn)(void) = (void (*)(void))addr;
  __DSB();
  __ISB();
  fn();
#elif MPU_TEST == 3
  say("MPU test 3: write 0x08000000 (internal flash); expect MemManage, "
      "DACCVIOL, MMFAR 0x08000000\r\n");
  volatile uintptr_t addr = 0x08000000u;
  *(volatile uint32_t *)addr = 0u;
#elif MPU_TEST == 4
  say("MPU test 4: write 0x90000000 (QSPI window); expect MemManage, "
      "DACCVIOL, MMFAR 0x90000000\r\n");
  volatile uintptr_t addr = 0x90000000u;
  *(volatile uint32_t *)addr = 0u;
#elif MPU_TEST == 5
  say("MPU test 5: overflow the main stack in an interrupt; expect "
      "HardFault, FORCED, MSTKERR\r\n");
  NVIC_SetPriority(FMC_IRQn, 5u);
  NVIC_EnableIRQ(FMC_IRQn);
  NVIC_SetPendingIRQ(FMC_IRQn);
  __DSB();
  __ISB();
#endif

  /* Only reached if the MPU let the access through */
  say("MPU test: NO FAULT, the rule wasn't enforced\r\n");
}

#endif /* MPU_TEST */
