/*
 * boot_vectors.c: check a program's vector table before jumping to it.
 * See boot_vectors.h.
 */
#include "boot_vectors.h"

bool boot_vectors_ok(uint32_t initial_sp, uint32_t reset_handler,
                     uint32_t code_start, uint32_t code_length)
{
  if ((initial_sp & 3u) != 0u || initial_sp <= BOOT_RAM_START ||
      initial_sp > BOOT_RAM_END) {
    return false;
  }

  /* Cortex-M runs Thumb code only: a handler address without bit 0 set
   * would fault on the jump. */
  if ((reset_handler & 1u) == 0u) {
    return false;
  }

  /* Compared as an offset into the program, so code_start + code_length
   * can't wrap. The first 8 bytes are the two words being checked. */
  uint32_t address = reset_handler & ~1u;
  if (address < code_start) {
    return false;
  }
  uint32_t offset = address - code_start;
  return offset >= 8u && offset < code_length;
}
