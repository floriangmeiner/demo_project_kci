# Boot Sequence and Verification

This is the planned design. The bootloader isn't built yet. The proposed
addresses are in [system_memory.md](system_memory.md) and may change.

The STM32 only runs firmware signed with our Ed25519 private key. That key stays
off the board, and the bootloader holds only the public key.

## The three programs

The firmware is three separate programs, each with its own linker script.

| Program     | What it does                                                         | Runs from                     |
| ----------- | -------------------------------------------------------------------- | ----------------------------- |
| Boot stage 1     | First code after reset. Checks boot stage 2's signature, then starts it. Changed only with the J-Link | Internal flash, `0x08000000`  |
| Boot stage 2     | The main bootloader. Checks the application and starts it; from Slice 6 it also picks a slot and copies the image to internal flash | Internal flash: image at `0x08020000`, code from `0x08020200` |
| Application | FreeRTOS, CAN and the encrypted link                                 | Internal flash: image at `0x08040000`, code from `0x08040200` |

Two bootloader stages mean boot stage 2, the larger and more complicated one,
can be fixed and replaced later, while boot stage 1 stays the fixed root of
trust. Boot stage 1 is kept small so it's unlikely to need a fix, and only the
J-Link can change it: it's write-protected, and nothing on the board writes its
sectors.

