/*
 * boot_qspi.c: the N25Q128A QSPI flash driver. See boot_qspi.h.
 *
 * Register use is from RM0385's QUADSPI chapter; the commands and times
 * are from Micron's N25Q128A datasheet, summarised in
 * documentation/peripheral_QSPI.md.
 */
#include "boot_qspi.h"

#include "stm32f7xx.h"

/* N25Q128A commands */
#define CMD_READ               0x03u
#define CMD_PAGE_PROGRAM       0x02u
#define CMD_READ_STATUS        0x05u
#define CMD_WRITE_ENABLE       0x06u
#define CMD_CLEAR_FLAG_STATUS  0x50u
#define CMD_QUAD_OUTPUT_READ   0x6Bu
#define CMD_READ_FLAG_STATUS   0x70u
#define CMD_READ_ID            0x9Fu
#define CMD_SUBSECTOR_ERASE    0x20u
#define CMD_SECTOR_ERASE       0xD8u

#define QUAD_READ_DUMMY_CYCLES 8u

#define STATUS_WRITE_IN_PROGRESS 0x01u
#define FLAG_ERASE_ERROR         0x20u
#define FLAG_PROGRAM_ERROR       0x10u
#define FLAG_PROTECTION_ERROR    0x02u

/* Timeouts, from the datasheet's maximums with some margin */
#define TIMEOUT_COMMAND_MS   10u
#define TIMEOUT_PAGE_MS      10u    /* page program: 5 ms maximum */
#define TIMEOUT_SECTOR_MS    4000u  /* 64 KB erase: 3 s maximum */
#define TIMEOUT_SUBSECTOR_MS 1000u  /* 4 KB erase: 0.8 s maximum */

/* CCR fields */
#define FMODE_WRITE  (0u << QUADSPI_CCR_FMODE_Pos)
#define FMODE_READ   (1u << QUADSPI_CCR_FMODE_Pos)
#define FMODE_MAPPED (3u << QUADSPI_CCR_FMODE_Pos)
#define LINES_ONE    1u
#define LINES_FOUR   3u
#define ADDRESS_24   (2u << QUADSPI_CCR_ADSIZE_Pos)

/* As MX_QUADSPI_Init: flash size code 23 (16 MB), chip select high for 6
 * cycles (field value 5), FIFO threshold 1 (field value 0), clock mode 0,
 * no sample shifting */
#define DCR_VALUE \
  ((23u << QUADSPI_DCR_FSIZE_Pos) | (5u << QUADSPI_DCR_CSHT_Pos))

/* --- Timeouts on the DWT cycle counter ----------------------------------- */

static uint32_t timer_start(void)
{
  CoreDebug->DEMCR |= CoreDebug_DEMCR_TRCENA_Msk;
  DWT->LAR = 0xC5ACCE55u;  /* unlocks the DWT */
  DWT->CTRL |= DWT_CTRL_CYCCNTENA_Msk;
  return DWT->CYCCNT;
}

static bool timed_out(uint32_t start, uint32_t ms)
{
  return DWT->CYCCNT - start > ms * (SystemCoreClock / 1000u);
}

/* --- The peripheral ------------------------------------------------------ */

static void pin_af(GPIO_TypeDef *port, uint32_t pin, uint32_t af)
{
  uint32_t shift2 = pin * 2u;
  uint32_t shift4 = (pin & 7u) * 4u;
  port->AFR[pin >> 3] = (port->AFR[pin >> 3] & ~(0xFu << shift4)) |
                        (af << shift4);
  port->OSPEEDR |= 3u << shift2;           /* very high speed */
  port->PUPDR &= ~(3u << shift2);          /* no pull */
  port->OTYPER &= ~(1u << pin);            /* push-pull */
  port->MODER = (port->MODER & ~(3u << shift2)) | (2u << shift2);  /* AF */
}

void qspi_init(uint32_t prescaler)
{
  RCC->AHB1ENR |= RCC_AHB1ENR_GPIOBEN | RCC_AHB1ENR_GPIODEN |
                  RCC_AHB1ENR_GPIOEEN;
  RCC->AHB3ENR |= RCC_AHB3ENR_QSPIEN;
  (void)RCC->AHB3ENR;  /* the clocks are on before the first access */

  pin_af(GPIOB, 2u, 9u);    /* CLK */
  pin_af(GPIOB, 6u, 10u);   /* NCS */
  pin_af(GPIOD, 11u, 9u);   /* IO0 */
  pin_af(GPIOD, 12u, 9u);   /* IO1 */
  pin_af(GPIOE, 2u, 9u);    /* IO2 */
  pin_af(GPIOD, 13u, 9u);   /* IO3 */

  QUADSPI->CR = 0u;
  QUADSPI->DCR = DCR_VALUE;
  QUADSPI->CR = (prescaler << QUADSPI_CR_PRESCALER_Pos) | QUADSPI_CR_EN;
}

