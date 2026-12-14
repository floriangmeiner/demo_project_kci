# Debug Tools

Files for flashing and debugging the firmware through the board's J-Link. They
read the build output in `build/`, so build first with `make` from the repo
root. [build_system.md](../../documentation/build_system.md) covers the whole
build.

| File | Tool | What it's for |
| ---- | ---- | ------------- |
| [`flash_app.jlink`](flash_app.jlink) | J-Link Commander (`JLinkExe`) | Programs the application into the chip's flash and starts it |
| [`flash_boot.jlink`](flash_boot.jlink) | J-Link Commander (`JLinkExe`) | Programs bootloader stages 1 and 2, then starts from reset |
| [`counter_reset.jlink`](counter_reset.jlink) | J-Link Commander, through `make counter-reset` | Erases the version counter in sector 3, then starts from reset |
| [`boot_time.sh`](boot_time.sh) | J-Link Commander, through a script it writes | Measures the time from reset until stage 2 starts the application |
| [`kepler_demo_ozone_setup.jdebug`](kepler_demo_ozone_setup.jdebug) | Ozone | The debugger project: chip, connection, program file and FreeRTOS awareness |

SEGGER SystemView, for tracing and logging, needs no project file: its
settings are made once in the app. See [Tracing with
SystemView](../../documentation/tracing_systemview.md#recording). SystemView
and Ozone both use the J-Link, so close one before using the other.

## `flash_app.jlink`

A J-Link Commander script. Run it with `make flash` from the repo root, which
builds first, or directly from the repo root with:

```bash
JLinkExe -CommandFile tools/debug/flash_app.jlink
```

| Command | What it does |
| ------- | ------------ |
| `ExitOnError 1` | Stops the script with an error if any command fails |
| `device STM32F746NG` | Selects the chip, so J-Link knows its flash layout |
| `si SWD` | Uses the SWD interface |
| `speed 4000` | Sets the SWD clock to 4 MHz |
| `connect` | Connects to the CPU |
| `r` | Resets and halts the CPU |
| `loadfile build/app/kepler_demo_app_signed.hex` | Erases, programs and verifies the flash: the signed application image, header at `0x08040000` |
| `r` | Resets and halts again, so the new image starts from reset |
| `g` | Starts the firmware |
| `exit` | Closes J-Link Commander |

A good run ends `loadfile` with `O.K.`, and LD1 then blinks once a second.

- **Run it from the repo root.** J-Link resolves the `.hex` path from the folder
  `JLinkExe` was started in, not from the script's folder. `make flash` always
  does this.
- **`ExitOnError 1` matters.** Without it, a failed `loadfile`, for example
  "Failed to open file.", is followed by `r` and `g`, which restart the old
  firmware as if nothing went wrong. That happened on Nov 26.
- **J-Link Commander scripts can't hold comments,** which is why the
  explanation is here instead of in the file.

## `flash_boot.jlink`

The same as `flash_app.jlink`, but with two `loadfile` lines, for
`build/stage1/kepler_demo_stage1.hex` and the signed stage 2 image,
`build/stage2/kepler_demo_stage2_signed.hex`. Run it with `make
flash-boot` from the repo root, which builds first.

Since Dec 11 the application starts only through stage 1 and stage 2, so a
board needs this once before `make flash` gives a running application, and
again whenever a stage changes. `loadfile` erases only the sectors a file
covers, so the two scripts never erase each other's programs. See
[Bootloader stages](../../documentation/build_system.md#bootloader-stages).

## `boot_time.sh`

Measures how long the bootloader stages take: from reset until stage 2
calls `boot_jump()` to start the application, which is mostly the two
signature checks. Run it from the repo root, with the stages and the
application flashed:

```bash
tools/debug/boot_time.sh
```

It looks up `boot_jump` and `stage2_report` in stage 2's `.elf`, writes
`build/boot_time.jlink`, and runs it: reset, zero the DWT cycle counter,
set a breakpoint on `boot_jump`, run, and read the counter and
`stage2_report` when it stops. It prints the cycles and milliseconds up to
stage 2's check (mostly stage 1's check), for stage 2's check, and in
total. The milliseconds assume 16 MHz, the internal oscillator the stages
run on. The board then runs on into the application.

On Dec 13, 2026, the total was 6.3 s with the stages built at `-Og`, and
2.8 s at `-O2`: 0.5 s up to stage 2's check and 2.3 s for stage 2's check
of the 131 KB application.

## Reading a failed boot

A stage that refuses an image stops in a loop, with the reason in
`stage1_report` or `stage2_report`. Find the address with
`arm-none-eabi-nm build/stage2/kepler_demo_stage2.elf | grep report`, then
in J-Link Commander, after `connect` and `h`, read it with `mem32 <address>
5`. The five words are:

| Word | Holds |
| ---- | ----- |
| 1 | The result: `boot_image_result_t` in `boot/inc/boot_image.h`. 0 is OK, 6 a bad signature, 8 too old |
| 2 | The image's version, when the result is OK or too old |
| 3 | The check's cycle count, at 16 MHz |
| 4 | The version counter (stage 2; 0 in stage 1) |
| 5 | Stage 2 only: 1 if it raised the counter, 2 if the write failed |

The version counter itself is in sector 3: `mem32 08018000 4` shows the
first records, each a version inverted, so `FFFFFFFE` is version 1 and
`FFFFFFFF` is unused. `make counter-reset` erases them.

For example, on Dec 13, 2026, after `make APP_VERSION=2 flash` and then
`make APP_VERSION=1 flash`, stage 2 refused version 1:

```
08018000 = FFFFFFFE FFFFFFFD FFFFFFFF FFFFFFFF
2000001C = 00000008 00000001 021F3649 00000002
```

## The QSPI flash self-test

`make QSPI_TEST=1 flash-boot` builds stage 2 with `stage2/src/qspi_test.c`,
which runs at every boot, before the signature check. It erases and
rewrites the last 64 KB sector of the QSPI flash, which nothing else uses.
Then it writes the update metadata twice, damages the newest copy, checks
the older one is read instead, and erases both copies, which leaves the
board with no metadata. Then it boots as normal. Run `make flash-boot`
afterwards to remove it.

Read its results after the boot with `mem32 <address> 9`, the address from
`arm-none-eabi-nm build/stage2/kepler_demo_stage2.elf | grep qspi_test`:

| Word | Holds |
| ---- | ----- |
| 1 | The step reached; 12 (`0000000C`) means every step passed. See `qspi_test_step_t` in `stage2/inc/qspi_test.h` |
| 2 | The `qspi_result_t` of the step that stopped it; 0 is OK |
| 3 | READ ID's bytes, first in the low byte: `0018BA20` for the N25Q128A |
| 4 | Bytes that read back wrong |
| 5 | The first wrong byte's offset in the sector, or `FFFFFFFF` |
| 6 | CPU cycles for the 64 KB erase, at 16 MHz |
| 7 | CPU cycles to program 3,000 bytes |
| 8 | The `boot_meta_result_t` of the last metadata call; 0 is OK |
| 9 | The metadata sequence number last read back; 1 after a pass |

The application reuses that RAM, so read it soon after the boot, or stop at
`boot_jump` as `boot_time.sh` does.

## `kepler_demo_ozone_setup.jdebug`

An Ozone project, which is a script that runs when Ozone opens it. Open it with
**File > Open** in Ozone, or `Ozone tools/debug/kepler_demo_ozone_setup.jdebug`.

| Setting | Value |
| ------- | ----- |
| Device | `STM32F746NG` |
| Connection | J-Link, SWD, 4 MHz, USB |
| Register descriptions | Ozone's `Cortex-M7F.svd`, which covers the core registers, including the fault registers in the SCB, but not the STM32 peripherals |
| RTOS awareness | `FreeRTOSPlugin_Cortex-M`, so **View > RTOS** lists the threads |
| Program file | `$(ProjectDir)/../../build/app/kepler_demo_app.elf`; `$(ProjectDir)` is this folder |

- **To look at the running firmware without reflashing it,** use **Debug >
  Start Debug Session > Attach to Running Program**, then Halt. While halted,
  LD1 stops blinking and the board doesn't answer pings.
- **The RTOS plugin line is written by hand,** in `OnProjectLoad` under "User
  settings". Typing `Project.SetOSPlugin(...)` in Ozone's Console only lasts for
  that session.
- **Use `FreeRTOSPlugin_Cortex-M`, not `FreeRTOSPlugin_CM7`.** Both ship with
  Ozone V350a, but SEGGER has deprecated the CM7 one.
- **Delete any `Project.AddPathSubstitute` lines before committing.** Ozone may
  add them when it saves. They contain the absolute path of your checkout and
  aren't needed, because each machine's `.elf` records its own build folder.
