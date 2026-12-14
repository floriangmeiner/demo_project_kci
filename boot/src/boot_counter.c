/*
 * boot_counter.c: reading the version counter's records. See
 * boot_counter.h. No hardware access; boot_counter_flash.c reads and
 * writes the records on the board.
 */
#include "boot_counter.h"

uint32_t boot_counter_value(const uint32_t *records, uint32_t count)
{
  uint32_t value = 0;
  for (uint32_t i = 0; i < count; i++) {
    uint32_t version = ~records[i];  /* erased reads as 0 */
    if (version > value) {
      value = version;
    }
  }
  return value;
}

uint32_t boot_counter_next_free(const uint32_t *records, uint32_t count)
{
  uint32_t i = count;
  while (i > 0 && records[i - 1u] == BOOT_COUNTER_ERASED) {
    i--;
  }
  return i;
}
