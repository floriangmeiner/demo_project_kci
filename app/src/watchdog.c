/*
 * watchdog.c: the supervisor's deadlines, in plain C. See watchdog.h.
 * watchdog_hw.c runs them on the board.
 */
#include "watchdog.h"

/*
 * Each deadline is several times the thread's normal loop, so a busy moment
 * doesn't reset the board, but a hang does within seconds.
 */
static const struct {
  const char *name;
  uint32_t deadline_ms;
} watched[WATCHDOG_COUNT] = {
  /* Loops every 50 ms; the update confirm erases a 64 KB QSPI sector,
   * which can take up to about 3 s */
  [WATCHDOG_DEFAULT] = { "defaultTask", 5000u },
  /* Loops every 20 ms (CANOPEN_CYCLE_MS) */
  [WATCHDOG_CANOPEN] = { "canOpenTask", 1000u },
  /* Wakes at least every 500 ms (LINK_STATUS_MS) */
  [WATCHDOG_LINK] = { "linkTask", 2000u },
  /* Checks in when it runs the supervisor's callback, every round */
  [WATCHDOG_TCPIP] = { "tcpip_thread", 2000u },
};

_Static_assert(WATCHDOG_COUNT <= 32, "late threads fit in a 32-bit mask");

uint32_t watchdog_deadline_ms(watchdog_id_t id)
{
  return (unsigned)id < WATCHDOG_COUNT ? watched[id].deadline_ms : 0u;
}

const char *watchdog_name(watchdog_id_t id)
{
  return (unsigned)id < WATCHDOG_COUNT ? watched[id].name : "unknown";
}

void watchdog_state_checkin(watchdog_state_t *st, watchdog_id_t id,
                            uint32_t now)
{
  if ((unsigned)id < WATCHDOG_COUNT) {
    st->last[id] = now;
    st->seen[id] = true;
  }
}

bool watchdog_all_seen(const watchdog_state_t *st)
{
  for (unsigned i = 0u; i < WATCHDOG_COUNT; i++) {
    if (!st->seen[i]) {
      return false;
    }
  }
  return true;
}

uint32_t watchdog_late(const watchdog_state_t *st, uint32_t now)
{
  uint32_t late = 0u;
  for (unsigned i = 0u; i < WATCHDOG_COUNT; i++) {
    if (!st->seen[i] || now - st->last[i] > watched[i].deadline_ms) {
      late |= 1u << i;
    }
  }
  return late;
}
