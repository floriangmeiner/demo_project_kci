# Core: independent watchdog

How the application uses the independent watchdog (`IWDG`) to reset the board
when it crashes or hangs, and the task supervisor that decides when to
refresh it.

> **Status, Dec 16:** runs on the board. A normal boot, a halt in Ozone and
> a forced watchdog reset pass; the fault, hang and rollback tests are still
> to run. See [Tests](#tests).

## Why

Before the watchdog, a crash ended in a fault handler's endless loop and a
hang just stopped, so the board stayed down until someone pressed reset. For
an update on trial that also meant no rollback: boot stage 2 rolls an
unconfirmed update back only on the next reset. With the watchdog, a crash
or a hang resets the board on its own, and the rollback follows.

## The watchdog

The `IWDG` is a 12-bit down-counter clocked by the LSI, the STM32's internal
32 kHz RC oscillator. Once started, nothing but a reset stops it. Software
must reload it, called a refresh, before it reaches zero, or it resets the
chip and sets `IWDGRSTF` in `RCC_CSR`.

It's off after every reset, so both boot stages run without it. That only
holds while the `IWDG_SW` option byte stays at its default, software mode. In
hardware mode the watchdog would run from reset, and an install in boot stage
2 takes several seconds. Leave it alone.

### CubeMX settings

Set on Dec 16. CubeMX location: Pinout & Configuration > System Core > IWDG,
Activated.

| Parameter | Value | Why |
| --------- | ----- | --- |
| IWDG counter clock prescaler | 64 | The LSI ÷ 64 gives a 2 ms tick at 32 kHz |
| IWDG window value | 4095 | 4095 turns the window off, so a refresh is allowed at any time |
| IWDG down-counter reload value | 999 | 1000 ticks, about 2 s |

Project Manager > Advanced Settings: **Do Not Generate Function Call** is
ticked for `MX_IWDG_Init`. `HAL_IWDG_Init()` starts the watchdog, so
`main()` mustn't call it before the scheduler and the network are up.
CubeMX still generates the function, and `watchDogTask` calls it; see
[Start-up](#start-up).

CubeMX also turns the LSI on in `SystemClock_Config()`. The watchdog would
start it anyway.

### Timeout

The timeout is 4 × 2^prescaler setting × (reload + 1) ÷ f(LSI), which comes
to 64 × 1000 ÷ f(LSI). The LSI isn't trimmed, and the datasheet allows 17 to
47 kHz:

| LSI | Timeout |
| --- | ------- |
| 47 kHz, the fastest | 1.36 s |
| 32 kHz, typical | 2.0 s |
| 17 kHz, the slowest | 3.76 s |

The supervisor refreshes every 500 ms, so even the fastest LSI leaves more
than 800 ms to spare.

## The task supervisor

A watchdog only knows whether someone refreshed it in time. If any thread
refreshed it, a hang in another thread would go unnoticed, so one thread,
`watchDogTask`, refreshes it, and only while every watched thread shows it's
alive.

Each watched thread calls `watchdog_checkin()` on every pass of its loop,
which records the kernel tick. Every 500 ms (`WATCHDOG_PERIOD_MS`),
`watchDogTask` checks each thread's last check-in against its deadline. If
all are on time, it refreshes the watchdog. If one is late, it logs which,
saves it in the fault log, and stops refreshing for good, so the watchdog
resets the board within about 2 s.

```text
defaultTask ----checkin----+
canOpenTask ----checkin----+
linkTask -------checkin----+--> watchDogTask --refresh--> IWDG --reset--> chip
tcpip_thread ---checkin----+    every 500 ms,
   (callback posted by          only if all on time
    watchDogTask)
```

### What's watched

| Thread | Loops every | Deadline | Why it matters |
| ------ | ----------- | -------- | -------------- |
| `defaultTask` | 50 ms | 5 s | Confirms updates. The deadline covers the update confirm's 64 KB QSPI sector erase, which can take up to about 3 s |
| `canOpenTask` | 20 ms (`CANOPEN_CYCLE_MS`) | 1 s | Drives the I/O module's outputs and reads its inputs |
| `linkTask` | at most 20 ms, the `select()` wait | 2 s | The ground station's only way in |
| `tcpip_thread` | Not ours: it waits for messages | 2 s | lwIP's core thread, which the link needs |

The deadlines are in `app/src/watchdog.c`. The worst case from a hang to a
reset is the deadline, plus up to one 500 ms round, plus the watchdog's
timeout: about 7.5 s for `defaultTask`, 3.5 s for `canOpenTask`.

**`tcpip_thread`** runs lwIP's loop, not ours, so `watchDogTask` posts it a
small callback each round with `tcpip_try_callback()`, and the callback
checks in. A callback that runs proves the thread is taking messages.
`tcpip_try_callback()` doesn't block: if lwIP's message box is full, that
round's check-in is just missed, and two rounds fit in the deadline. The
callbacks start once `defaultTask` has checked in, because it creates the
thread in `MX_LWIP_Init()` first.

**Waits that aren't hangs** check in too. `linkTask` checks in while it waits
for lwIP to come up and while it retries opening its socket. `canOpenTask`
checks in every 100 ms if CAN1 failed to start, as a reset wouldn't fix that.

**Not watched:**

- **The Ethernet receive thread** (`EthIf`): it waits as long as no frames
  arrive, so a missing check-in wouldn't mean a hang. A hang there shows as
  the link losing the ground station, which `linkTask` reports.
- **lwIP's link thread** (`EthLink`): it only polls the PHY's link state.
- **FreeRTOS's idle and timer tasks:** `watchDogTask` running at all shows
  the scheduler works.

### Priority

`watchDogTask` runs at `osPriorityLow`, set in the `.ioc`. CubeMX's list
starts there, so it shares the level with `linkTask`, below every other
application thread. A thread that hogs the CPU at a higher priority starves
`watchDogTask` as well, so no refresh comes and the watchdog resets the
board. If `linkTask` itself loops without blocking, time slicing still gives
`watchDogTask` its turns, and `linkTask`'s missing check-in stops the
refreshes.

Its stack is 256 words, 1 KB, from the FreeRTOS heap. The last measured free
heap was 10,664 bytes, so about 9.5 KB should be left; check the `Status`
line in SystemView.

### Start-up

`watchDogTask` doesn't start the watchdog straight away. It waits until every
watched thread has checked in once, so lwIP's start-up, the link's crypto
check and the ATECC608 probe can't trip it. Then it:

1. sets `DBG_IWDG_STOP` in `DBGMCU_APB1_FZ`, with
   `__HAL_DBGMCU_FREEZE_IWDG()`, so the watchdog stops counting while the
   core is halted;
2. calls `MX_IWDG_Init()`, which starts the watchdog;
3. runs the supervisor loop, which never returns.

**The J-Link sets it too.** Connecting J-Link Commander or Ozone sets both
`DBG_IWDG_STOP` and `DBG_WWDG_STOP`, reading `0x1800`, so with a debugger
attached the watchdog is frozen whatever the app does. The app's own write
shows only after a reset with no new connect: `0x1000`. See
[Tests](#tests).

It logs `Watchdog: started, every thread checked in`. If a thread still
hasn't checked in after 30 s (`WATCHDOG_START_MS`), it starts the watchdog
anyway and logs a warning, and the first round then stops the refreshes. A
thread that hangs during start-up therefore still resets the board, just
later.

A hang before the scheduler starts isn't covered: nothing has started the
watchdog yet. It would also keep the update confirm from running, so the
next reset still rolls an update back.

### Builds

| Build | Watchdog |
| ----- | -------- |
| Normal, `make` | On |
| Release, `FW_SYSVIEW=0` | On. The app code only checks that `FW_SYSVIEW` is defined |
| `MPU_TEST=n` | On. The fault handler resets the board, see below |
| `WATCHDOG_TEST=n` | On. One thread hangs 20 s after boot, see [Tests](#tests) |
| `CAN_SMOKE=1` | Off. The smoke test takes over `canOpenTask`, which then never checks in |
| CubeMX's own build | Off. It has no check-ins |

## Faults reset the board

The fault handlers in `stm32f7xx_it.c` used to loop after saving the fault.
Now `record_fault()` resets the board with `NVIC_SystemReset()`, unless a
debugger is attached (`C_DEBUGEN` set in `DHCSR`). With a debugger it stops
at a breakpoint as before; if the debugger resumes, the handler's loop runs
until the watchdog resets the board.

**`C_DEBUGEN` is set only while a J-Link session is connected.** The connect
sets it, and J-Link Commander clears it when it exits, also at the end of
`make flash`. So after a flash, a fault resets the board straight away, with
no power cycle needed. While J-Link Commander, Ozone or another session is
connected, a fault halts at the breakpoint, and with `DBG_IWDG_STOP` set, the
watchdog waits too. When the session ends, the halt is released, the
handler's loop runs, and the watchdog resets the board about 2 s later. See
[known_issues.md](known_issues.md#a-fault-halts-only-while-a-j-link-session-is-connected).

## What a reset leaves behind

The fault log in backup SRAM, from
[core_cortexM7.md](core_cortexM7.md#fault-log-and-reset-reason), records
watchdog stops too. When the supervisor stops refreshing, it saves a record
with source 3, `watchdog`, and the late threads in `late`, one bit per thread
(`1 << watchdog_id_t`: 0 `defaultTask`, 1 `canOpenTask`, 2 `linkTask`, 3
`tcpip_thread`). The fault registers in that record are zero.

At the next start-up the application logs:

```
Reset: independent watchdog, RCC_CSR 0x24000000
Watchdog stop before the reset, fault 1
Watchdog: canOpenTask was late
```

| Reset reason | Fault log | What happened |
| ------------ | --------- | ------------- |
| `independent watchdog` | A new `watchdog` record | A watched thread missed its deadline |
| `independent watchdog` | Nothing new | `watchDogTask` itself didn't run: starved by a higher-priority thread, or the system stopped, for example in `Error_Handler()` or a FreeRTOS hook |
| `software` | A new `HardFault` or `MemManage` record | A fault, reset by the handler |

## Files

| File | What |
| ---- | ---- |
| `app/inc/watchdog.h` | The watched threads, the period and the API |
| `app/src/watchdog.c` | The deadlines and the late check, plain C |
| `app/src/watchdog_hw.c` | The check-ins, the `tcpip_thread` callback and the supervisor loop |
| `tests/unit/test_watchdog.c` | Host tests for the deadlines, tick wrap-around included |
| `Core/Src/main.c` | `StartWatchDogTask` and `defaultTask`'s check-in, in `USER CODE` blocks |
| `Core/Src/stm32f7xx_it.c` | The reset in `record_fault()`, in a `USER CODE` block |

## Tests

Run on Dec 16 with the normal build, `Image 0.0.1 34d711a-dirty`, flashed
into internal flash with `make flash`.

| Test | How | Result |
| ---- | --- | ------ |
| 1. Normal boot | Record in SystemView, press B2, let it run past 60 s | **Pass:** `Watchdog: started, every thread checked in` at 0.50 s, no thread late in over 14 minutes. Free heap 9,520 bytes, lowest 9,520, 1,144 less than before. `watchDogTask` lowest free 190 of 256 words, 74% |
| 1. Registers | `build/wdg_read.jlink`: `mem32 E0042008 1`, `mem32 40003004 2` | **Pass:** `IWDG_PR` 4 (÷64), `IWDG_RLR` `0x3E7` (999). `DBGMCU_APB1_FZ` `0x1800`, the J-Link's value; see [Start-up](#start-up) |
| 2. Halt in Ozone | Attach to Running Program, Halt, wait 10 s, Continue, stop the session | **Pass:** LD1 steady and the slot LEDs solid while halted, no boot LED flashing. Uptime went on from 330 s to 870 s, and `reset_flags` still read `0x04000000`, the B2 press |
| 2b. Unfrozen halt | `build/wdg_unfreeze.jlink`: halt, write 0 to `DBGMCU_APB1_FZ`, wait 12 s, read it again | **Pass:** the boot LEDs flashed within the wait. Afterwards `reset_flags` read `0x24000000` and `reset_reason` 1, independent watchdog, with the fault log still empty, as the supervisor never stopped. `DBGMCU_APB1_FZ` read `0x1000` after the reboot, set by the app alone |

Test 3 ran later on Dec 16, with `Image 0.0.1 82ec934` built with
`MPU_TEST=1`, then the normal build of the same commit.

| Test | How | Result |
| ---- | --- | ------ |
| 3. A fault without a debugger | `make flash MPU_TEST=1`, then watch the LEDs with nothing connected | **Pass:** LD1 stopped about 1 s after boot, then the RED and GREEN boot LEDs flashed as the board booted again, in a loop. No power cycle was needed: the flash leaves `C_DEBUGEN` clear |
| 3. Fault log in the loop | `mem32 E000EDF0 1`, `mem32 40023830 1` and `mem32 40024000 A`, read three times 1 s apart | **Pass:** log valid, source 2 (MemManage), `CFSR` `0x82`, `MMFAR` `0x00000000`, 1031 faults. `DHCSR` read `0x01010001` (running, `C_DEBUGEN` set by the connect), then `0x01030003` (`S_HALT`): the next fault halted at the breakpoint |
| 3. Session ends while halted | Let J-Link Commander exit with the core halted | **Pass:** the halt was released and the loop carried on, so exiting clears `C_DEBUGEN` |
| 3. Report after the loop | `make flash` the normal build, record in SystemView | **Pass:** `Reset: software, RCC_CSR 0x14000000`, then `Fault before the reset: MemManage, CFSR 0x00000082 HFSR 0x00000000 MMFAR 0x00000000 BFAR 0x00000000, fault 1174`. 143 more faults since the read, one every 1.5 to 2 s |

Two earlier reads during the loop showed the fault log as all zeros. Most
likely they caught the board between a reset and the app's start: the backup
SRAM clock, `BKPSRAMEN`, is off until the app turns it on. Read again if that
happens.

The J-Link scripts were in `build/`, which isn't tracked, and a rebuild with
other flags can remove them; each is a `connect` and the commands in the
table. The addresses of `reset_flags` and `reset_reason` come from
`arm-none-eabi-nm`, as in
[core_cortexM7.md](core_cortexM7.md#fault-log-and-reset-reason).

**SystemView and boot lines:** a boot's first lines wait in the RTT buffer
until SystemView connects, so a recording started a minute after `make flash`
still showed that boot, with `Reset: software, RCC_CSR 0x14000000`. Pressing
B2 while recording also works, and reads `reset pin`.

Test 4 ran later on Dec 16, with `Image 0.0.1 0ecad46` built with
`WATCHDOG_TEST=n`, then the normal build of the same commit.
`make flash WATCHDOG_TEST=n` builds a thread that stops at its check-in once
the uptime passes 20 s, after it logs `Watchdog test n: ...`. The board then
resets about 20 s, plus the thread's deadline, plus 2 s after each boot,
until a normal build is flashed. The hang is in `watchdog_checkin()` in
`app/src/watchdog_hw.c`, so no thread's own code changes.

| n | What hangs | Expected | Result |
| - | ---------- | -------- | ------ |
| 1 | `defaultTask` blocks for good | LD1 stops. `Watchdog: defaultTask missed its 5000 ms deadline`, then after the reset `Reset: independent watchdog` and `Watchdog stop before the reset`, `defaultTask was late` | **Pass:** all six lines. LD1 stopped at about 20 s; a cycle took about 27 s |
| 2 | `canOpenTask` blocks | The same, for `canOpenTask` and 1000 ms. LD1 keeps blinking until the reset | **Pass:** all six lines in every cycle. Hang at 19.98 s, caught at 21.01 s, 1.03 s later at the next 500 ms round. `RCC_CSR` `0x24000000`. A cycle took 22.5 s, and the fault count went up by one per stop, 1185 to 1200 |
| 3 | `linkTask` blocks | The same, for `linkTask` and 2000 ms | **Pass:** all six lines. A cycle took roughly 20 to 24 s, counted by eye |
| 4 | `tcpip_thread` blocks, in the supervisor's callback | The same, for `tcpip_thread`. `linkTask` may be named too, if it waits on lwIP | **Pass:** all six lines; a cycle took about 24 s. Whether `linkTask` was named too wasn't noted |
| 5 | `defaultTask` spins, starving `watchDogTask` | No `missed its deadline` line and no new record: `Reset: independent watchdog` with nothing in the fault log, the second row of [What a reset leaves behind](#what-a-reset-leaves-behind) | **Pass:** in each cycle `Watchdog test 5` came 18 µs after `Status: up 20 s`, then nothing from `defaultTask`, `canOpenTask`, `linkTask` or `watchDogTask` until `Reset: independent watchdog`, with no `Watchdog stop before the reset`. A cycle took about 21 to 22 s |

The cycle times are counted from the boot LEDs. SystemView's times across a
reset are compressed, so they don't measure the watchdog timeout: in test 5
the next boot's first line came 1.2 s after the spin, which is shorter than
the shortest possible timeout, 1.36 s. Gaps within one boot are reliable. See
[known_issues.md](known_issues.md#systemview-times-across-a-reset-are-too-short).
In test 5 the `Reset:` lines show `defaultTask` as their context: SystemView
keeps the last thread it saw until the next thread switch.

Test 5 ran last on Dec 16, with `Image 0.0.1 7b17917`: the normal build
installed from slot A, and the same commit built with `MPU_TEST=1` in slot
B. Every image was version 0.0.1, so the version counter didn't change.
SystemView and Ozone stayed closed during the trial: a connected J-Link
session would have halted the board at the fault instead of resetting it.

| Step | How | Result |
| ---- | --- | ------ |
| 5. A good slot | `slots.sh load A`, then `slots.sh meta --good none --pending A --trial none` | **Pass:** installed, GREEN on, and confirmed after 5 s. `slots.sh show`: good A, internal flash a copy of slot A |
| 5. A crash on trial | `make app MPU_TEST=1`, `slots.sh load B`, then `slots.sh meta --good A --pending B --trial none`, and hands off | **Pass:** boot stage 2 installed B, which ran with RED on and faulted about 1 s later. The fault handler reset the board, and boot stage 2 rolled back to A with no button press: GREEN on again, LD1 blinking |
| 5. The evidence | SystemView after the rollback, then `slots.sh show` | **Pass:** `Reset: software, RCC_CSR 0x14000000` and `Fault before the reset: MemManage, CFSR 0x00000082 HFSR 0x00000000 MMFAR 0x00000000 BFAR 0x00000000, fault 2`. Metadata record 2 had good A, trial B, from the install; record 3 good A, nothing on trial, from the rollback |
| 5. Cleanup | `make app`, `slots.sh load B` | Both slots hold the normal build; good A, B not in use |

The fault count read 2, not about 1,200 as in test 4, because the board was
power cycled in between, and backup SRAM has no battery. The other count is
most likely a watchdog stop from test 4's reset loop, after the power cycle.

This is the crash half of the A/B recovery demo: a build that crashes
before it confirms is rolled back with nobody touching the board.