Boot stage 2 is a signed image in the same format as the application, so a boot
stage 2 that has been changed, or signed with the wrong key, never runs. See
[The signed images](system_memory.md#the-signed-images).

> **Schedule, Dec 11:** Slice 4 builds both stages, with boot stage 2 checking
> the application in internal flash, and loads all three programs with the
> J-Link. Slice 6 adds slots A and B in QSPI with recovery, and Slice 7 adds
> TFTP updates of the application. Installing a new boot stage 2 without the
> J-Link isn't scheduled. See
> [PLAN.md](../PLAN.md#slice-4-week-of-dec-14-signed-boot).

## Slots A and B

A and B aren't separate programs. They're two storage slots in QSPI flash, and
each holds a signed copy of the application.

```text
Internal flash                         QSPI flash
+------------------+                   +------------------------+
| Boot stage 1     |                   | Slot A: application v1 |
| Boot stage 2     | <-- reads slots --| Slot B: application v2 |
| Application      | <-- copies the    +------------------------+
| (running copy)   |     chosen one
+------------------+
```

Both versions are linked for the same internal flash address, because whichever
one is chosen gets copied there before it runs. An update writes the new version
into the slot not holding the last good image, so a version can end up in either
slot.

## Boot sequence

```text
Reset
  |
Boot stage 1 (changed only with the J-Link)
  |  Check boot stage 2's header and signature
  |  Bad: stop, flash the error LEDs and report the reason
  |
Boot stage 2
  |  Install a pending update, if there is one (see below)
  |  Check the application's signature and version
  |  Bad: restore the last good image, or stop if there is none
  |
Application
  |  Runs its startup checks, then confirms itself as good
```

Each step checks the next one before running it, so trust starts at boot stage
1. Boot stage 1 is protected by flash write-protection, the MPU and readout
protection level 1.

## What gets checked

- **Signature:** proves the image is ours and that no byte has changed.
- **Version:** must not be lower than the stored version counter, so an old
  image with a valid signature is still refused. The counter is kept outside
  QSPI, because QSPI is easier to rewrite. In this demo it is in internal
  flash sector 3, which the J-Link can erase: a weakness kept on purpose,
  explained with what production should do in [Version
  counter](system_threat_model.md#10-version-counter).

## Boot time

The stages run on the 16 MHz internal oscillator that reset leaves on, and
the signature check hashes the whole image with SHA-512 before checking the
Ed25519 signature. Hashing is most of the boot time, and it grows with the
application's size. The compiler's optimization level made the biggest
difference, so the stages build at `-O2`, while the application stays at
CubeMX's `-Og`.

Measured on Dec 13, 2026 with `tools/debug/boot_time.sh`, from reset until
boot stage 2 jumps to the application. The application image was 131,920 bytes
and the boot stage 2 image 16,620 bytes:

| Optimization | Up to boot stage 2's check | Boot stage 2's check | Reset to application |
| ------------ | --------------------- | --------------- | -------------------- |
| `-Og`        | 1.30 s                | 5.01 s          | 6.31 s               |
| `-O2`        | 0.53 s                | 2.25 s          | 2.78 s               |

"Up to boot stage 2's check" is mostly boot stage 1 checking boot stage 2.

`-O2` speeds up both parts of a check:

| Part of a check | `-Og` | `-O2` |
| --------------- | ----- | ----- |
| SHA-512, per byte | 516 cycles | 239 cycles |
| Ed25519 signature check, once per image | 0.76 s | 0.28 s |

Estimated boot times for larger applications follow from those two rows,
with the same boot stage 2. They are worked out, not measured:

| Application image | `-Og` | `-O2` |
| ----------------- | ----- | ----- |
| 131,920 bytes (Dec 13, measured) | 6.3 s | 2.8 s |
| 256 KB | 10.5 s | 4.7 s |
| 512 KB | 19.0 s | 8.7 s |
| 768 KB (the whole application region) | 27.4 s | 12.6 s |

Turning on the caches would hardly help: at 16 MHz the flash needs no wait
states, so it already keeps up with the CPU. A faster boot would need a
faster clock in the stages, and boot stage 2 would then have to switch back to
the internal oscillator before the jump, because the application's clock
setup expects to start from it.

## Where the images live

| Location            | Contents                           |
| ------------------- | ---------------------------------- |
| Internal flash      | Boot stage 1, boot stage 2, running application |
| QSPI flash (16 MB)  | Slot A, slot B, update metadata    |

The application always runs from internal flash.

## Updates and recovery

1. The Pi sends a new signed image over TFTP, and the application writes it to a
   free QSPI slot. See
   [peripheral_ETH.md](peripheral_ETH.md#loading-firmware-images-with-tftp).
2. Boot stage 2 verifies it, copies it to internal flash and verifies the copy.
3. The new application starts and has to confirm itself as good.
4. If it does, the update is kept and the version counter goes up.
5. If it resets without confirming, for example from a crash or a watchdog
   timeout, boot stage 2 restores the last good image from the other slot.

Steps 2 to 5 work since Dec 14, 2026. Until TFTP arrives in Slice 7,
`tools/debug/slots.sh` loads the images into the slots through the J-Link,
and marks them pending.

### What boot stage 2 does at each boot

Boot stage 2 reads the [update metadata](system_memory.md#the-update-metadata)
and follows the rules in `boot/src/boot_update.c`, which have host tests:

1. **Install** a pending slot, and put it on trial.
2. With nothing pending, **roll back** a trial the application never
   confirmed: install the good slot over it. The trial image ran on the
   previous boot, and the application would have cleared the trial if it
   had confirmed.
3. Check the image in internal flash. If it's refused, **restore** the good
   slot.
4. Start the application.

A rollback or restore needs a good slot, one the application confirmed.
Without one, boot stage 2 runs what internal flash holds, if it passes. The
action taken is word 9 of `stage2_report`; see [Reading a failed
boot](../tools/debug/README.md#reading-a-failed-boot).

### Installing an update

Each install, whether of a pending slot, a rollback or a restore, goes
through `boot_install()` in `boot/src/boot_install.c`:

1. Checks the image where it lies in QSPI, with the same rules as the
   running copy: signature, load address and the version counter. A refused
   image leaves internal flash untouched.
2. Erases only the internal sectors the image needs, from sector 5, with
   `boot/src/boot_flash_hw.c`. Sectors 0 to 4, the stages and the version
   counter, are never touched.
3. Copies the image word by word.
4. Checks the copy where it will run, because QSPI could change between the
   two reads, and the copy itself could fail.

Then boot stage 2 writes the metadata, if it changed: after an install
nothing is pending and, if it worked, the slot is on trial. After a
rollback or restore nothing is on trial. A refused pending image only loses
its pending mark, and boot stage 2 checks and starts the image already in
internal flash, as on any boot.

### The confirm step

The application confirms an update once it has run for 5 seconds: the
scheduler, the network stack and the heartbeat are up, and nothing has
faulted. `app/src/update_confirm.c` then makes the trial slot the good
slot, using the same QSPI driver and metadata code as boot stage 2. On a
boot with nothing on trial it only reads the metadata, so the QSPI flash
isn't erased at every boot. Any reset before the confirm rolls the update
back.

Since Dec 16, a build that crashes or hangs resets by itself: the fault
handlers reset the board after saving the fault, and the independent
watchdog resets it after a hang. The rollback then follows with no button
press. Tested on the board on Dec 16, 2026, with an `MPU_TEST=1` build
pending in slot B; see
[core_independent_watchdog.md](core_independent_watchdog.md#tests).

The version counter isn't raised while a slot is on trial, so the previous
image can still be restored. After the confirm, the next boot raises it to
the new version.

`make APP_CONFIRM=0` builds an image that never confirms, for the recovery
test.

### What happens when it goes wrong

| What fails | Result |
| ---------- | ------ |
| The slot's image is refused | The old image runs; `install` is 1 |
| Power is cut during the erase or the copy | The update is still pending, and the next boot installs it again |
| Erasing, programming or the copy's check fails | Internal flash holds no good image, so boot stage 2 restores the good slot |
| The new application never confirms | The next boot rolls back to the good slot |
| The image in internal flash is damaged | Boot stage 2 restores the good slot |
| The good slot's image is refused too | Boot stage 2 runs what internal flash holds, if it passes, or stops |

### Tested on the board

On Dec 14, 2026, starting with version 2 good in slot B and the counter at
2:

| Test | What boot stage 2 did | Result |
| ---- | --------------------- | ------ |
| Version 3 pending in slot A | Installed it (action 1) | Version 3 ran and confirmed after 5 s: good A. The next boot raised the counter to 3 |
| Version 4, built with `APP_CONFIRM=0`, pending in slot B | Installed it (action 1) | Version 4 ran, but didn't confirm; the counter stayed at 3 |
| Reset after that | Rolled back (action 2) | Version 3 from slot A ran again, with nothing on trial |
| Sector 5 erased with the J-Link | Restored the good slot (action 3) | Version 3 from slot A ran again |
| Metadata cleared, then version 3 with one byte changed loaded into internal flash | Refused it (result 6, bad signature); no good slot, so no restore (action 0) | Stopped, with the LEDs alternating |
| Dec 16: an `MPU_TEST=1` build pending in slot B, with good A | Installed it, then rolled back (action 2) after the crash | The build faulted about 1 s in, the fault handler reset the board, and slot A ran again with no button press. See [core_independent_watchdog.md](core_independent_watchdog.md#tests) |

An install of the 131,936-byte application took 7.0 s from reset to the
jump, against 2.8 s for a normal boot: the image is checked twice, and the
erase and copy take the rest. A rollback or restore is the same install,
so it should take about as long; that wasn't timed.

## Boot state LEDs

The red and green LEDs show where the boot is and which slot is running, so
the result of an update can be seen on video without a debugger. Decided Dec
3, 2026.

The LEDs are on `PI3` (D7, red) and `PI2` (D8, green), each through a series
resistor. See [Pin assignments](../PLAN.md#pin-assignments). They're set in the
CubeMX project, and wired since Dec 13, 2026. They show only the boot state; the
link's inputs and outputs are on the CAN module.

| State | Red | Green | Driven by |
| ----- | --- | ----- | --------- |
| In the bootloader | Flashing | Flashing, together with red | Boot stage 2 |
| Bootloader error: no valid image, or a check failed | Flashing | Flashing, opposite to red | Boot stage 1 or boot stage 2 |
| Application from slot A running | Off | On | Application |
| Application from slot B running | On | Off | Application |
| Application flashed straight to internal flash with `make flash`, not installed from a slot, running | On | On | Application |

- **Together means at the same instant.** Both pins are on port I, so the
  bootloader switches them with a single register write.
- **The bootloader is normally too quick to see.** With a valid image it jumps
  to the application within milliseconds. For a demo it can stay, flashing,
  either for `BOOT_HOLD_MS` milliseconds, a bootloader build flag that defaults
  to 0 and must be 0 in release builds, or for as long as the blue button B1 is
  held at reset. A hold only delays the jump: the image is still verified.
- **The application works out its slot itself.** Every image is linked for
  the same internal flash address (see [Slots A and B](#slots-a-and-b)), so
  the image doesn't say which slot it came from. Its signature does: it
  differs for every image. `app/src/slot_leds.c` compares the running
  image's header and signature with each slot's, using
  `boot/src/boot_slot.c`, and lights the LED of the slot that matches. That
  holds after an install, a rollback or a restore, and needs nothing passed
  from boot stage 2.
- **Both on solid** means the running image is in neither slot, as after
  `make flash` of a new build. That's normal while developing.
- **LD1 stays the heartbeat.** With a slot LED lit solid, LD1 blinking at 1 Hz
  is the only sign the application is still running.
- **Both off** means the boot stopped before either the bootloader or the
  application set them, for example in a fault before the LEDs were set up.

**How it's built** (Dec 13, 2026). `boot/src/boot_leds.c`, shared by both
stages, drives the pins with plain register writes and flashes them from a
1 ms SysTick interrupt: 250 ms on, 250 ms off. The interrupt keeps them
flashing during boot stage 2's 2.8 s signature check, which a polling loop
couldn't.

- Boot stage 1 leaves the LEDs off on a good boot, and flashes them alternately
  on an error. Its own check takes about 0.5 s, so both LEDs stay off for
  that long after reset.
- Boot stage 2 flashes them together from its first line, through the check and
  any hold, then stops SysTick and turns them off before the jump. On an
  error it flashes them alternately.
- The hold runs after the check: `make BOOT_HOLD_MS=3000 flash-boot` adds
  3 s, and B1 adds as long as it's held. Holding B1 from reset keeps the
  board in boot stage 2 until it's released.
- The application sets the slot LEDs in `main()`, right after CubeMX's
  peripheral setup and before the scheduler starts. Finding the slot reads
  84 bytes from each slot, which takes well under a millisecond.

Checked on the board, first by reading `GPIOI_ODR` with the J-Link: both
off in boot stage 1, both on together in boot stage 2, green alone in the
application, and red and green alternating with a tampered application.
Then with the LEDs wired: both flash, then green stays on, and holding B1
at reset keeps them flashing until it's let go.

The slot LEDs were checked on Dec 14, 2026, reading `GPIOI_ODR` and the
application's `slot_leds_slot` with the J-Link: green alone for version 3
installed from slot A, red alone for version 4 installed from slot B, both
for a version 4 build flashed straight to internal flash, and red alone
again after boot stage 2 restored slot B over that build.

Expected results in the boot demos, starting with v1 in slot A:

| Demo step | Expected result |
| --------- | --------------- |
| v1 running | Green on |
| v2 built never to confirm itself, installed in slot B, then reset | Red on briefly, then back to green after the next reset |
| Good v2 installed in slot B | Red on |
| Tampered image | Refused, the LED doesn't change |
| Old signed v1, after v2 is confirmed | Refused by the version check, red stays on |
| No valid image in either slot | Both flashing, opposite to each other |
| Reset with B1 held | Both flashing together until B1 is released, then the slot's colour |
