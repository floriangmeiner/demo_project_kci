/*
 * watchdog.h: the task supervisor that refreshes the independent watchdog.
 *
 * Each watched thread calls watchdog_checkin() on every pass of its loop.
 * watchDogTask wakes every WATCHDOG_PERIOD_MS and refreshes the watchdog
 * only if every watched thread checked in within its own deadline. If one
 * is late, it logs which, saves it in the fault log, and stops refreshing,
 * so the watchdog resets the board about 2 s later.
 *
 * lwIP's tcpip thread runs no loop of ours, so the supervisor posts it a
 * callback each round, and the callback checks in for it.
 *
 * watchDogTask runs at osPriorityLow, below every other application thread
 * but linkTask, which it shares the level with. A thread that hogs the CPU
 * at a higher priority starves it, so that's caught too.
 *
 * The deadline logic is plain C, for the host unit tests; watchdog_hw.c
 * runs it on the board. See documentation/core_independent_watchdog.md.
 */
#ifndef WATCHDOG_H
#define WATCHDOG_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

/* The watched threads. At most 32, as the late ones are a bit mask. */
typedef enum {
  WATCHDOG_DEFAULT = 0,   /* defaultTask: heartbeat, update confirm */
  WATCHDOG_CANOPEN,       /* canOpenTask: the I/O module */
  WATCHDOG_LINK,          /* linkTask: the ground station link */
  WATCHDOG_TCPIP,         /* lwIP's tcpip thread, through a callback */
  WATCHDOG_COUNT
} watchdog_id_t;

/* How often the supervisor checks and refreshes */
#define WATCHDOG_PERIOD_MS 500u

/* How long the supervisor waits, from when it starts, for every thread's
 * first check-in before it starts the watchdog anyway. Covers start-up:
 * lwIP, the crypto self-test and the ATECC probe. */
#define WATCHDOG_START_MS 30000u

/* --- Plain C, for the host unit tests too --- */

/* When each thread last checked in, in kernel ticks (1 ms) */
typedef struct {
  uint32_t last[WATCHDOG_COUNT];
  bool seen[WATCHDOG_COUNT];
} watchdog_state_t;

/* The longest a thread may go without checking in, in ms */
uint32_t watchdog_deadline_ms(watchdog_id_t id);

/* "defaultTask", "canOpenTask", ... */
const char *watchdog_name(watchdog_id_t id);

void watchdog_state_checkin(watchdog_state_t *st, watchdog_id_t id,
                            uint32_t now);

/* True once every thread has checked in at least once */
bool watchdog_all_seen(const watchdog_state_t *st);

/* A bit per thread, 1 << id, for those that never checked in or are past
 * their deadline at now. Ticks wrap, so the age is now - last. */
uint32_t watchdog_late(const watchdog_state_t *st, uint32_t now);

/* --- On the board (watchdog_hw.c) --- */

/* Records that the calling thread is alive. Cheap and safe from any thread,
 * not from an interrupt. */
void watchdog_checkin(watchdog_id_t id);

/* Run in watchDogTask, before the watchdog is started: waits until every
 * thread has checked in once, or WATCHDOG_START_MS has passed. */
void watchdog_wait_for_tasks(void);

/* Run in watchDogTask once the watchdog is started; never returns.
 * refresh is called each round while every thread is on time. */
void watchdog_run(void (*refresh)(void));

#endif /* WATCHDOG_H */
