# Debug Tools

Files for flashing and debugging the firmware through the board's J-Link. They
read the build output in `build/`, so build first with `make` from the repo
root. [build_system.md](../../documentation/build_system.md) covers the whole
build.

| File | Tool | What it's for |
| ---- | ---- | ------------- |
| [`flash_app.jlink`](flash_app.jlink) | J-Link Commander (`JLinkExe`) | Programs the application into the chip's flash and starts it |
| [`flash_boot.jlink`](flash_boot.jlink) | J-Link Commander (`JLinkExe`) | Programs boot stages 1 and 2, then starts from reset |
| [`counter_reset.jlink`](counter_reset.jlink) | J-Link Commander, through `make counter-reset` | Erases the version counter in sector 3, then starts from reset |
| [`boot_time.sh`](boot_time.sh) | J-Link Commander, through a script it writes | Measures the time from reset until boot stage 2 starts the application |
| [`slots.sh`](slots.sh) | J-Link Commander, through scripts it writes | Loads images into the QSPI slots, writes the update metadata, and shows both; its output is described in [slots_show.md](slots_show.md) |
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
`build/stage1/kepler_demo_stage1.hex` and the signed boot stage 2 image,
`build/stage2/kepler_demo_stage2_signed.hex`. Run it with `make
flash-boot` from the repo root, which builds first.

