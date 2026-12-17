# Known Issues

Behavior that looks like a bug but has a known cause, and how to work around
it. Check here first when something stops working without a code change.

Each entry has the same fields:

- **Seen:** when it was first noticed.
- **Symptom:** what you see.
- **Cause:** why it happens, as far as it's known.
- **Workaround:** what to do about it.
- **Status:** open, fixed, or won't fix, and whose code it's in.

Work still to be done goes in [TODO.md](../TODO.md), not here.

## J-Link virtual COM port goes silent after the PC suspends

- **Seen:** Nov 29, 2026
- **Symptom:** No output on `/dev/ttyACM0`, not even the boot line after a
  reset. The port still exists, nothing else has it open, and flashing and
  SystemView still work over the same USB cable. The firmware is running
  normally, and USART1 is transmitting.
- **Cause:** On resume from suspend, the PC resets every USB device. The
  kernel log shows lines like `usb 1-2.3: reset full-speed USB device`. The
  J-Link OB firmware's virtual COM port doesn't recover from the reset, though
  its debug interface does.
- **Workaround:** Make the J-Link reconnect with `usbreset 1366:0105`. It
  needs no sudo, and the board keeps power. Or unplug and replug the USB cable
  at CN14. Then reopen `screen /dev/ttyACM0 115200`.
- **Status:** Open. It's in SEGGER's J-Link OB firmware, not in this project.

## CAN frames never acknowledged, last error "bit dominant"

