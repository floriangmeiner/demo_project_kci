/*
 * boot_jump.h: start another program from its vector table, as a reset
 * would.
 *
 * Check the table with boot_vectors_ok() first. The caller must leave no
 * interrupt enabled and no peripheral running that the next program
 * doesn't expect, because this only moves VTOR, the stack pointer and the
 * program counter. PRIMASK is left as it is: the application's HAL_Delay()
 * needs interrupts before FreeRTOS starts.
 */
#ifndef BOOT_JUMP_H
#define BOOT_JUMP_H

#include <stdint.h>

/* Sets VTOR to vectors, the stack pointer to its first word, and jumps to
 * its second, the reset handler. Never returns. */
__attribute__((noreturn)) void boot_jump(uint32_t vectors);

#endif /* BOOT_JUMP_H */
