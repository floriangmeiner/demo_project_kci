/*
 * fault_log.h: the last fault and the reset reason, kept across resets.
 *
 * The fault handlers in stm32f7xx_it.c save the fault status registers into
 * a record in the 4 KB backup SRAM at 0x40024000 (BKPSRAM_BASE). A reset
 * doesn't clear backup SRAM, and neither boot stage uses it, so after the
 * board resets the application can still read and log what went wrong. On
 * this board backup SRAM has no battery behind it, so a power cycle loses
 * the record; that's fine for a fault log, not for anything that must last.
 *
 * At start-up the application also reads the reset flags in RCC_CSR, which
 * say why the chip reset, then clears them, so the next reset starts clean.
 *
 * The record and the reset flags are decoded in plain C, for the host unit
 * tests; fault_log_hw.c touches the hardware. See
 * documentation/core_cortexM7.md#fault-log-and-reset-reason.
 */
#ifndef FAULT_LOG_H
#define FAULT_LOG_H

#include <stdbool.h>
#include <stdint.h>

/* "KFLT" read as a little-endian word */
#define FAULT_LOG_MAGIC 0x544C464Bu

/* Which handler saved the record. Kept equal to stm32f7xx_it.c's
 * FAULT_SOURCE_* values. */
#define FAULT_SOURCE_HARDFAULT 1u
#define FAULT_SOURCE_MEMMANAGE 2u
/* Not a CPU fault: the watchdog supervisor saw a thread miss its deadline,
 * and stopped refreshing the watchdog. See watchdog.h. */
#define FAULT_SOURCE_WATCHDOG  3u

/* The record in backup SRAM. Word-sized fields, so the debugger can read it
 * with mem32. check is a CRC-32 over every field before it, so a record
 * that was never written, or was only half written, reads as not valid. */
typedef struct {
  uint32_t magic;     /* FAULT_LOG_MAGIC */
  uint32_t faults;    /* faults saved since the record was set up */
  uint32_t reported;  /* 1 once the application has logged the last one */
  uint32_t source;    /* FAULT_SOURCE_*; 0 before the first fault */
  uint32_t cfsr;      /* Configurable Fault Status Register */
  uint32_t hfsr;      /* HardFault Status Register */
  uint32_t mmfar;     /* MemManage Fault Address, if CFSR MMARVALID */
  uint32_t bfar;      /* BusFault Address, if CFSR BFARVALID */
  uint32_t late;      /* watchdog only: the late threads, 1 << watchdog_id_t */
  uint32_t check;
} fault_log_t;

/* The fault status registers, as the handler reads them */
typedef struct {
  uint32_t cfsr;
  uint32_t hfsr;
  uint32_t mmfar;
  uint32_t bfar;
} fault_regs_t;

/* Why the chip last reset, from the RCC_CSR reset flags. One reset can set
 * several flags: a watchdog or software reset also pulls the reset pin, and
 * a power-on sets the brown-out flag too. The most specific one wins, in
 * this order. */
typedef enum {
  RESET_REASON_UNKNOWN = 0,   /* no flag set: the flags were cleared */
  RESET_REASON_IWDG,          /* independent watchdog */
  RESET_REASON_WWDG,          /* window watchdog */
  RESET_REASON_LOW_POWER,     /* entering Stop or Standby when not allowed */
  RESET_REASON_SOFTWARE,      /* SYSRESETREQ: NVIC_SystemReset(), J-Link */
  RESET_REASON_POWER_ON,
  RESET_REASON_BROWN_OUT,
  RESET_REASON_PIN,           /* the NRST pin: the reset button */
} reset_reason_t;

/* The RCC_CSR reset flags, as in the reference manual (RM0385). The
 * hardware file checks they match CMSIS's. */
#define RESET_FLAG_BOR  (1u << 25)
#define RESET_FLAG_PIN  (1u << 26)
#define RESET_FLAG_POR  (1u << 27)
#define RESET_FLAG_SFT  (1u << 28)
#define RESET_FLAG_IWDG (1u << 29)
#define RESET_FLAG_WWDG (1u << 30)
#define RESET_FLAG_LPWR (1u << 31)

/* --- Plain C, for the host unit tests too --- */

/* True if the magic and check are right */
bool fault_log_valid(const fault_log_t *log);

/* An empty record: no fault saved yet */
void fault_log_clear(fault_log_t *log);

/* Saves a fault: counts it, marks it not yet reported, and fixes the check.
 * Starts a new record first if log isn't valid. */
void fault_log_save(fault_log_t *log, uint32_t source,
                    const fault_regs_t *regs);

/* Saves a watchdog supervisor stop: counts it like a fault, with the late
 * threads instead of the fault registers, which it leaves zero */
void fault_log_save_watchdog(fault_log_t *log, uint32_t late);

/* True if log holds a fault the application hasn't logged yet */
bool fault_log_unreported(const fault_log_t *log);

void fault_log_mark_reported(fault_log_t *log);

reset_reason_t reset_reason_from_flags(uint32_t csr);

/* "independent watchdog", "power-on", ... */
const char *reset_reason_name(reset_reason_t reason);

/* "HardFault", "MemManage", "watchdog", or "unknown" */
const char *fault_source_name(uint32_t source);

/* --- On the board (fault_log_hw.c) --- */

/* The record in backup SRAM, for the debugger too: mem32 40024000 A */
extern fault_log_t *const fault_log;

/* RCC_CSR as it was at start-up, before the flags were cleared, and the
 * reason decoded from it */
extern uint32_t reset_flags;
extern reset_reason_t reset_reason;

/*
 * Run once, early in main(): reads and clears the reset flags, turns on the
 * backup SRAM's clock, and sets up the record if it isn't valid, as after a
 * power cycle.
 */
void fault_log_init(void);

/*
 * Saves the fault status registers into the record. For the fault handlers
 * only: it works with interrupts off and before fault_log_init() has run,
 * turning on the clocks and the backup domain write access it needs.
 */
void fault_log_record(uint32_t source);

/* Saves a watchdog supervisor stop, with the late threads. From a thread. */
void fault_log_record_watchdog(uint32_t late);

/*
 * Logs the reset reason, and the fault saved before the reset if it hasn't
 * been logged yet, then marks it logged. Run once SystemView is recording.
 */
void fault_log_report(void);

#endif /* FAULT_LOG_H */
