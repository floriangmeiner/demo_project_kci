# Core: Cortex-M7

How the Cortex-M7 core's instruction cache and MPU are set up on the
STM32F746G-DISCO.

Values are from the CubeMX project (`kepler_demo_stm32f746g-disco.ioc`) and the
generated `main.c`. The instruction cache and the MPU run on the board, since
the first boot on Nov 26; the cache's speedup hasn't been measured.

> **MPU status, Nov 30:** regions 1 to 6 and the fault handlers run on the
> board, and all five violation tests pass. The main stack guard, region 6,
> was enlarged from 32 to 256 bytes on Nov 30 after the first test showed it
> could be stepped over. See [Tests](#tests).

## Settings

CubeMX location: Pinout & Configuration > System Core > CORTEX_M7 > Cortex
Interface Settings.

| Setting             | Value    | Why                                                       |
| ------------------- | -------- | --------------------------------------------------------- |
| Flash Interface     | AXI      | Firmware is linked at `0x08000000`                        |
| CPU ICache          | Enabled  | Speeds up code running from flash                         |
| CPU DCache          | Disabled | Avoids coherency problems with Ethernet DMA               |
| ART Accelerator     | Disabled | Sits on the flash's ITCM path, which this code doesn't use |
| Instruction Prefetch | Disabled | Sits on the same ITCM path                               |

`main.c` turns the cache on by calling `SCB_EnableICache()`, near the start of
`main()`. The data cache decision is explained in
[peripheral_ETH.md](peripheral_ETH.md#caches).

## What the instruction cache is

It's a small, fast memory inside the Cortex-M7 (4 KB on this chip) that keeps
copies of recently run instructions. When the CPU needs one of those again, it
reads the copy instead of going back to flash.

## Why it's used

The CPU runs at 216 MHz, but flash can't keep up. `main.c` sets
`FLASH_LATENCY_7`, which means 7 wait states, or 8 CPU cycles for each flash
read. Without a cache, the CPU has to go to flash for its instructions.

The cache isn't strictly required, because the code still runs correctly without
it, just slower.

## What it gains

- **Faster crypto:** X25519, signature checks and ChaCha20-Poly1305 all run in
  software and spend their time in tight loops, which suits a cache well. This
  matters more because the data cache is off.
- **Less time in handlers and network code:** this leaves more CPU time for
  threads.
- **No DMA problems:** the Ethernet DMA only touches data, and code doesn't
  change while it runs, so the coherency problem that keeps the data cache off
  doesn't apply.

To measure the speedup, time a handshake with the cycle counter, with the cache
on and off.

## Bootloader

Boot stage 2 writes the new application into internal flash, and the cache could
still hold old instructions from that address. If boot stage 2 turns the cache
on, it should call `SCB_InvalidateICache()` after copying and before jumping to
the application.

The simplest option is to leave the cache off in both bootloader stages. See
[system_boot.md](system_boot.md).

## MPU

The MPU checks every CPU access against a set of regions, and faults if the
access breaks a region's rules. This Cortex-M7 has 8 regions, numbered 0 to 7.
Where regions overlap, the higher number wins. Addresses outside every region
use the default memory map, because the control mode is "privileged default"
(`MPU_PRIVILEGED_DEFAULT`).

**Decision, Nov 5:** set up all the application's regions now, before bring-up,
together with MemManage fault reporting. Only the bootloader stages' own MPU
setup waits for Slice 4, because those programs don't exist yet.

### What it can and can't do here

Every thread runs privileged, because the build uses FreeRTOS's normal port,
not FreeRTOS-MPU. Any code can rewrite the MPU, so it **isn't a wall between
threads**. What it does give:

- **Accidents fault at once:** a stray write to flash or a null pointer read
  stops at the instruction that caused it, instead of corrupting data quietly.
- **No code runs from RAM:** code injected into a buffer can't execute.
- **The cause is recorded:** with the MemManage fault enabled, `SCB->MMFAR`
  holds the faulting address, which points straight at the region involved.

Threat model R12 asks for the MPU to keep application threads out of boot and
key memory, which needs FreeRTOS-MPU. That is out of scope, so R12 is a known
limit. See [system_threat_model.md](system_threat_model.md#7-hardware-mapping).

### Why region 0 exists

CubeMX's "Speculation default mode" generates region 0. The Cortex-M7 can read
ahead speculatively, and a speculative read of external memory that isn't set
up, such as the SDRAM at `0xC0000000`, can stall the bus. Region 0 blocks
`0x60000000` to `0xDFFFFFFF`:

| Setting              | Value                                                  |
| -------------------- | ------------------------------------------------------ |
| Base, size           | `0x0`, 4 GB                                            |
| Disabled sub-regions | `0x87`, which turns the region off for `0x00000000` to `0x5FFFFFFF` and `0xE0000000` up |
| Access               | None                                                   |

Two QSPI ranges fall inside it. **The QSPI registers at `0xA0001000` stop
startup:** `MX_QUADSPI_Init` writes to them, which raises a MemManage fault
before the scheduler starts. The generated `MemManage_Handler` is an endless
loop, so the board just stops there. Memory-mapped
QSPI at `0x90000000` is blocked too. Regions 1 and 2 below fix both. This
comes from reading the code and RM0385's memory map, and hasn't been run on
the board.

### Regions

In the code since Nov 6, and tested on the board Nov 29 and 30; see
[Tests](#tests). CubeMX location: Pinout & Configuration > System
Core > CORTEX_M7 > Parameter Settings > Cortex Memory Protection Unit Region
N Settings. Set MPU Region to Enabled to show the other fields. Region 0
belongs to Speculation default mode Settings, so leave it as it is.

Table 1 has the values to enter, using CubeMX's own wording. The MPU Access
Permission names are long, so Table 1 uses a short name for each, and Table 4
gives the full CubeMX option.

**Table 1: Region settings to enter in CubeMX**

| Region | Use | MPU Region Base Address | MPU Region Size | MPU SubRegion Disable | MPU TEX field level | MPU Access Permission | MPU Instruction Access | MPU Shareability Permission | MPU Cacheable Permission | MPU Bufferable Permission |
| ------ | --- | ----------------------- | --------------- | --------------------- | ------------------- | --------------------- | ---------------------- | --------------------------- | ------------------------ | ------------------------- |
| 0 | Speculation guard (exists, leave it) | 0x0 | 4GB | 0x87 | level 0 | No access | DISABLE | ENABLE | DISABLE | DISABLE |
| 1 | QSPI registers | 0xA0001000 | 4KB | 0x0 | level 0 | Full access | DISABLE | ENABLE | DISABLE | ENABLE |
| 2 | QSPI flash, memory-mapped | 0x90000000 | 16MB | 0x0 | level 1 | Read-only | DISABLE | DISABLE | DISABLE | DISABLE |
| 3 | All RAM | 0x20000000 | 512KB | 0x0 | level 1 | Full access | **DISABLE** | DISABLE | DISABLE | DISABLE |
| 4 | Internal flash | 0x08000000 | 1MB | 0x0 | level 0 | Read-only | **ENABLE** | DISABLE | **ENABLE** | DISABLE |
| 5 | Null guard | 0x0 | 1KB | 0x0 | level 0 | No access | DISABLE | ENABLE | DISABLE | DISABLE |
| 6 | Main stack guard | 0x2004F800 | 256B | 0x0 | level 0 | No access | DISABLE | ENABLE | DISABLE | DISABLE |
| 7 | Spare | MPU Region: Disabled | | | | | | | | |

Under Cortex Memory Protection Unit Control Settings, MPU Control Mode stays at
"Background Region Privileged accesses only + MPU Disabled during hard fault,
NMI and FAULTMASK handlers". CubeMX turns that into
`HAL_MPU_Enable(MPU_PRIVILEGED_DEFAULT)`, which sets two things in the MPU's
control register (`MPU->CTRL`):

**Table 2: MPU control register bits set by `MPU_PRIVILEGED_DEFAULT`**

| Bit | Value | Meaning |
| --- | ----- | ------- |
| `PRIVDEFENA` | 1 | Privileged code may use the default memory map wherever no region applies. Without it, any address outside the regions faults |
| `HFNMIENA` | 0 | The MPU is off while the HardFault, NMI and FAULTMASK handlers run, so a fault handler can read any address while it logs |

`HAL_MPU_Enable` also sets `MEMFAULTENA` in `SCB->SHCSR`, so MPU violations
already go to `MemManage_Handler` instead of HardFault.

The five MPU Control Mode options, and what CubeMX generates for each:

**Table 3: MPU Control Mode options**

| MPU Control Mode | HAL value | `PRIVDEFENA` | `HFNMIENA` |
| ---------------- | --------- | ------------ | ---------- |
| MPU NOT USED | No `MPU_Config` at all | - | - |
| Background Region Access Not Allowed + MPU Disabled during hard fault, NMI and FAULTMASK handlers | `MPU_HFNMI_PRIVDEF_NONE` | 0 | 0 |
| Background Region Access Not Allowed + MPU Enabled during hard fault, NMI and FAULTMASK handlers | `MPU_HARDFAULT_NMI` | 0 | 1 |
| **Background Region Privileged accesses only + MPU Disabled during hard fault, NMI and FAULTMASK handlers (used)** | `MPU_PRIVILEGED_DEFAULT` | 1 | 0 |
| Background Region Privileged accesses only + MPU Enabled during hard fault, NMI and FAULTMASK handlers | `MPU_HFNMI_PRIVDEF` | 1 | 1 |

Why the one used:

- **Background "Privileged accesses only", not "Access Not Allowed":** with
  "Access Not Allowed", every address outside a region faults, so peripherals,
  system memory (the unique ID and OTP at `0x1FF0F000`) and anything forgotten
  would each need a region, from only 8. Every thread is privileged, so the
  stricter list would add little protection here. The core's own registers at
  `0xE0000000` and up, such as `SCB` and `NVIC`, ignore the MPU either way.
- **"MPU Disabled during hard fault":** the HardFault handler can still run
  when the fault was caused by the stack itself. If the main stack overflows
  into region 6, the CPU can't save registers on entry to `MemManage_Handler`,
  and the fault escalates to HardFault. With the MPU off in HardFault, that
  entry succeeds and the handler can report the cause. With it on, the CPU
  would lock up.

The six MPU Access Permission options:

**Table 4: MPU Access Permission options**

| CubeMX option | HAL value | Privileged code | Unprivileged code | Short name in Table 1 |
| ------------- | --------- | --------------- | ----------------- | --------------------- |
| ALL ACCESS NOT PERMITTED | `MPU_REGION_NO_ACCESS` | None | None | No access (regions 0, 5, 6) |
| Privileged READS\WRITES Permissions | `MPU_REGION_PRIV_RW` | Read, write | None | |
| Privileged READS\WRITES Permissions + Unprivileged READS Permissions | `MPU_REGION_PRIV_RW_URO` | Read, write | Read | |
| ALL ACCESS PERMITTED | `MPU_REGION_FULL_ACCESS` | Read, write | Read, write | Full access (regions 1, 3) |
| Privileged READS Permissions | `MPU_REGION_PRIV_RO` | Read | None | |
| Privileged READS Permissions + Unprivileged READS Permissions | `MPU_REGION_PRIV_RO_URO` | Read | Read | Read-only (regions 2, 4) |

Every thread runs privileged, so only the privileged column matters today.
The unprivileged column would only matter with FreeRTOS-MPU. The last option
has two spaces before "READS" in CubeMX.

Sub-region disable is `0x0` for regions 1 to 6. In memory type terms, region 1
is device memory, regions 2 and 3 are normal non-cacheable memory, region 4 is
normal write-through memory, and regions 0, 5 and 6 are strongly ordered.

Notes:

- **Region 1:** device memory keeps register writes in order and unmerged.
- **Region 2:** read-only because memory-mapped mode can't write anyway, so a
  stray write faults instead of being lost. No code runs from QSPI, because
  images are copied to internal flash first.
- **Region 3:** the RAM is 320 KB, but region sizes are powers of two, and the
  extra 192 KB is unused address space. The lwIP heap at `0x20048000` and the
  Ethernet buffers stay readable and writable. Nothing in the code is placed
  in RAM to run (no `__RAM_FUNC` users as of Nov 5).
- **Region 4, a gotcha:** the instruction cache only caches regions marked
  cacheable. Marking flash non-cacheable would silently lose the cache's
  speedup. Read-only means the application can't program internal flash
  through these addresses. It never needs to, because it writes images to
  QSPI.
- **Region 5:** a null pointer read lands in ITCM RAM at `0x0`, which the
  linker script doesn't use, and returns junk without an error. The vector
  table isn't there: `SystemInit` leaves `VTOR` alone, so it comes from the
  BOOT_ADD0 option byte, whose default is `0x00200000`. Confirm `SCB->VTOR` on
  the first run.
- **Region 6:** after the scheduler starts, interrupt handlers use the main
  stack, which grows down from `_estack` (`0x20050000`). The linker script
  reserves 2 KB (`_Min_Stack_Size`, CubeMX's Minimum Stack Size), and this
  guard is its bottom 256 bytes, so 1,792 bytes are usable. If
  `_Min_Stack_Size` or the RAM layout changes, move the guard to match; its
  base must stay a multiple of its size. Thread stacks are checked by
  `configCHECK_FOR_STACK_OVERFLOW`, not the MPU.

  **Why 256 bytes:** the MPU only notices an overflow that writes inside the
  guard. A function that reserves more stack than the guard's size in one step
  moves the stack pointer past it without writing to it. The first guard, 32
  bytes under a 1 KB stack, was stepped over this way in the Nov 29 test; see
  [Tests](#tests). 256 bytes covers the CPU's register save on interrupt
  entry, 104 bytes with floating-point state, plus moderate locals. An
  interrupt handler with more than about 256 bytes of locals could still
  step over it, so keep large buffers out of interrupt handlers.

### MemManage fault reporting

The MemManage fault is already enabled by `HAL_MPU_Enable`. The generated
`MemManage_Handler` and `HardFault_Handler` were empty endless loops, so as of
Nov 6 both call `record_fault` in `stm32f7xx_it.c`, in `USER CODE` blocks.
HardFault needs it too, because a stack guard hit ends up there, as do bus and
usage faults, which aren't enabled.

`record_fault` turns interrupts off, then saves these into the global
`fault_record`:

| Field | Register | Holds |
| ----- | -------- | ----- |
| `source` | - | 1 for HardFault, 2 for MemManage |
| `cfsr` | `SCB->CFSR` | Which fault: MemManage, bus or usage, and why |
| `hfsr` | `SCB->HFSR` | Whether a fault escalated to HardFault (`FORCED`) |
| `mmfar` | `SCB->MMFAR` | The address that broke an MPU rule, if `MMARVALID` is set in `cfsr` |
| `bfar` | `SCB->BFAR` | The address of a bus error, if `BFARVALID` is set in `cfsr` |

If a debugger is attached, it then stops at a breakpoint. Without one, a
breakpoint would itself fault, so since Dec 16 it resets the board instead;
see [core_independent_watchdog.md](core_independent_watchdog.md#faults-reset-the-board).
The status bits are left set, so they can also be read live.

To read a fault in Ozone: look at `fault_record` in the watch window, and use
the call stack to see the code that faulted.

`fault_record` is in normal RAM, so a reset clears it. Our build also
saves the same registers in the fault log in backup SRAM, which a reset
keeps; see the next section.

### Fault log and reset reason

Added Dec 14. A fault used to leave its registers only in `fault_record`,
so once the board reset, nothing said what had gone wrong or why it reset.
Now the application keeps both, in `app/src/fault_log.c` (plain C, with
host tests in `tests/unit/test_fault_log.c`) and `app/src/fault_log_hw.c`.

**The fault log** is one record at the start of the 4 KB backup SRAM,
`0x40024000`. `record_fault` calls `fault_log_record()` in our build, which
saves the same registers as `fault_record`:

| Word | Address | Field | Holds |
| ---- | ------- | ----- | ----- |
| 0 | `0x40024000` | `magic` | `0x544C464B`, `KFLT` |
| 1 | `0x40024004` | `faults` | Faults saved since the record was set up |
| 2 | `0x40024008` | `reported` | 1 once the application has logged the last fault |
| 3 | `0x4002400C` | `source` | 1 for HardFault, 2 for MemManage, 3 for a watchdog stop; 0 before the first fault |
| 4 | `0x40024010` | `cfsr` | `SCB->CFSR` |
| 5 | `0x40024014` | `hfsr` | `SCB->HFSR` |
| 6 | `0x40024018` | `mmfar` | `SCB->MMFAR` |
| 7 | `0x4002401C` | `bfar` | `SCB->BFAR` |
| 8 | `0x40024020` | `late` | Watchdog stops only: the threads that missed their deadline |
| 9 | `0x40024024` | `check` | CRC-32 over words 0 to 8 |

`late` was added on Dec 16 with the watchdog, which saves its stops here too;
see [core_independent_watchdog.md](core_independent_watchdog.md#what-a-reset-leaves-behind).
The record grew from 9 to 10 words, so the first start of a build with it
finds the old record's check wrong and starts an empty one.

- **Why backup SRAM:** a reset doesn't clear it, and neither boot stage
  uses it, so nothing overwrites the record before the application reads
  it. Normal RAM would need a region kept out of all three linker scripts.
  On this board backup SRAM has no battery behind it, so a power cycle
  loses the record; the check then fails and the record starts again empty.
- **Write protection:** backup SRAM is in the backup domain, which is
  write-protected after reset. The code sets `DBP` in `PWR_CR1` only while it
  writes the record, so the rest of the time nothing can change it by
  accident.
- **Before start-up is done:** `fault_log_record()` turns on the clocks and
  write access it needs itself, with register writes only, so it works in a
  fault handler with interrupts off, even before `fault_log_init()` has run.
- **The MPU** leaves `0x40000000` to `0x5FFFFFFF` to the privileged default
  map, so the handlers can write there.

**The reset reason** comes from the reset flags in `RCC_CSR`. The flags
collect until software clears them, so `fault_log_init()`, first in
`main()`, reads them into `reset_flags`, decodes them into `reset_reason`,
and clears them with `RMVF`. One reset can set several flags, so the most
specific one wins:

| Order | Flag | Reason | Seen when |
| ----- | ---- | ------ | --------- |
| 1 | `IWDGRSTF` | `independent watchdog` | The watchdog wasn't refreshed in time |
| 2 | `WWDGRSTF` | `window watchdog` | Not used |
| 3 | `LPWRRSTF` | `low-power` | Not used |
| 4 | `SFTRSTF` | `software` | `NVIC_SystemReset()`, or a J-Link reset |
| 5 | `PORRSTF` | `power-on` | The board was powered up |
| 6 | `BORRSTF` | `brown-out` | The supply dropped too low |
| 7 | `PINRSTF` | `reset pin` | The black reset button, B2 |

A watchdog or software reset also pulls the reset pin, and a power-on also
sets the brown-out flag, which is why the order matters.

**At start-up** the application logs both through SystemView, after "Boot
complete":

```
Reset: software, RCC_CSR 0x14000000
Fault before the reset: MemManage, CFSR 0x00000082 HFSR 0x00000000 MMFAR 0x00000000 BFAR 0x00000000, fault 1
```

The second line appears only for a fault not logged yet, and is a warning.
After logging it, the application sets `reported`, so the next reset
doesn't log it again; the registers stay for the debugger.

**To read them with the J-Link**, without a reset:

```
mem32 40024000 A
```

`A` is 10 words: J-Link Commander reads the count in hex, as in [J-Link
`savebin` reads the wrong number of bytes](known_issues.md#j-link-savebin-reads-the-wrong-number-of-bytes).

and `reset_flags` and `reset_reason`, with their addresses from
`arm-none-eabi-nm build/app/kepler_demo_app.elf`. `reset_reason` is a
`reset_reason_t` in `app/inc/fault_log.h`: 4 is software.

**Tested on Dec 14 and 15:**

| Step | Fault log | Reset reason |
| ---- | --------- | ------------ |
| `make flash`, the first build with the log | Set up empty: `faults` 0, check valid | `0x1E000000`: software. The power-on and brown-out flags were still set from power-up, as nothing had cleared them before |
| `make flash MPU_TEST=1`: test 1 reads `0x0` | `faults` 1, MemManage, `CFSR` `0x82`, `MMFAR` `0x0`, `reported` 0 | - |
| `make flash` again | The same fault, `reported` 1 | `0x14000000`: software, with only this reset's flags |
| The reset button, B2 | Unchanged, check `0x880C0B8C` | `0x04000000`: reset pin |
| Unplugged for 5 s and plugged in again | Empty again: `faults` 0, check `0x190F2DAD`, as backup SRAM lost power | `0x0E000000`: power-on, with the brown-out and pin flags too |

These tests ran while the fault handlers still looped after saving the
record. Since Dec 16 they reset the board unless a debugger is attached, and
the watchdog resets it after a hang; see
[core_independent_watchdog.md](core_independent_watchdog.md).

### Tests

Each test breaks one rule on purpose. They go in a debug build only, following
the plan's guardrail on debug paths.

The tests are in `app/src/mpu_test.c`. Build and flash one with
`make flash MPU_TEST=n`, where n is the test number below. It runs in
`defaultTask` 1 s after boot, prints which test it is to `/dev/ttyACM0`, and
then breaks the rule. The CAN smoke test is left out of these builds. The
default, `MPU_TEST=0`, builds no test code. Flash a normal build afterwards.

To read the result, connect with J-Link Commander or Ozone without resetting,
and read `fault_record` and the live fault registers (`CFSR` at `0xE000ED28`,
`HFSR` at `0xE000ED2C`, `MMFAR` at `0xE000ED34`). `fault_record`'s address
can change between builds; find it with `arm-none-eabi-nm`.

Results on Nov 29 and 30, 2026:

| # | Test | Expected | Result |
| - | ---- | -------- | ------ |
| - | Normal boot | No fault: QSPI init, Ethernet and the blink test all work | **Pass** (Nov 26): LD1 blinks, pings answer, all eight threads run, and `fault_record` is all zeros |
| 1 | Read address `0x0` | MemManage, `MMFAR` = `0x0` | **Pass:** MemManage, `CFSR` = `0x82` (`DACCVIOL` and `MMARVALID`), `MMFAR` = `0x00000000` |
| 2 | Copy a `bx lr` instruction into a RAM buffer and call it | MemManage, instruction access violation | **Pass:** MemManage, `CFSR` = `0x01` (`IACCVIOL`). No address is recorded for instruction faults |
| 3 | Write to `0x08000000` | MemManage, `MMFAR` = `0x08000000` | **Pass:** MemManage, `CFSR` = `0x82`, `MMFAR` = `0x08000000` |
| 4 | Write to `0x90000000` | MemManage, `MMFAR` = `0x90000000` | **Pass:** MemManage, `CFSR` = `0x82`, `MMFAR` = `0x90000000`. QSPI wasn't in memory-mapped mode; the MPU checks the access before it reaches the bus |
| 5 | Deep recursion in an interrupt handler | HardFault, with `HFSR` FORCED and `CFSR` showing a MemManage stacking error (`MSTKERR`) | **Pass** (Nov 30, after enlarging the guard): HardFault, `HFSR` = `0x40000000` (FORCED), `CFSR` = `0x92` (`MSTKERR`, `DACCVIOL` and `MMARVALID`), `MMFAR` = `0x2004F8D0`, inside the guard. **Failed** on Nov 29 with the 32-byte guard: `CFSR` = `0x400` (`IMPRECISERR`, an imprecise bus error), and the guard never fired |

In every test, `BFAR` read the same as `MMFAR`. That's expected: on the
Cortex-M7 they're one register, so check `MMARVALID` or `BFARVALID` in `CFSR`
to know which kind of fault the address belongs to. After flashing, `DHCSR`
showed `C_DEBUGEN` set, which was read then as the J-Link leaving the
debugger enabled. The watchdog tests on Dec 16 showed otherwise: the connect
that reads `DHCSR` sets `C_DEBUGEN` itself, and J-Link Commander clears it
when it exits. See
[core_independent_watchdog.md](core_independent_watchdog.md#faults-reset-the-board).

**Why test 5 failed at first.** Each recursion frame reserves 72 bytes in
one step (`push {lr}`, then `sub sp, #68`), and writes only two words: the
return address at the top and one variable at the bottom. A memory dump after
the fault showed the frames on either side of the guard, with the guard's 32
bytes at `0x2004FC00` never written. The recursion carried on down through
RAM, overwriting it, until something used a corrupted pointer and raised the
bus error. So the 32-byte guard only catches an overflow that writes inside
it, such as the CPU saving 32 bytes of registers on interrupt entry. A
handler with more than 32 bytes of locals steps over it. The fix, made in
CubeMX on Nov 30: Minimum Stack Size raised from `0x400` to `0x800`, and
region 6 moved to `0x2004F800` with size 256B, the bottom of the new stack.
Test 5 then passed, and tests 1 to 4 still passed.

If the first boot faults, read `CFSR` and `MMFAR` in Ozone. To rule a region
out, turn off its Enable setting in CubeMX.

### Later

| Item | When |
| ---- | ---- |
| MPU setup in boot stage 2. It needs internal flash writable to install images, and reads the QSPI slots from Slice 6 | Slice 4 |
| Boot stage 2 turns the MPU off before jumping, and the application's `MPU_Config` sets it up again | Slice 4 |
| Boot stage 2 sets `VTOR` to its own vector table at `0x08020200`, after its image header | Done Dec 11, through `SystemInit` |
| Once the application moves to `0x08040200`, after its image header at `0x08040000`, it must set `VTOR` itself | Done Dec 11, through `SystemInit` |
| Make the flash controller registers read-only after `SystemClock_Config`, so code can't change option bytes such as RDP or WRP. Can't be in CubeMX's `MPU_Config`, which runs before the clock setup writes the flash wait states | Optional |
