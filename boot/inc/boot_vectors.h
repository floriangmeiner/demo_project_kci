/*
 * boot_vectors.h: check a program's vector table before jumping to it.
 *
 * The last of the checks in documentation/system_memory.md#the-signed-images:
 * the initial stack pointer must point into RAM, and the reset handler into
 * the program. Erased flash (all 0xFF) fails both, so a stage never jumps
 * into an empty sector. Plain C with no hardware access, so it runs in the
 * host unit tests too.
 */
#ifndef BOOT_VECTORS_H
#define BOOT_VECTORS_H

#include <stdbool.h>
#include <stdint.h>

/* The STM32F746's 320 KB of RAM, DTCM to the end of SRAM2. End is one past
 * the last byte, which is where a full-descending stack starts. */
#define BOOT_RAM_START 0x20000000u
#define BOOT_RAM_END   0x20050000u

/*
 * True if a vector table whose first two words are initial_sp and
 * reset_handler is fit to jump to, for a program occupying code_start up to
 * code_start + code_length:
 *   - initial_sp is word-aligned, above BOOT_RAM_START and at most
 *     BOOT_RAM_END;
 *   - reset_handler has the Thumb bit set, and without it lies inside the
 *     program, past its vector table's first two words.
 */
bool boot_vectors_ok(uint32_t initial_sp, uint32_t reset_handler,
                     uint32_t code_start, uint32_t code_length);

#endif /* BOOT_VECTORS_H */
