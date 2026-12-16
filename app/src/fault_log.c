/*
 * fault_log.c: the fault record and the reset flags, in plain C. See
 * fault_log.h. fault_log_hw.c reads and writes them on the board.
 */
#include "fault_log.h"

#include <stddef.h>

#include "boot_meta.h"   /* boot_crc32() */

static uint32_t compute_check(const fault_log_t *log)
{
  return boot_crc32((const uint8_t *)log, offsetof(fault_log_t, check));
}

bool fault_log_valid(const fault_log_t *log)
{
  return log->magic == FAULT_LOG_MAGIC && log->check == compute_check(log);
}

void fault_log_clear(fault_log_t *log)
{
  log->magic = FAULT_LOG_MAGIC;
  log->faults = 0u;
  log->reported = 0u;
  log->source = 0u;
  log->cfsr = 0u;
  log->hfsr = 0u;
  log->mmfar = 0u;
  log->bfar = 0u;
  log->late = 0u;
  log->check = compute_check(log);
}

void fault_log_save(fault_log_t *log, uint32_t source,
                    const fault_regs_t *regs)
{
  if (!fault_log_valid(log)) {
    fault_log_clear(log);
  }
  log->faults++;
  log->reported = 0u;
  log->source = source;
  log->cfsr = regs->cfsr;
  log->hfsr = regs->hfsr;
  log->mmfar = regs->mmfar;
  log->bfar = regs->bfar;
  log->late = 0u;
  log->check = compute_check(log);
}

void fault_log_save_watchdog(fault_log_t *log, uint32_t late)
{
  const fault_regs_t none = { 0u, 0u, 0u, 0u };
  fault_log_save(log, FAULT_SOURCE_WATCHDOG, &none);
  log->late = late;
  log->check = compute_check(log);
}

bool fault_log_unreported(const fault_log_t *log)
{
  return fault_log_valid(log) && log->faults != 0u && log->reported == 0u;
}

void fault_log_mark_reported(fault_log_t *log)
{
  if (fault_log_valid(log)) {
    log->reported = 1u;
    log->check = compute_check(log);
  }
}

reset_reason_t reset_reason_from_flags(uint32_t csr)
{
  if ((csr & RESET_FLAG_IWDG) != 0u) {
    return RESET_REASON_IWDG;
  }
  if ((csr & RESET_FLAG_WWDG) != 0u) {
    return RESET_REASON_WWDG;
  }
  if ((csr & RESET_FLAG_LPWR) != 0u) {
    return RESET_REASON_LOW_POWER;
  }
  if ((csr & RESET_FLAG_SFT) != 0u) {
    return RESET_REASON_SOFTWARE;
  }
  if ((csr & RESET_FLAG_POR) != 0u) {
    return RESET_REASON_POWER_ON;
  }
  if ((csr & RESET_FLAG_BOR) != 0u) {
    return RESET_REASON_BROWN_OUT;
  }
  if ((csr & RESET_FLAG_PIN) != 0u) {
    return RESET_REASON_PIN;
  }
  return RESET_REASON_UNKNOWN;
}

const char *reset_reason_name(reset_reason_t reason)
{
  switch (reason) {
  case RESET_REASON_IWDG:
    return "independent watchdog";
  case RESET_REASON_WWDG:
    return "window watchdog";
  case RESET_REASON_LOW_POWER:
    return "low-power";
  case RESET_REASON_SOFTWARE:
    return "software";
  case RESET_REASON_POWER_ON:
    return "power-on";
  case RESET_REASON_BROWN_OUT:
    return "brown-out";
  case RESET_REASON_PIN:
    return "reset pin";
  case RESET_REASON_UNKNOWN:
    break;
  }
  return "unknown";
}

const char *fault_source_name(uint32_t source)
{
  switch (source) {
  case FAULT_SOURCE_HARDFAULT:
    return "HardFault";
  case FAULT_SOURCE_MEMMANAGE:
    return "MemManage";
  case FAULT_SOURCE_WATCHDOG:
    return "watchdog";
  default:
    return "unknown";
  }
}
