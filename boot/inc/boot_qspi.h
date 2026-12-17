/*
 * boot_qspi.h: a small driver for the board's QSPI flash, the Micron
 * N25Q128A (16 MB), written straight to the QUADSPI registers.
 *
 * For boot stage 2, which has no HAL, and later the application, so both
 * use the same code. It does only what the A/B slots need: read the ID,
 * erase 64 KB sectors or 4 KB subsectors, program, read, and switch to
 * memory-mapped reads at 0x90000000.
 * Commands are on one data line, except memory-mapped reads, which use
 * quad output fast read (6Bh). The flash's configuration registers are
 * never written, because some of them survive a reset.
 *
 * Every call busy-waits, with timeouts counted on the DWT cycle counter
 * from SystemCoreClock, so it works with or without FreeRTOS. Addresses
 * are offsets in the flash, 0 to QSPI_FLASH_SIZE - 1.
 *
 * See documentation/peripheral_QSPI.md for the chip's commands and times.
 */
#ifndef BOOT_QSPI_H
#define BOOT_QSPI_H

#include <stdbool.h>
#include <stdint.h>

#define QSPI_FLASH_SIZE     (16u * 1024u * 1024u)
#define QSPI_SECTOR_SIZE    65536u
#define QSPI_SUBSECTOR_SIZE 4096u
#define QSPI_PAGE_SIZE      256u
#define QSPI_MAPPED_BASE    0x90000000u

/* READ ID's first three bytes for the N25Q128A: Micron, type, 128 Mbit */
#define QSPI_ID_MANUFACTURER 0x20u
#define QSPI_ID_TYPE         0xBAu
#define QSPI_ID_CAPACITY     0x18u

typedef enum {
  QSPI_OK = 0,
  QSPI_BAD_ARGUMENT,  /* past the flash, or a sector address not aligned */
  QSPI_TIMEOUT,       /* the peripheral or the flash didn't finish in time */
  QSPI_TRANSFER_ERROR,  /* the peripheral's transfer error flag */
  QSPI_FLASH_ERROR,   /* the flash's flag status register reported a failed
                         erase or program, or a protected sector */
} qspi_result_t;

/*
 * Turns on the clocks, sets up the six pins as in CubeMX's
 * HAL_QSPI_MspInit, and sets up the peripheral as in MX_QUADSPI_Init,
 * except for the prescaler: QSPI clock = HCLK / (prescaler + 1). Boot stage 2
 * runs at 16 MHz and uses 1, for 8 MHz. The application doesn't need it,
 * because CubeMX's code already did the same.
 */
void qspi_init(uint32_t prescaler);

/* Leaves memory-mapped mode, turns the peripheral off, resets it and stops
 * its clock, so the next program finds it as after reset */
void qspi_deinit(void);

qspi_result_t qspi_read_id(uint8_t id[3]);

/* Erases the 64 KB sector at address, which must be a multiple of
 * QSPI_SECTOR_SIZE. Takes up to 3 s. */
qspi_result_t qspi_erase_sector(uint32_t address);

/* Erases the 4 KB subsector at address, which must be a multiple of
 * QSPI_SUBSECTOR_SIZE. Takes up to 0.8 s, so a caller watched by the
 * watchdog can check in between subsectors. */
qspi_result_t qspi_erase_subsector(uint32_t address);

/* Programs length bytes into erased flash, split at page boundaries */
qspi_result_t qspi_program(uint32_t address, const uint8_t *data,
                           uint32_t length);

/* Reads length bytes with the plain READ command (03h) */
qspi_result_t qspi_read(uint32_t address, uint8_t *data, uint32_t length);

/*
 * Switches to memory-mapped mode: the flash then reads like memory at
 * QSPI_MAPPED_BASE + address. Any other call above leaves it again first.
 */
qspi_result_t qspi_memory_mapped(void);

#endif /* BOOT_QSPI_H */
