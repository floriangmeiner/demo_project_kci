/*
 * boot_flash_hw.c: erasing and programming internal flash through the
 * flash controller's registers. See boot_flash.h.
 */
#include "boot_flash.h"

#include "stm32f7xx.h"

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

bool boot_flash_unlock(void)
{
  if ((FLASH->CR & FLASH_CR_LOCK) != 0u) {
    FLASH->KEYR = FLASH_UNLOCK_KEY1;
    FLASH->KEYR = FLASH_UNLOCK_KEY2;
  }
  return (FLASH->CR & FLASH_CR_LOCK) == 0u;
}

void boot_flash_lock(void)
{
  FLASH->CR |= FLASH_CR_LOCK;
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

bool boot_flash_erase_sector(uint32_t sector)
{
  if (sector >= BOOT_FLASH_SECTORS) {
    return false;
  }
  start();
  FLASH->CR = (FLASH->CR & ~(FLASH_CR_SNB | FLASH_CR_PSIZE | FLASH_CR_PG)) |
              FLASH_CR_PSIZE_1 | FLASH_CR_SER |
              (sector << FLASH_CR_SNB_Pos);
  FLASH->CR |= FLASH_CR_STRT;
  bool ok = finish();
  FLASH->CR &= ~(FLASH_CR_SER | FLASH_CR_SNB);
  return ok;
}

bool boot_flash_program_word(uint32_t address, uint32_t value)
{
  start();
  FLASH->CR = (FLASH->CR & ~(FLASH_CR_PSIZE | FLASH_CR_SER | FLASH_CR_SNB)) |
              FLASH_CR_PSIZE_1 | FLASH_CR_PG;
  *(volatile uint32_t *)address = value;
  bool ok = finish();
  FLASH->CR &= ~FLASH_CR_PG;
  return ok && *(const volatile uint32_t *)address == value;
}