Since Dec 11 the application starts only through boot stages 1 and 2, so a
board needs this once before `make flash` gives a running application, and
again whenever a stage changes. `loadfile` erases only the sectors a file
covers, so the two scripts never erase each other's programs. See
[Bootloader stages](../../documentation/build_system.md#bootloader-stages).

## `counter_reset.jlink`

Erases the version counter, then starts the board from reset. Run it from
the repo root with:

```bash
make counter-reset
```

It connects like the flashing scripts, then runs `erase 0x08018000
0x0801FFFF`, which is internal flash sector 3, 32 KB. Nothing else is
touched: the stages, the application and the QSPI slots stay as they are.
It needs no build first.

The counter is the highest version among the records in sector 3, so
erased flash reads as 0 and any application version passes. After a good
boot, boot stage 2 raises the counter to the running application's version
again, unless a slot is on trial.

A board needs it:

- **Once, before boot stage 2 first uses the counter.** On a board that ran the
  application before it moved to `0x08040200`, sector 3 still holds old
  application code, which reads as very high versions. Boot stage 2 then refuses
  every application as too old. See [Boot stage 2 refuses every application as
  too
  old](../../documentation/known_issues.md#boot-stage-2-refuses-every-application-as-too-old).
- **After a rollback test,** to run a lower version again.

`make flash` and `make flash-boot` never erase sector 3, so the counter
survives reflashing, as it should. That anyone with the J-Link can erase it
is a weakness kept on purpose for the demo. See [Version
counter](../../documentation/system_threat_model.md#10-version-counter).

To read the counter, use `mem32 08018000 4` in J-Link Commander. See
[Reading a failed boot](#reading-a-failed-boot).

## `boot_time.sh`

Measures how long the bootloader stages take: from reset until boot stage 2
calls `boot_jump()` to start the application, which is mostly the two
signature checks. Run it from the repo root, with the stages and the
application flashed:

```bash
tools/debug/boot_time.sh
```

It looks up `boot_jump` and `stage2_report` in boot stage 2's `.elf`, writes
`build/boot_time.jlink`, and runs it: reset, zero the DWT cycle counter, set a
breakpoint on `boot_jump`, run, and read the counter and `stage2_report` when it
stops. It prints the cycles and milliseconds up to boot stage 2's check (mostly
boot stage 1's check), for boot stage 2's check, and in total. The milliseconds
assume 16 MHz, the internal oscillator the stages run on. The board then runs on
into the application.

On Dec 13, 2026, the total was 6.3 s with the stages built at `-Og`, and 2.8 s
at `-O2`: 0.5 s up to boot stage 2's check and 2.3 s for boot stage 2's check of
the 131 KB application.

## Reading a failed boot

A stage that refuses an image stops in a loop, with the reason in
`stage1_report` or `stage2_report`. Find the address with
`arm-none-eabi-nm build/stage2/kepler_demo_stage2.elf | grep report`, then
in J-Link Commander, after `connect` and `h`, read it with `mem32 <address>
9`. The nine words are:

| Word | Holds |
| ---- | ----- |
| 1 | The result: `boot_image_result_t` in `boot/inc/boot_image.h`. 0 is OK, 6 a bad signature, 8 too old |
| 2 | The image's version, when the result is OK or too old |
| 3 | The check's cycle count, at 16 MHz |
| 4 | The version counter (boot stage 2; 0 in boot stage 1) |
| 5 | Boot stage 2 only: 1 if it raised the counter, 2 if the write failed |
| 6 | The program's size from the header, when the result is OK |
| 7 | Boot stage 2 only: the install, a `boot_install_result_t` in `boot/inc/boot_install.h`. 0 is OK, 1 a refused slot image, `FF` no install |
| 8 | Boot stage 2 only: the last metadata load or store, a `boot_meta_result_t` in `boot/inc/boot_meta.h`. 0 is OK |
| 9 | Boot stage 2 only: the last install's action, a `boot_action_t` in `boot/inc/boot_update.h`. 0 none, 1 a pending slot, 2 a rollback, 3 a restore |

After an install, words 1 to 6 describe the check of the installed copy,
or of the slot's image if that was refused. If a pending install fails and
the good slot is then restored, words 7 and 9 describe the restore.

The version counter itself is in sector 3: `mem32 08018000 4` shows the
first records, each a version inverted, so `FFFFFFFE` is version 1 and
`FFFFFFFF` is unused. `make counter-reset` erases them.

For example, on Dec 13, 2026, after `make APP_VERSION=2 flash` and then
`make APP_VERSION=1 flash`, boot stage 2 refused version 1:

```
08018000 = FFFFFFFE FFFFFFFD FFFFFFFF FFFFFFFF
2000001C = 00000008 00000001 021F3649 00000002
```

## `slots.sh`

Loads the QSPI slots and the update metadata, until TFTP updates arrive in
Slice 7. Run it from the repo root:

```bash
tools/debug/slots.sh load B                    # the built application
tools/debug/slots.sh load A path/to/image.bin  # any signed image
tools/debug/slots.sh meta --good A --pending B --trial none
tools/debug/slots.sh meta --clear              # no slot in use
tools/debug/slots.sh show                      # the board state
tools/debug/slots.sh show --verify             # and check the signatures
```

`load` takes `build/app/kepler_demo_app_signed.bin` by default. `meta`
needs all three of `--good`, `--pending` and `--trial`, each A, B or none,
so nothing is written that you didn't name. `--clear` on its own writes all
three as none, so no slot is in use. With a field missing, or with nothing
after it, `meta` stops with a message and writes nothing. The J-Link
programs QSPI directly, through its flash bank at `0x90000000`.
`meta` runs `tools/boot/meta.py` to make the record, writes it as copy 1
and erases copy 2, so boot stage 2 reads the new record whatever was there
before. Each command resets the board and lets it run afterwards, so a
pending slot is installed straight away.

Every field of `show`'s output is described in [Reading `slots.sh
show`](slots_show.md).

`show` prints the board state in words first: what's running and which
slot it came from, the version counter, the good, pending and trial slots,
and what boot stage 2 does next. Then the images in internal flash and in
each QSPI slot, with their roles, and the raw metadata records the state is
worked out from. All addresses are CPU addresses. For example, on Dec 14,
2026, after a development build of `v0.0.1` was flashed straight to
internal flash:

```
Board state
  Running:           version 0.0.1, not from a slot (flashed straight to internal flash)
  Version counter:   0.0.1, the lowest version boot stage 2 accepts
  Good slot:         none: nothing to roll back or restore to
  Pending:           nothing
  On trial:          nothing
  Boot stage 2 now:  checks and runs the image in internal flash as it is
  If it's refused:   stops with the LEDs alternating: there is no good slot

Images
  Image           At          Version   Build          Image size   Role
  -----           --          -------   -----          ----------   ----
  Internal flash  0x08040000  0.0.1     f09515e-dirty  134,800 B    running, not from a slot
  QSPI Slot A     0x90000000  0.0.3     none           134,236 B
  QSPI Slot B     0x90100000  0.0.4     none           134,236 B

Metadata records (raw)
  Record at   Sequence  Good  Pending  Trial
  ---------   --------  ----  -------  -----
  0x90200000  1         none  none     none   <- current
  0x90210000  not valid
```

`show` can't read QSPI right after a reset: the QSPI peripheral is off, and
the J-Link reads the window as zeros. So it first reads the internal image's
header and the version counter without a reset, then resets, runs to boot
stage 2's `boot_meta_load()`, puts the peripheral in memory-mapped mode,
and reads both metadata records before boot stage 2 changes them. It also
reads each slot's image header, and the signatures of the internal image
and the slots: internal flash is a copy of a slot when its header and
signature match the slot's, the same test the slot LEDs use. `meta.py`
decodes it all.

An image shows "erased" when there's nothing there, and "no image" when its
header isn't a signed image's. The version is only what the header says:
the signature isn't checked, so a tampered image shows its version too.
Boot stage 2 checks the signature before it installs or runs anything.

`show --verify` also checks each image's signature, and names the public
keys in `keys/` it's valid with, in a Signature column before Role. The
image header doesn't say which key signed it, so trying each 32-byte `.pub`
file is the only way to tell. It reads the internal image and both whole
slots, 1 MB each, in the same J-Link session, which takes about 13 seconds,
and checks the signatures on the PC through `uv`, with the `cryptography`
package.

A changed byte shows as "not valid with any key in keys/". It checks only
the signature, not the version against the counter, so boot stage 2 can
still refuse an image shown as valid.

To install a new version, as tested on Dec 14, 2026:

```bash
make APP_VERSION=2 app
tools/debug/slots.sh load B
tools/debug/slots.sh meta --good none --pending B --trial none
tools/debug/slots.sh show
```

`show` then gave slot B on trial and in internal flash, and `mem32 08040000 4`
showed version 2 in internal flash. A slot image with one byte changed was
refused with `install` 1, and the running copy kept.

Since the confirm step, a new version on trial has 5 seconds to confirm
itself. Every `slots.sh` command resets the board, so wait that long after
an install before the next one, or boot stage 2 rolls the update back.

To see the confirm, read `update_confirm_report` in the application, with
`mem32 <address> 4` and the address from `arm-none-eabi-nm
build/app/kepler_demo_app.elf | grep update_confirm_report`. The four words
are the result (`update_confirm_result_t` in `app/inc/update_confirm.h`: 1
confirmed, 2 nothing on trial, 5 built with `APP_CONFIRM=0`), the good slot
after the call, the trial slot before it, and the last `boot_meta_result_t`.

To test a rollback, as on Dec 14, 2026, with version 3 good in slot A:

```bash
make APP_VERSION=4 APP_CONFIRM=0 app
tools/debug/slots.sh load B
# installs version 4
tools/debug/slots.sh meta --good A --pending B --trial none
sleep 10                            # it doesn't confirm
tools/debug/slots.sh show           # resets: rolls back to A
```

The `show` after the `sleep` still shows slot B on trial, because it reads
the records before boot stage 2 acts, but its `Boot stage 2 now` line says
it rolls back to slot A. The rollback happens on that same boot, and the
next `show` gives good A, in internal flash, with nothing on trial.
Rebuild with `make app` afterwards, or the next image won't confirm.

## The QSPI flash self-test

`make QSPI_TEST=1 flash-boot` builds boot stage 2 with `stage2/src/qspi_test.c`,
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
