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

## Stage 2 refuses every application as too old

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
