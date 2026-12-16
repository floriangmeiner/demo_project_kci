/*
 * fault_log_hw.c: the fault record in backup SRAM, and the reset flags in
 * RCC_CSR. See fault_log.h.
 *
 * Backup SRAM is in the backup domain, which is write-protected after
 * reset: writes need the DBP bit (disable backup domain write protection)
 * in PWR_CR1. It's set only while this file writes the record, so nothing
 * else changes the backup domain by accident.
 */
#include "fault_log.h"

#include "main.h"   /* CMSIS: RCC, PWR, SCB, BKPSRAM_BASE */
#include "log.h"
#include "watchdog.h"

_Static_assert(RESET_FLAG_BOR == RCC_CSR_BORRSTF, "BORRSTF");
_Static_assert(RESET_FLAG_PIN == RCC_CSR_PINRSTF, "PINRSTF");
_Static_assert(RESET_FLAG_POR == RCC_CSR_PORRSTF, "PORRSTF");
_Static_assert(RESET_FLAG_SFT == RCC_CSR_SFTRSTF, "SFTRSTF");
_Static_assert(RESET_FLAG_IWDG == RCC_CSR_IWDGRSTF, "IWDGRSTF");
_Static_assert(RESET_FLAG_WWDG == RCC_CSR_WWDGRSTF, "WWDGRSTF");
_Static_assert(RESET_FLAG_LPWR == RCC_CSR_LPWRRSTF, "LPWRRSTF");
_Static_assert(sizeof(fault_log_t) <= 4096u, "fits in backup SRAM");

fault_log_t *const fault_log = (fault_log_t *)BKPSRAM_BASE;

uint32_t reset_flags;
reset_reason_t reset_reason = RESET_REASON_UNKNOWN;

/* Register writes only, so it's safe in a fault handler and before the HAL
 * has started */
static void backup_sram_on(void)
{
  RCC->APB1ENR |= RCC_APB1ENR_PWREN;
  RCC->AHB1ENR |= RCC_AHB1ENR_BKPSRAMEN;
  (void)RCC->AHB1ENR;   /* the clock is on before the first access */
}

static void backup_write(bool allow)
{
  if (allow) {
    PWR->CR1 |= PWR_CR1_DBP;
  } else {
    PWR->CR1 &= ~PWR_CR1_DBP;
  }
  (void)PWR->CR1;
  __DSB();
}

void fault_log_init(void)
{
  reset_flags = RCC->CSR;
  reset_reason = reset_reason_from_flags(reset_flags);
  RCC->CSR |= RCC_CSR_RMVF;   /* so the next reset sets only its own */

  backup_sram_on();
  if (!fault_log_valid(fault_log)) {
    backup_write(true);
    fault_log_clear(fault_log);
    backup_write(false);
  }
}

void fault_log_record(uint32_t source)
{
  fault_regs_t regs = {
    .cfsr  = SCB->CFSR,
    .hfsr  = SCB->HFSR,
    .mmfar = SCB->MMFAR,
    .bfar  = SCB->BFAR,
  };
  backup_sram_on();
  backup_write(true);
  fault_log_save(fault_log, source, &regs);
  backup_write(false);
}

void fault_log_record_watchdog(uint32_t late)
{
  backup_sram_on();
  backup_write(true);
  fault_log_save_watchdog(fault_log, late);
  backup_write(false);
}

void fault_log_report(void)
{
  LOG("Reset: %s, RCC_CSR 0x%08x", reset_reason_name(reset_reason),
      (unsigned)reset_flags);
  if (!fault_log_unreported(fault_log)) {
    return;
  }
  if (fault_log->source == FAULT_SOURCE_WATCHDOG) {
    LOG_WARN("Watchdog stop before the reset, fault %u",
             (unsigned)fault_log->faults);
    for (unsigned i = 0u; i < WATCHDOG_COUNT; i++) {
      if ((fault_log->late & (1u << i)) != 0u) {
        LOG_WARN("Watchdog: %s was late", watchdog_name((watchdog_id_t)i));
      }
    }
  } else {
    LOG_WARN("Fault before the reset: %s, CFSR 0x%08x HFSR 0x%08x "
             "MMFAR 0x%08x BFAR 0x%08x, fault %u",
             fault_source_name(fault_log->source),
             (unsigned)fault_log->cfsr, (unsigned)fault_log->hfsr,
             (unsigned)fault_log->mmfar, (unsigned)fault_log->bfar,
             (unsigned)fault_log->faults);
  }
  backup_write(true);
  fault_log_mark_reported(fault_log);
  backup_write(false);
}
