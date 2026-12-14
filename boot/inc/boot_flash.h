/*
 * boot_flash.h: erasing and programming the STM32F746's internal flash,
 * for the version counter (sector 3) and installing the application
 * (sectors 5 to 7).
 *
 * The sector layout is plain C, for the host unit tests; the rest drives
 * the flash controller's registers directly, as in RM0385's "Embedded
 * Flash memory" chapter, because the stages use no HAL. The stages run
 * with the data cache off, so reads see the flash. The CPU stalls while
 * the controller is busy, since the code runs from the same flash bank.
 */
#ifndef BOOT_FLASH_H
#define BOOT_FLASH_H

#include <stdbool.h>
#include <stdint.h>

#define BOOT_FLASH_BASE    0x08000000u
#define BOOT_FLASH_SIZE    0x00100000u  /* 1 MB, one bank */
#define BOOT_FLASH_SECTORS 8u

/* --- The sector layout: 4 of 32 KB, 1 of 128 KB, 3 of 256 KB --- */

uint32_t boot_flash_sector_start(uint32_t sector);

/* The sector holding address, or BOOT_FLASH_SECTORS if it's outside the
 * flash */
uint32_t boot_flash_sector_of(uint32_t address);

/* The first and last sectors that bytes [start, start + length) touch.
 * False if the range is empty or runs outside the flash. */
bool boot_flash_sectors_for(uint32_t start, uint32_t length, uint32_t *first,
                            uint32_t *last);

/* --- On the board (boot_flash_hw.c) --- */

/* Unlocks the flash controller; false if it stays locked */
bool boot_flash_unlock(void);

void boot_flash_lock(void);

/* Erases a whole sector, 32 bits at a time. Up to about 2 s for a 256 KB
 * sector. */
bool boot_flash_erase_sector(uint32_t sector);

/* Programs one erased word, 32 bits at a time, as allowed at the board's
 * 3.3 V, and reads it back */
bool boot_flash_program_word(uint32_t address, uint32_t value);

#endif /* BOOT_FLASH_H */
