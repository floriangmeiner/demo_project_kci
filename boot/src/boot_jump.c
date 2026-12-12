/*
 * boot_jump.c: start another program from its vector table. See
 * boot_jump.h.
 */
#include "boot_jump.h"

#include "stm32f7xx.h"

void boot_jump(uint32_t vectors)
{
  SCB->VTOR = vectors;
  __DSB();
  __ISB();

  /* In assembly, because once MSP changes, C code could no longer use its
   * stack frame. */
  __asm volatile("ldr r1, [%0]     \n"
                 "msr msp, r1      \n"
                 "ldr r1, [%0, #4] \n"
                 "bx  r1           \n"
                 :
                 : "r"(vectors)
                 : "r1", "memory");
  __builtin_unreachable();
}