/* Leaves memory-mapped mode, or stops anything still running */
static qspi_result_t idle(void)
{
  uint32_t start = timer_start();
  if ((QUADSPI->SR & QUADSPI_SR_BUSY) != 0u) {
    QUADSPI->CR |= QUADSPI_CR_ABORT;
    while ((QUADSPI->CR & QUADSPI_CR_ABORT) != 0u) {
      if (timed_out(start, TIMEOUT_COMMAND_MS)) {
        return QSPI_TIMEOUT;
      }
    }
  }
  while ((QUADSPI->SR & QUADSPI_SR_BUSY) != 0u) {
    if (timed_out(start, TIMEOUT_COMMAND_MS)) {
      return QSPI_TIMEOUT;
    }
  }
  return QSPI_OK;
}

void qspi_deinit(void)
{
  (void)idle();
  QUADSPI->CR = 0u;
  RCC->AHB3RSTR |= RCC_AHB3RSTR_QSPIRST;
  RCC->AHB3RSTR &= ~RCC_AHB3RSTR_QSPIRST;
  RCC->AHB3ENR &= ~RCC_AHB3ENR_QSPIEN;
}

/*
 * Runs one indirect command: the instruction on one line, then optionally
 * a 24-bit address on one line, then length data bytes on one line, read
 * into or written from data. The peripheral starts once the last of CCR
 * and AR it needs is written.
 */
static qspi_result_t command(uint32_t instruction, uint32_t fmode,
                             bool has_address, uint32_t address,
                             uint8_t *data, uint32_t length)
{
  qspi_result_t r = idle();
  if (r != QSPI_OK) {
    return r;
  }
  QUADSPI->FCR = QUADSPI_FCR_CTEF | QUADSPI_FCR_CTCF;

  uint32_t ccr = fmode | (LINES_ONE << QUADSPI_CCR_IMODE_Pos) | instruction;
  if (has_address) {
    ccr |= (LINES_ONE << QUADSPI_CCR_ADMODE_Pos) | ADDRESS_24;
  }
  if (length > 0u) {
    QUADSPI->DLR = length - 1u;
    ccr |= LINES_ONE << QUADSPI_CCR_DMODE_Pos;
  }
  QUADSPI->CCR = ccr;
  if (has_address) {
    QUADSPI->AR = address;
  }

  /* Byte by byte through the FIFO: an 8-bit access moves one byte. The
   * timeout restarts with each byte, so long reads don't run out of time. */
  volatile uint8_t *dr = (volatile uint8_t *)&QUADSPI->DR;
  uint32_t ready = (fmode == FMODE_READ) ? QUADSPI_SR_FLEVEL : QUADSPI_SR_FTF;
  uint32_t start = timer_start();
  for (uint32_t i = 0; i < length; i++) {
    while ((QUADSPI->SR & ready) == 0u) {
      if ((QUADSPI->SR & QUADSPI_SR_TEF) != 0u) {
        QUADSPI->FCR = QUADSPI_FCR_CTEF;
        return QSPI_TRANSFER_ERROR;
      }
      if (timed_out(start, TIMEOUT_COMMAND_MS)) {
        return QSPI_TIMEOUT;
      }
    }
    if (fmode == FMODE_READ) {
      data[i] = *dr;
    } else {
      *dr = data[i];
    }
    start = DWT->CYCCNT;
  }

  while ((QUADSPI->SR & (QUADSPI_SR_TCF | QUADSPI_SR_TEF)) == 0u) {
    if (timed_out(start, TIMEOUT_COMMAND_MS)) {
      return QSPI_TIMEOUT;
    }
  }
  uint32_t sr = QUADSPI->SR;
  QUADSPI->FCR = QUADSPI_FCR_CTEF | QUADSPI_FCR_CTCF;
  return (sr & QUADSPI_SR_TEF) != 0u ? QSPI_TRANSFER_ERROR : QSPI_OK;
}

static qspi_result_t simple(uint32_t instruction)
{
  return command(instruction, FMODE_WRITE, false, 0u, NULL, 0u);
}

/* Waits for the flash to finish an erase or program, then checks that it
 * succeeded */
