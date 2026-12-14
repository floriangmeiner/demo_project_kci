/*
 * boot_flash.c: the internal flash's sector layout. See boot_flash.h.
 */
#include "boot_flash.h"

static const uint32_t SECTOR_START[BOOT_FLASH_SECTORS + 1u] = {
  0x08000000u, 0x08008000u, 0x08010000u, 0x08018000u,  /* 32 KB each */
  0x08020000u,                                        /* 128 KB */
  0x08040000u, 0x08080000u, 0x080C0000u,              /* 256 KB each */
  0x08100000u,                                        /* the end */
};

uint32_t boot_flash_sector_start(uint32_t sector)
{
  return sector <= BOOT_FLASH_SECTORS ? SECTOR_START[sector]
                                      : SECTOR_START[BOOT_FLASH_SECTORS];
}

uint32_t boot_flash_sector_of(uint32_t address)
{
  for (uint32_t s = 0; s < BOOT_FLASH_SECTORS; s++) {
    if (address >= SECTOR_START[s] && address < SECTOR_START[s + 1u]) {
      return s;
    }
  }
  return BOOT_FLASH_SECTORS;
}

bool boot_flash_sectors_for(uint32_t start, uint32_t length, uint32_t *first,
                            uint32_t *last)
{
  uint32_t end = BOOT_FLASH_BASE + BOOT_FLASH_SIZE;
  /* Subtracting, so a huge length can't wrap */
  if (length == 0u || start < BOOT_FLASH_BASE || start >= end ||
      length > end - start) {
    return false;
  }
  *first = boot_flash_sector_of(start);
  *last = boot_flash_sector_of(start + length - 1u);
  return true;
}
