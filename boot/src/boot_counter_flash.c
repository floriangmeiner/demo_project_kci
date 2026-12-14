/*
 * boot_counter_flash.c: the version counter in sector 3 of internal flash.
 * See boot_counter.h.
 *
 * Programs and erases with the flash controller's registers directly, as
 * in RM0385's "Embedded Flash memory" chapter, because the stages use no
 * HAL. The stages run with the data cache off, so reads see the flash.
 * The CPU stalls while the controller is busy, since the code runs from
 * the same flash bank.
 */
#include <stdbool.h>

#include "boot_counter.h"
#include "stm32f7xx.h"

#define RECORDS      ((const uint32_t *)COUNTER_START)
#define RECORD_COUNT (COUNTER_SIZE / 4u)

/* Written in this order to FLASH_KEYR to unlock FLASH_CR */
#define FLASH_UNLOCK_KEY1 0x45670123u
#define FLASH_UNLOCK_KEY2 0xCDEF89ABu

#define FLASH_ERRORS (FLASH_SR_OPERR | FLASH_SR_WRPERR | FLASH_SR_PGAERR | \
                      FLASH_SR_PGPERR | FLASH_SR_ERSERR)

static void wait_idle(void)
{
  while ((FLASH->SR & FLASH_SR_BSY) != 0u) {
  }
}

static bool unlock(void)
{
  if ((FLASH->CR & FLASH_CR_LOCK) != 0u) {
    FLASH->KEYR = FLASH_UNLOCK_KEY1;
    FLASH->KEYR = FLASH_UNLOCK_KEY2;
  }
  return (FLASH->CR & FLASH_CR_LOCK) == 0u;
}

/* Clears old flags, so finish() sees only this operation's */
static void start(void)
{
  wait_idle();
  FLASH->SR = FLASH_ERRORS | FLASH_SR_EOP;
}

/* Waits for the operation and reports whether it raised an error flag */
static bool finish(void)
{
  __DSB();
  wait_idle();
  uint32_t sr = FLASH->SR;
  FLASH->SR = sr & (FLASH_ERRORS | FLASH_SR_EOP);
  return (sr & FLASH_ERRORS) == 0u;
}

static bool erase_sector(void)
{
  start();
  FLASH->CR = (FLASH->CR & ~(FLASH_CR_SNB | FLASH_CR_PSIZE | FLASH_CR_PG)) |
              FLASH_CR_PSIZE_1 | FLASH_CR_SER |
              ((uint32_t)COUNTER_SECTOR << FLASH_CR_SNB_Pos);
  FLASH->CR |= FLASH_CR_STRT;
  bool ok = finish();
  FLASH->CR &= ~(FLASH_CR_SER | FLASH_CR_SNB);
  return ok;
}

/* Programs one erased word, 32 bits at a time (PSIZE_1), as allowed at
 * the board's 3.3 V */
static bool program_word(uint32_t address, uint32_t value)
{
  start();
  FLASH->CR = (FLASH->CR & ~(FLASH_CR_PSIZE | FLASH_CR_SER | FLASH_CR_SNB)) |
              FLASH_CR_PSIZE_1 | FLASH_CR_PG;
  *(volatile uint32_t *)address = value;
  bool ok = finish();
  FLASH->CR &= ~FLASH_CR_PG;
  return ok && *(const volatile uint32_t *)address == value;
}

uint32_t boot_counter_read(void)
{
  return boot_counter_value(RECORDS, RECORD_COUNT);
}

boot_counter_result_t boot_counter_raise(uint32_t version)
{
  if (version <= boot_counter_read()) {
    return BOOT_COUNTER_NOT_RAISED;
  }

  uint32_t slot = boot_counter_next_free(RECORDS, RECORD_COUNT);
  if (!unlock()) {
    return BOOT_COUNTER_FLASH_ERROR;
  }
  bool ok = true;
  if (slot == RECORD_COUNT) {
    /* Full. Until the write below, the counter reads 0: a reset in
     * between loses it. A known weakness; see boot_counter.h. */
    ok = erase_sector();
    slot = 0;
  }
  if (ok) {
    ok = program_word(COUNTER_START + 4u * slot, ~version);
  }
  FLASH->CR |= FLASH_CR_LOCK;

  if (!ok || boot_counter_read() != version) {
    return BOOT_COUNTER_FLASH_ERROR;
  }
  return BOOT_COUNTER_RAISED;
}