static qspi_result_t wait_ready(uint32_t timeout_ms)
{
  uint32_t start = timer_start();
  uint8_t status;
  do {
    qspi_result_t r = command(CMD_READ_STATUS, FMODE_READ, false, 0u,
                              &status, 1u);
    if (r != QSPI_OK) {
      return r;
    }
    if (timed_out(start, timeout_ms)) {
      return QSPI_TIMEOUT;
    }
  } while ((status & STATUS_WRITE_IN_PROGRESS) != 0u);

  uint8_t flags;
  qspi_result_t r = command(CMD_READ_FLAG_STATUS, FMODE_READ, false, 0u,
                            &flags, 1u);
  if (r != QSPI_OK) {
    return r;
  }
  if ((flags & (FLAG_ERASE_ERROR | FLAG_PROGRAM_ERROR |
                FLAG_PROTECTION_ERROR)) != 0u) {
    (void)simple(CMD_CLEAR_FLAG_STATUS);
    return QSPI_FLASH_ERROR;
  }
  return QSPI_OK;
}

/* --- The flash ----------------------------------------------------------- */

static bool in_flash(uint32_t address, uint32_t length)
{
  return address < QSPI_FLASH_SIZE && length <= QSPI_FLASH_SIZE - address;
}

qspi_result_t qspi_read_id(uint8_t id[3])
{
  return command(CMD_READ_ID, FMODE_READ, false, 0u, id, 3u);
}

static qspi_result_t erase(uint32_t instruction, uint32_t address,
                           uint32_t size, uint32_t timeout_ms)
{
  if (!in_flash(address, size) || address % size != 0u) {
    return QSPI_BAD_ARGUMENT;
  }
  qspi_result_t r = simple(CMD_WRITE_ENABLE);
  if (r == QSPI_OK) {
    r = command(instruction, FMODE_WRITE, true, address, NULL, 0u);
  }
  if (r == QSPI_OK) {
    r = wait_ready(timeout_ms);
  }
  return r;
}

qspi_result_t qspi_erase_sector(uint32_t address)
{
  return erase(CMD_SECTOR_ERASE, address, QSPI_SECTOR_SIZE,
               TIMEOUT_SECTOR_MS);
}

qspi_result_t qspi_erase_subsector(uint32_t address)
{
  return erase(CMD_SUBSECTOR_ERASE, address, QSPI_SUBSECTOR_SIZE,
               TIMEOUT_SUBSECTOR_MS);
}

qspi_result_t qspi_program(uint32_t address, const uint8_t *data,
                           uint32_t length)
{
  if (!in_flash(address, length)) {
    return QSPI_BAD_ARGUMENT;
  }
  while (length > 0u) {
    /* Up to the end of this page: the flash wraps a longer write back to
     * the page's start, overwriting it with no error */
    uint32_t chunk = QSPI_PAGE_SIZE - address % QSPI_PAGE_SIZE;
    if (chunk > length) {
      chunk = length;
    }
    qspi_result_t r = simple(CMD_WRITE_ENABLE);
    if (r == QSPI_OK) {
      r = command(CMD_PAGE_PROGRAM, FMODE_WRITE, true, address,
                  (uint8_t *)data, chunk);
    }
    if (r == QSPI_OK) {
      r = wait_ready(TIMEOUT_PAGE_MS);
    }
    if (r != QSPI_OK) {
      return r;
    }
    address += chunk;
    data += chunk;
    length -= chunk;
  }
  return QSPI_OK;
}

qspi_result_t qspi_read(uint32_t address, uint8_t *data, uint32_t length)
{
  if (!in_flash(address, length)) {
    return QSPI_BAD_ARGUMENT;
  }
  if (length == 0u) {
    return QSPI_OK;
  }
  return command(CMD_READ, FMODE_READ, true, address, data, length);
}

qspi_result_t qspi_memory_mapped(void)
{
  qspi_result_t r = idle();
  if (r != QSPI_OK) {
    return r;
  }
  QUADSPI->CCR = FMODE_MAPPED | (LINES_FOUR << QUADSPI_CCR_DMODE_Pos) |
                 (QUAD_READ_DUMMY_CYCLES << QUADSPI_CCR_DCYC_Pos) |
                 ADDRESS_24 | (LINES_ONE << QUADSPI_CCR_ADMODE_Pos) |
                 (LINES_ONE << QUADSPI_CCR_IMODE_Pos) | CMD_QUAD_OUTPUT_READ;
  return QSPI_OK;
}
