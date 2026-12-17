/*
 * watchdog_hw.c: the supervisor on the board. See watchdog.h.
 *
 * The check-ins come from several threads, so they and the supervisor's
 * snapshot of them run in a FreeRTOS critical section: a few stores, so it
 * holds interrupts off only briefly.
 */
#include "watchdog.h"

#include "FreeRTOS.h"
#include "task.h"
#include "cmsis_os.h"
#include "lwip/tcpip.h"
#include "fault_log.h"
#include "log.h"

static watchdog_state_t state;

/* Set once defaultTask has checked in: it runs MX_LWIP_Init() first, so the
 * tcpip thread exists and can take a callback */
static bool tcpip_running(void)
{
  taskENTER_CRITICAL();
  bool running = state.seen[WATCHDOG_DEFAULT];
  taskEXIT_CRITICAL();
  return running;
}

#if defined(WATCHDOG_TEST) && WATCHDOG_TEST
#if WATCHDOG_TEST < 1 || WATCHDOG_TEST > 5
#error "WATCHDOG_TEST must be 0 (off) or 1 to 5"
#endif
/* The watchdog test: a debug aid only. Once the uptime passes
 * WATCHDOG_TEST_AFTER_MS, the chosen thread stops at its next check-in.
 * 1 to 4 block thread WATCHDOG_TEST - 1 for good, as a deadlock would, so
 * the supervisor names it. 5 makes defaultTask spin instead, which starves
 * watchDogTask itself, so the watchdog resets with no record. See
 * documentation/core_independent_watchdog.md#tests. */
#define WATCHDOG_TEST_AFTER_MS 20000u

static void watchdog_test(watchdog_id_t id)
{
  const watchdog_id_t victim =
      (WATCHDOG_TEST == 5) ? WATCHDOG_DEFAULT
                           : (watchdog_id_t)(WATCHDOG_TEST - 1);
  if (id != victim || osKernelGetTickCount() < WATCHDOG_TEST_AFTER_MS) {
    return;
  }
#if WATCHDOG_TEST == 5
  LOG_WARN("Watchdog test 5: %s spins, starving watchDogTask",
           watchdog_name(id));
  for (;;) {
    __NOP();
  }
#else
  LOG_WARN("Watchdog test %u: %s stops checking in",
           (unsigned)WATCHDOG_TEST, watchdog_name(id));
  for (;;) {
    osDelay(osWaitForever);
  }
#endif
}
#endif

void watchdog_checkin(watchdog_id_t id)
{
#if defined(WATCHDOG_TEST) && WATCHDOG_TEST
  watchdog_test(id);
#endif
  uint32_t now = osKernelGetTickCount();
  taskENTER_CRITICAL();
  watchdog_state_checkin(&state, id, now);
  taskEXIT_CRITICAL();
}

static void tcpip_checkin(void *ctx)
{
  (void)ctx;
  watchdog_checkin(WATCHDOG_TCPIP);
}

/* Asks the tcpip thread to check in. Doesn't block: if its message box is
 * full, this round's check-in is missed, and only a full box that lasts
 * past the deadline counts as a hang. */
static void probe_tcpip(void)
{
  if (tcpip_running()) {
    (void)tcpip_try_callback(tcpip_checkin, NULL);
  }
}

static void snapshot(watchdog_state_t *copy)
{
  taskENTER_CRITICAL();
  *copy = state;
  taskEXIT_CRITICAL();
}

void watchdog_wait_for_tasks(void)
{
  uint32_t start = osKernelGetTickCount();
  for (;;) {
    probe_tcpip();
    osDelay(WATCHDOG_PERIOD_MS);
    watchdog_state_t now;
    snapshot(&now);
    if (watchdog_all_seen(&now)) {
      LOG("Watchdog: started, every thread checked in");
      return;
    }
    if (osKernelGetTickCount() - start >= WATCHDOG_START_MS) {
      LOG_WARN("Watchdog: started, not every thread has checked in");
      return;
    }
  }
}

void watchdog_run(void (*refresh)(void))
{
  bool stopped = false;
  uint32_t wake = osKernelGetTickCount();
  for (;;) {
    if (!stopped) {
      watchdog_state_t now;
      snapshot(&now);
      uint32_t late = watchdog_late(&now, osKernelGetTickCount());
      if (late == 0u) {
        refresh();
      } else {
        /* Once only: from here the watchdog resets the board */
        stopped = true;
        for (unsigned i = 0u; i < WATCHDOG_COUNT; i++) {
          if ((late & (1u << i)) != 0u) {
            LOG_ERROR("Watchdog: %s missed its %u ms deadline",
                      watchdog_name((watchdog_id_t)i),
                      (unsigned)watchdog_deadline_ms((watchdog_id_t)i));
          }
        }
        LOG_ERROR("Watchdog: no more refreshes, reset follows");
        fault_log_record_watchdog(late);
      }
      probe_tcpip();
    }
    wake += WATCHDOG_PERIOD_MS;
    (void)osDelayUntil(wake);
  }
}