- **Seen:** Nov 29, 2026
- **Symptom:** Every CAN frame goes unacknowledged. CAN1's last error code is
  "bit dominant", and driving CAN TX low by hand leaves CAN RX high. (CAN1 was
  on `PB9` TX and `PB8` RX then; it's on `PA12` and `PA11` since Dec 2.)
- **Cause:** A jumper on the Waveshare transceiver board's can1 header. That
  header is the bus connection (CANH and CANL), not a termination jumper, so
  the jumper shorted the bus. The transceiver can't drive a dominant level
  into a short, so its receiver always reads recessive.
- **Workaround:** Remove the jumper. The board's 120 ohm terminator, R2, is
  soldered across the bus permanently and needs no jumper. With the power off,
  CANH to CANL should measure about 60 ohm; close to 0 ohm means a short.
- **Status:** Fixed. A wiring mistake, not a bug. See
  [Transceiver](peripheral_CAN.md#transceiver).

## CANopen coupler ignores outputs and sends no inputs

- **Seen:** Nov 29, 2026
- **Symptom:** The BK5120 is operational and acknowledges every frame, but
  the output LEDs don't change, reading `0x6200` sub-index 1 back gives `0x00`,
  and nothing arrives on `0x184`.
- **Cause:** This coupler's PDOs are saved as synchronous (transmission type
  1 in `0x1400` and `0x1800` sub-index 2). It applies outputs and sends its
  inputs only when a SYNC arrives on `0x080`.
- **Workaround:** Send a SYNC (ID `0x080`, no data) after the output frames,
  as the smoke test does. Or set the transmission types to 255 over SDO. See
  [CANopen
  module](peripheral_CAN.md#frames-to-expect-at-node-id-4).
- **Status:** Open until Slice 5 decides between SYNC and event-driven PDOs.
  It's a setting in the coupler, not a bug.

## CANopen coupler answers an NMT reset only after about 3.8 s

- **Seen:** Nov 29, 2026
- **Symptom:** After NMT reset communication, no boot-up frame arrives within
  2 s. It does arrive later.
- **Cause:** The BK5120 restarts its terminal bus before it reaches
  pre-operational and sends its boot-up frame. Measured: 3.8 s.
- **Workaround:** Wait at least 5 s for the boot-up frame. The smoke test
  waits 10 s.
- **Status:** Won't fix. It's how the coupler works.

## Status arrives up to 300 ms late over Wi-Fi

- **Seen:** Dec 3, 2026
- **Symptom:** In `kepler-ground watch`, the rx column swings between about
  `+200` and `+800` ms, with some `LATE (network)` lines, and sometimes two or
  three Status packets arrive at the same moment (`+0`). The stm32 column
  stays at `+500`, so the STM32 sends them on time.
- **Cause:** The laptop running the ground station is on Wi-Fi. With Wi-Fi
  power saving on, every other Status was often late, in step with the
  Keep-alive the laptop sends each second, which wakes its radio. Turning
  power saving off (`sudo iw dev <interface> set power_save off`) gave clean
  stretches at 500 ms, but some delays remained, so power saving isn't the
  only cause. Others not yet ruled out: background scans, Bluetooth sharing
  the radio, and a busy channel. NetworkManager also turns power saving back
  on when the Wi-Fi reconnects; check with `iw dev <interface> get
  power_save`.
- **Workaround:** Use a wired link for timing checks and for recording the
  clip: the laptop on a cable to the router, or the Pi on its direct cable.
  Otherwise, read the stm32 column to judge the firmware's timing.
- **Status:** Open. It's in the laptop's Wi-Fi, not in this project.

## HAL RNG polling ignores the RNG error flags

- **Seen:** Dec 7, 2026, reading the HAL source while writing the RNG
  wrapper, not on the board.
- **Symptom:** None you'd see. `HAL_RNG_GenerateRandomNumber()` returns
  `HAL_OK` and a word as soon as the data ready flag is set. It never reads
  the seed error or clock error flags, so a caller polling it isn't told
  about a failed noise source.
- **Cause:** The STM32F7 HAL only reports RNG errors from
  `HAL_RNG_IRQHandler()`, with the RNG interrupt on. Polling mode doesn't
  check them. RM0385 says a word read while a seed error is present must not
  be used.
- **Workaround:** The link doesn't use the HAL to read the RNG. `rng_hw.c`
  reads the status register itself, before and after taking each word, and
  `rng_fill()` throws away everything on an error; see [The
  RNG](link_security.md#the-rng). CubeMX's `MX_RNG_Init()` still turns the
  RNG on.
- **Status:** Worked around in our code. The behaviour is in ST's HAL.

## Boot stage 2 refuses every application as too old

- **Seen:** Dec 13, 2026, before the first boot with the version counter
- **Symptom:** LD1 never blinks after `make flash-boot` and `make flash`.
  `stage2_report`'s first word is `00000008`, `BOOT_IMAGE_TOO_OLD`, and its
  fourth, the counter, is a huge number. Or, after a rollback test, the
  counter is simply higher than the image's version.
- **Cause:** The version counter is the highest version among the records in
  flash sector 3. On a board that ran the application before it moved to
  `0x08040200`, sector 3 still holds old application code, and those words
  read as very high versions. `make flash` and `make flash-boot` never erase
  sector 3, so the counter survives reflashing, as it should.
- **Workaround:** `make counter-reset`. It erases sector 3 and resets the
  board, and the application's version becomes the counter again. Needed
  once per board, and after each rollback test.
- **Status:** Won't fix: it's how the counter works. See [Version
  counter](system_threat_model.md#10-version-counter).

## J-Link reads the QSPI flash as zeros

- **Seen:** Dec 14, 2026
- **Symptom:** `savebin` or `mem32` at `0x90000000` and above returns only
  zeros right after a reset, though `loadbin` and `verifybin` at the same
  addresses work. Erased flash, which should read `FF`, reads `00` too.
- **Cause:** The window at `0x90000000` shows the QSPI flash only while the
  QUADSPI peripheral is in memory-mapped mode, where each read of the
  window becomes a read command on the QSPI pins. That needs three things,
  and a reset clears all of them:
  1. The clocks: `QSPIEN` in `RCC_AHB3ENR` for the peripheral, and the
     clocks of GPIO ports B, D and E.
  2. The six pins in their QSPI alternate function: CLK on `PB2`, NCS on
     `PB6`, and IO0 to IO3 on `PD11`, `PD12`, `PE2` and `PD13`.
  3. `FMODE` = `11` (memory-mapped) in `QUADSPI_CCR`, with the read command
     the chip should get.

  So after a reset nothing drives the flash, and reads of the window
  return zeros. (Zeros are what the J-Link got; what the bus does with the
  peripheral off isn't documented here.) `loadbin` and `verifybin` don't
  read the window: for QSPI the J-Link downloads a flash loader into SRAM
  and runs it on the CPU, and the loader sets up the clocks, pins and
  peripheral itself before it erases, programs or verifies. `savebin` and
  `mem32` are plain memory reads, so they skip the loader.
- **Workaround:** `tools/debug/slots.sh show` lets boot stage 2 set up the
  peripheral, then switches it to memory-mapped mode. See [How `slots.sh
  show` reads the metadata](#how-slotssh-show-reads-the-metadata) below.
- **Status:** Won't fix. It's how the J-Link and the chip work.

### How `slots.sh show` reads the metadata

1. **Stop in boot stage 2 at `boot_meta_load()`.** The script finds its address
   in `build/stage2/kepler_demo_stage2.elf`, sets a breakpoint there, and
   lets the board run. By then boot stage 1 has checked boot stage 2 and
   `qspi_init()` has done steps 1 and 2 above, but boot stage 2 hasn't read or
   written the metadata yet. So the dump shows the metadata as it was at
   reset.
2. **Write `QUADSPI_CCR` (`0xA0001014`) = `0F20256B`,** the value
   `qspi_memory_mapped()` in `boot/src/boot_qspi.c` uses. The driver
   normally leaves the peripheral in indirect mode, where every read is a
   separate command, so the window still reads as zeros until this write.

   | Bits | Field | Value | Meaning |
   | ---- | ----- | ----- | ------- |
   | 27:26 | `FMODE` | `11` | Memory-mapped |
   | 25:24 | `DMODE` | `11` | Data on four lines |
   | 22:18 | `DCYC` | 8 | The dummy cycles the chip needs for this command |
   | 13:12 | `ADSIZE` | `10` | 24-bit address |
   | 11:10 | `ADMODE` | `01` | Address on one line |
   | 9:8 | `IMODE` | `01` | Instruction on one line |
   | 7:0 | `INSTRUCTION` | `6B` | Quad output fast read |

3. **`savebin` both copies.** Each read now reaches the chip as a `6B`
   command.
4. **Let the board run on.** Boot stage 2's next call is an indirect
   `qspi_read()`. Its `idle()` sees `BUSY` set in `QUADSPI_SR`, which
   memory-mapped mode keeps set, so it sets `ABORT` in `QUADSPI_CR` and the
   peripheral goes back to indirect mode. Boot stage 2 works as if the J-Link
   hadn't been there.

Limits of this workaround:

- It needs a boot stage 2 that boot stage 1 accepts. Otherwise the breakpoint is
  never reached, and `WaitHalt` gives up after 10 seconds.
- The `.elf` in `build/stage2/` must match the boot stage 2 on the board, as
  for `tools/debug/boot_time.sh`.
- The board then boots on as normal, so a pending slot is installed right
  after `show`. What `show` prints is the metadata from before the
  install.

Setting up the clocks, pins and peripheral with J-Link `w4` commands would
avoid boot stage 2, but it would copy the driver's setup into a script that
could drift from it.

## J-Link `savebin` reads the wrong number of bytes

- **Seen:** Dec 14, 2026
- **Symptom:** `savebin copy1.bin 0x90200000 20` writes a 32-byte file,
  and `tools/boot/meta.py` calls the copy "not valid" even when the
  record is good.
- **Cause:** J-Link Commander reads `savebin`'s byte count in hex, so `20`
  means 32 bytes. `meta.py` only accepts a record of exactly 20 bytes.
- **Workaround:** Give the count in hex: `14` for one 20-byte record, as
  `tools/debug/slots.sh` does. `mem32` and `mem8` counts are hex too: the
  10-word fault log is `mem32 40024000 A`, and `10` reads 16 words (seen
  Dec 16).
- **Status:** Won't fix. It's how J-Link Commander works.

The first `slots.sh show` ran into this and the zeros above at the same
time. It saved 32 bytes of zeros, and the wrong length hid the fact that
the zeros were wrong too.

## J-Link Commander lets the core run when it disconnects

- **Seen:** Dec 14, 2026
- **Symptom:** A J-Link Commander script that leaves the core halted, for
  example at a breakpoint, finds it running in the next script. Reads that
  depended on the halted state fail: QSPI reads give "Could not read
  memory", because boot stage 2 has run on and turned the peripheral off.
- **Cause:** On `exit`, J-Link Commander disconnects and the core resumes.
  `DHCSR` read `00030003` (halted) at the end of one script, and
  `01010001` (running) at the start of the next, with no `g` in between.
- **Workaround:** Do every read that needs the halted state in one script.
  `tools/debug/slots.sh show --verify` reads both whole slots in the same
  session as the metadata, rather than reading the sizes first and the
  images in a second session.
- **Status:** Won't fix. It's how J-Link Commander works.

## A fault halts only while a J-Link session is connected

- **Seen:** Dec 16, 2026, in watchdog test 3. Corrects an earlier entry,
  which said the J-Link left `C_DEBUGEN` set after flashing until the next
  power cycle.
- **Symptom:** A fault halts the board while J-Link Commander, Ozone or
  another J-Link session is connected. When the session ends, the halted
  board resets about 2 s later, and a fault that repeats at boot becomes a reset
  loop. After `make flash`, a fault resets the board straight away.
- **Cause:** The fault handlers reset the board only when no debugger is
  attached, and test that with `C_DEBUGEN` in `DHCSR`. A J-Link connect sets
  `C_DEBUGEN`, and J-Link Commander clears it again when it exits, even when
  the core is halted. Clearing it releases the halt, so the handler goes on
  past its breakpoint into its loop. `DBG_IWDG_STOP` no longer applies, and
  the watchdog resets the board. A `DHCSR` read always shows `C_DEBUGEN` set,
  because the connect that reads it sets it; that's how the earlier entry
  went wrong.
- **Workaround:** None needed to test the reset without a debugger: flash and
  disconnect, no power cycle. To catch a fault in the debugger, connect
  before it happens and stay connected. To end a reset loop, flash a build
  that doesn't fault.
- **Status:** Won't fix. A debugger that's attached should get the fault.
  See [core_independent_watchdog.md](core_independent_watchdog.md#faults-reset-the-board).

## SystemView times across a reset are too short

- **Seen:** Dec 16, 2026, in watchdog test 4
- **Symptom:** When the board resets while SystemView records, the time
  between the last line before the reset and the first line after it is too
  short. In test 5 of the watchdog tests, the next boot's first line came
  1.2 s after the hang, less than the watchdog's shortest possible timeout,
  1.36 s, before even counting the boot stages. The next boot's first lines
  also show the last thread that ran before the reset as their context.
- **Cause:** Most likely, SystemView rebuilds its time base from the
  target's timestamps when it sees them restart after a reset, and doesn't
  count the time the target spent resetting and booting. It also keeps the
  last thread it saw running until it sees a thread switch. Not confirmed
  from SEGGER's documentation.
- **Workaround:** Measure only within one boot in SystemView. Time resets
  from the boot LEDs, or compare the gaps between the same line in two
  boots, such as two `Reset:` lines, which include the whole cycle.
- **Status:** Won't fix. It's how SystemView shows a target that resets.

