# STM32 Secure Telemetry Link: Plan

**Window:** Nov 2, 2026 to Jan 22, 2027, with the core milestone on Dec 18
(moved from Dec 2 on Nov 26)

**Status:** Slice 1 done; Slice 2 starts Nov 30 (last updated Dec 2, 2026)

**Approach:** minimize effort and maximize demo impact. Anything that doesn't
support the demo video or a stated requirement in the posting is a candidate to
cut.

## Goal

A portfolio project that mirrors the [Kepler Embedded Software
role](https://jobs.lever.co/kepler/accae2f6-7ffe-49a8-a485-ee9c13421c95): an
STM32 "spacecraft" running FreeRTOS with a secure bootloader and an encrypted,
authenticated link to a Linux "ground station", with automated hardware tests
and CI. A small kernel driver and device tree overlay on the Pi are optional.

The build uses the STM32F746G-DISCO board already owned (no TrustZone or
hardware crypto, so crypto runs in software), with the device identity key on
an ATECC608 secure element.

## Architecture

Hardware (power supplies not shown; see [Pin assignments](#pin-assignments)):

```text
+--------------------------------------------------------------------+
|                          Developer laptop                          |
|           Ozone, RTT, SystemView, pytest, Wireshark, SSH           |
+--------------------------------------------------------------------+
         |                                             |
         | USB: J-Link on ST-LINK,                     | Wi-Fi: SSH,
         | virtual COM port (UART)                     | capture files
         |                                             |
+--------+-----------------+                  +--------+-------------+
| STM32F746G-DISCO         |                  | Raspberry Pi 5       |
| "spacecraft"             |     Ethernet     | "ground station"     |
|                          |   encrypted UDP  |                      |
| Cortex-M7, FreeRTOS      |<================>| Raspberry Pi OS      |
| Bootloader, Monocypher   |  + TFTP images,  | Python daemon        |
| 16 MB QSPI flash         |  direct cable,   | Attacker proxy       |
| (update slots A and B)   |    static IPs    | (demos only)         |
+---+--------------+-------+                  +--------+-------------+
    |              |                                   |
    | I2C1         | CAN1 on CN13: PA12 TX, PA11 RX    | I2C (optional)
    |              |                                   |
+---+------+  +----+---------+                   +-----+--------+
| ATECC608 |  | CAN          |                   | I2C IMU      |
| P-256    |  | transceiver  |                   | (optional    |
| identity |  +----+---------+                   | kernel       |
| key      |       |                             | driver)      |
+----------+       |                             +--------------+
                   | CAN bus: CANopen NMT, SDO, heartbeat
                   | 120 ohm termination as required
              +----+---------+
              | CANopen IO   |
              | module       |
              | DI and DO    |
              +--------------+
```

### Pin assignments

CAN1 runs on `PA11` and `PA12`, which reach the micro-USB connector CN13, so a
micro-USB plug cable takes CAN to the transceiver. That leaves the Arduino
header's I2C1 pins, `PB8` and `PB9`, for the ATECC608. Both were tested on
hardware on Dec 2: the CAN smoke test passed through CN13, and the ATECC608
probe read the chip on I2C1. Pins come from the [B-04
schematic](vendors/st_microelectronics/stm32f746g-disco/MB1191_B-04/mb1191-f746ngh6-b04-schematic.pdf),
which matches this board's `MB1191-B-04` sticker, along with UM1907 and CubeMX's
pin data. [system_connections.md](documentation/system_connections.md) traces
every pin net by net.

| Function            | MCU pin | MCU ball | Connector        | Notes                              |
| ------------------- | ------- | -------- | ---------------- | ---------------------------------- |
| CAN1 RX             | PA11    | C15      | CN13 pin 2 (D-)  | Through R132 and U18; see [CAN wiring](#can-wiring) |
| CAN1 TX             | PA12    | B15      | CN13 pin 3 (D+)  | Through R125 and U18               |
| ATECC608 SCL (I2C1) | PB8     | A7       | CN7 pin 10 (D15) | 2.7 kohm on-board pull-up (R54)    |
| ATECC608 SDA (I2C1) | PB9     | B4       | CN7 pin 9 (D14)  | 2.7 kohm on-board pull-up (R46)    |
| Red LED             | PI3     | C13      | CN4 pin 8 (D7)   | Series resistor; boot state only   |
| Green LED           | PI2     | C14      | CN7 pin 1 (D8)   | Series resistor; boot state only   |
| LD1, on-board green | PI1     | D14      | CN7 pin 6 (D13)  | Active high; for the first blink test |
| User button B1 (blue) | PI11  | F3       | None (on-board)  | Active high, with an on-board pull-down; held at reset, keeps the bootloader running |
| UART TX (USART1)    | PA9     | E15      | None (ST-LINK)   | Virtual COM port                   |
| UART RX (USART1)    | PB7     | B5       | None (ST-LINK)   | Virtual COM port                   |
| 25 MHz clock (HSE)  | PH0     | G1       | None (on-board)  | From X2, in bypass mode            |
| 3.3 V, GND          | -       | -        | CN6 pins 4, 6    | To the breadboard rails, which feed the ATECC608 breakout and the transceiver |

Constraints on these pins:

- `PB8` and `PB9` also go to the camera connector and CN2 (the I2C extension
  connector), so keep both empty, or whatever is plugged in shares the
  ATECC608's bus.
- **Never plug a USB cable into CN13.** It carries CAN now. Keep USB_OTG_FS
  disabled in CubeMX, because it uses the same pins.
- The transceiver must use 3.3 V logic, because its RXD output drives
  `PA11`. The owned transceiver is a [Waveshare SN65HVD230 CAN
  Board](https://www.waveshare.com/sn65hvd230-can-board.htm), which runs from
  3.3 V, so it's safe. See
  [Transceiver](documentation/peripheral_CAN.md#transceiver).

### CAN wiring

A micro-USB plug cable, made from a cut USB cable, goes from CN13 to the
transceiver's P1 header:

| Micro-USB pin | Wire color | Connects to |
| ------------- | ---------- | ----------- |
| 1, VBUS       | -          | Not connected |
| 2, D- (`PA11`) | White     | Transceiver P1 pin 2, CAN_RX |
| 3, D+ (`PA12`) | Green     | Transceiver P1 pin 1, CAN_TX |
| 4, ID         | -          | Not connected |
| 5, GND        | -          | Not needed; GND comes from the breadboard rail |

The transceiver's 3.3 V (P1 pin 4) and GND (P1 pin 3) come from the
breadboard's 3.3 V and GND rails, which also feed the ATECC608 breakout. Label
CN13 as CAN on the board, so nobody plugs a USB cable into it.

On the DISCO, the lines pass U18, an EMIF02-USB03F2 USB filter (B-04
schematic, page 9; ST datasheet DocID10740 Rev 6). Checked Dec 2, it doesn't
affect CAN:

- Its 33 ohm series resistors are bypassed by 0 ohm resistors R132 (D-) and
  R125 (D+), so U18 only loads the lines.
- Its ESD diodes go to GND only, with a breakdown of at least 14 V and at most
  0.2 uA of leakage at 3 V. None go to VBUS, so 3.3 V on the lines doesn't
  feed the unpowered VBUS net.
- Its 1.3 kohm pull-up (`Pup`) and 17 and 15 kohm pull-downs (`Pd1`, `Pd2`)
  hang off pins left unconnected on the board, so they do nothing.
- It adds at most 20 pF per line, which is negligible at 500 kbit/s.
- `PA11` and `PA12` connect only to CN13 and U18.

### ATECC608 wiring

The breakout is an Adafruit #4314 with an ATECC608B, as printed on its PCB. The
chip reports revision `00 00 60 03`.

| Breakout | Connects to |
| -------- | ----------- |
| SDA      | CN7 pin 9, Arduino D14 (`PB9`) |
| SCL      | CN7 pin 10, Arduino D15 (`PB8`) |
| GND      | Breadboard GND rail |
| 3.3 V    | Breadboard 3.3 V rail |

- **STEMMA QT sockets:** leave them empty while the breakout is on the header.
  They carry the same I2C lines.
- **Pull-ups:** the DISCO's 2.7 kohm pull-ups (R54 on SCL, R46 on SDA) are in
  parallel with the breakout's 10 kohm (R5 on SCL, R4 on SDA), which gives
  about 2.1 kohm on each line. No resistors need adding.
- **Bus speed: 100 kHz (Standard Mode).** At 100 kHz, the wake-up sequence is
  simple: addressing `0x00` holds SDA low for about 80 us, past the 60 us the
  chip needs. 400 kHz gains little, because the ATECC608's own computation
  takes far longer than the transfers. The 2.1 kohm pull-ups would allow it.
- **CubeMX:** I2C1 in Standard Mode at 100 kHz, Rise Time 300 ns (Timing
  `0x10E06996`), analog filter on, digital filter 0. `PB8` and `PB9` are
  Alternate Function Open Drain with no pull, Maximum output speed Low, and
  user labels `I2C1_SCL` and `I2C1_SDA`. The Rise Time matches the fast edges
  of the 2.1 kohm pull-ups; a larger value would make the clock run faster
  than 100 kHz.
- **Probe:** `make flash ATECC_PROBE=1` wakes the chip, reads
  its revision and puts it back to sleep, without writing anything. Passed
  Dec 2. See [app/inc/atecc_probe.h](app/inc/atecc_probe.h).

### Fallback wiring

If CN13 can't carry CAN, CAN1 goes back to `PB8` and `PB9` on the Arduino
header, and the ATECC608 moves to I2C3: SCL on `PA8` (CN7 pin 3, D10) and SDA
on `PC9`. `PC9` only reaches the microSD slot, as the card's `DAT1` line, so a
Saiko Systems ST-SD-uSDv2.0 adapter (owned) plugs into the slot and brings it
out on its header J2, pin 1. Its manual is in
[`vendors/saiko_systems_ltd/`](vendors/saiko_systems_ltd/ST-SD-USDV2.0_cea6be.pdf),
with the schematic on PDF page 9.

- Check J2 pin 1 to the slot's `DAT1` with a continuity meter first.
- Check that CN7 pin 3 is `PA8`. Schematic page 8 labels it `PI0`, while the
  net labels on page 3 put `PA8` there.
- Pull-ups would be the breakout's 10 kohm, plus the DISCO's 47 kohm on `PC9`
  (page 5), so about 8.2 kohm on SDA and 10 kohm on SCL. Set Rise Time to
  1000 ns in CubeMX.
- Leave SDMMC1 off, and take 3.3 V from CN6, not J2 pin 5.

Other CAN pins on this chip, and why they aren't used:

| CAN pins               | Connected to on this board      | Why not                                 |
| ---------------------- | ------------------------------- | --------------------------------------- |
| CAN1: PB8, PB9         | Arduino header CN7, CN2, camera | Given to I2C1 for the ATECC608; the fallback for CAN |
| CAN1: PD0, PD1         | SDRAM data lines                | No header access                        |
| CAN1: PI9, PH13        | LCD VSYNC, camera power enable  | Used by on-board parts; no header pins  |
| CAN2: PB5, PB6         | USB HS PHY, QSPI chip select    | PB6 is needed for QSPI                  |
| CAN2: PB12, PB13       | USB HS PHY                      | PHY shares the lines; no header access  |

Data flow: CANopen IO module -> CAN -> STM32 -> encrypted Ethernet -> daemon on
the Pi 5.

Demo: flip an input on the CANopen module and see the state change at the
ground station. A ground-station command sets a module output over the link,
so a replayed command is visibly rejected.

Crypto:

- **Boot signing:** Ed25519, with the private key kept off the board.
- **Session keys:** ephemeral X25519.
- **Traffic:** ChaCha20-Poly1305.
- **Device identity:** P-256, with the key on the ATECC608. The Pi verifies it
  in Python.
- **Ground station identity:** Ed25519 in software on the Pi. The STM32 verifies
  it with Monocypher, so the STM32 needs no P-256 code of its own.

Interfaces shown:

| Interface | Where                                          |
| --------- | ---------------------------------------------- |
| CAN       | STM32 to the CANopen module                    |
| QSPI      | STM32 to on-board flash, for the update slots  |
| I2C       | STM32 to the ATECC608; Pi to the IMU (optional driver) |
| UART      | STM32 console, via the ST-LINK virtual COM port |

## Ground station daemon

One Python program on the Pi 5 that holds the keys, prints the stream and
takes commands. There is no GUI. The Slice 2 version, in `ground_station/`,
uses the standard library and threads; `cryptography` joins it in Slice 3. A
`kepler-ground` command line talks to the running daemon over a local socket.

Terminal stream:

```text
12:04:31.500 seq=1042 age=8ms   DI 0-7: 1 0 0 1 0 0 0 0  DO 0-3: 0 1 0 0  module=OK
12:04:33.502 seq=1046 STALE age=1502ms  (2 frames missed)  link=DOWN
```

Soft realtime rules, checked by the hardware tests:

- **Period:** the STM32 sends a state frame every 500 ms, with a sequence number
  and its own timestamp. It polls the module faster, about every 100 ms.
- **Late:** a frame is flagged after 750 ms.
- **Stale:** after 1.5 s, the display says STALE rather than showing old values
  as current.

Link and commands:

- **Transport:** UDP, because only the newest state frame matters and TCP would
  retransmit old ones after a dropout.
- **Commands:** typed as `set DO2 1`. They set a state rather than toggling, and
  carry a command ID that the STM32 acknowledges, so a lost command can be
  retried safely.
- **Firmware updates (Slice 7):** the daemon sends an authenticated
  `update` command over the encrypted link, which turns on the STM32's TFTP
  server. The Pi then sends the signed image with `tftp put`. The STM32 writes
  it to the inactive QSPI slot, turns TFTP off again and restarts into the
  bootloader, which verifies and installs it. See
  [peripheral_ETH.md](documentation/peripheral_ETH.md#loading-firmware-images-with-tftp).

The CANopen module and the outputs' behavior on link loss are still open; see
[TODO.md](TODO.md#hardware).

## Status at a glance

| Order | Slice | Planned week     | Focus                                   | Working days | Status      |
| ----- | ----- | ---------------- | --------------------------------------- | ------------ | ----------- |
| -     | -     | Nov 2 to Nov 6   | CubeMX configuration, MPU, design docs  | -            | Done        |
| -     | 1     | Nov 26           | Bring-up and CAN smoke test             | 2            | Done        |
| -     | 2     | Nov 30           | Unencrypted end-to-end                  | 3            | In progress |
| -     | 3     | Dec 7            | Secure link and link attacks            | 3 to 4       | In progress |
| 1     | 4     | Dec 14           | Signed boot; **core milestone Dec 18**  | 4            | In progress |
| 2     | 6     | Jan 4            | QSPI A/B slots and recovery             | 3            | In progress |
| 3     | 7     | Jan 11           | Firmware updates over TFTP              | 1.5          | In progress |
| 4     | 8     | Jan 11           | ATECC608 device identity                | 2            | Not started |
| 5     | 9     | Jan 18           | Build demo video, docs and video        | 2, plus the deferred Slice 3 items | Not started |
| 6     | 5     | Dec 21           | CANopen monitoring                      | 2            | Not started |
| -     | -     | Dec 28           | Off or catch-up                         | -            | -           |

**Order changed on Dec 11.** The Order column is the sequence from here on:
signed boot, then the QSPI A/B slots, firmware updates over TFTP and the
ATECC608 device identity, then the demo video, then CANopen monitoring. The
planned weeks are the original schedule and haven't been redone; the slices
keep their numbers so links to them still work.

- TFTP comes before the ATECC608 because it needs Slice 6's slots and
  bootloader install, and finishes the update chain while that code is
  fresh. The ATECC608 only changes who signs the handshake, so it doesn't
  depend on the others, and its permanent key lock can't hold them up.
- The ATECC608 refusing to give up its key is Slice 8's last item, recorded
  as a clip there.
- The Build demo video step takes the Slice 3 items deferred on Dec 11: the
  attacker tool, the link attack demos and GitHub Actions.
- Slice 5 comes after the video. Slice 2 stays open for its last item.

## Ground rules

- **Never set readout protection (RDP) to level 2.** It is irreversible and
  bricks debug access for good. Level 1 is the highest level to use.
- Keep the test board at RDP level 0. At level 1, flash is locked once a
  debugger connects, which breaks J-Link flashing and probably RTT. Going back
  to level 0 mass-erases the flash, so test level 1 manually as a separate step.

## Materials

### Core hardware (STM32F746G-DISCO already owned)

- [x] STM32F746G-DISCO board (owned): Cortex-M7 at 216 MHz, 1 MB flash, 16 MB
  QSPI flash, Ethernet, 4.3" touch screen. No TrustZone and no hardware
  crypto.
- [x] Type-A to mini-B USB cable for the board's ST-LINK port (CN14).
- [x] Ethernet cable, connecting the Pi 5 and the STM32 directly with static
      IPs.
- [x] Raspberry Pi 5 (owned): the "ground station", running Raspberry Pi OS.
- [x] microSD card and power supply for the Pi 5.
- [x] Reflash the on-board ST-LINK with SEGGER's J-Link firmware, for flashing,
      RTT and SystemView over one USB cable. Done Nov 4: it shows as `J-Link
      STLink` (firmware V21), and J-Link Commander connects over SWD and
      identifies the Cortex-M7. Since tested: flashing (Nov 26), SystemView
      over RTT and the virtual COM port, board to PC (both Nov 27). The J-Link
      Base (owned) isn't needed.
- [x] At least two ATECC608 secure-element breakouts on I2C (Adafruit #4314 or
  SparkFun Qwiic ATECC608A). Supports P-256 only. Locking is permanent, so a
  configuration mistake can use up a chip. Two Adafruit #4314 (ATECC608B),
  with STEMMA QT cables, arrived by Dec 2: one wired to I2C1, one kept as a
  spare, off the bus.
- [x] Saiko Systems ST-SD-uSDv2.0 SD-to-microSD adapter (Digi-Key
  3457-ST-SD-USDV2.0-ND), plus a 10-pin 0.1" header for its J2. Arrived by
  Dec 2. Only needed for the [fallback wiring](#fallback-wiring) now.
- [x] Micro-USB plug cable for CAN on CN13, made from a cut USB cable. See
  [CAN wiring](#can-wiring).
- [x] Breadboard, male-to-male and male-to-female jumper wires, 4.7 kohm
  pull-up resistors.
- [x] I2C IMU (owned), wired to the Pi 5 only for the optional kernel driver.
      3.3 V logic only.
- [x] One red LED, one green LED and two series resistors, to show which
      firmware version is running. They use two spare general-purpose outputs,
      PI3 (D7) and PI2 (D8).
- [x] A cheap logic analyzer (8-channel Saleae clone).
- [x] CAN transceivers and CANopen IO module (owned). The transceiver is a
      Waveshare SN65HVD230 CAN Board: 3.3 V logic, confirmed from its
      schematic on Nov 28, with a 120 ohm terminator on the board. The module
      is a Beckhoff BK5120 coupler with 6 digital inputs, 6 digital outputs
      and 2 analog outputs, set to node ID 4 at 500 kbit/s. Powered from
      24 V DC and working on the bus since Nov 29; see [Smoke
      test](documentation/peripheral_CAN.md#smoke-test). CAN1 is on CN7 pins
      9 and 10; see [Pin
      assignments](#pin-assignments) and [CANopen
      module](documentation/peripheral_CAN.md#canopen-module).

### Software and tools (all free)

- VS Code as the main editor, with GNU Make, Ubuntu's `gcc-arm-none-eabi`
  compiler, and STM32CubeMX for pin, clock and code generation.
- `tools/embedded_dev_tooling` (Git submodule, private repo) installs and pins
  the compiler, CubeMX and SEGGER tools with `toolchain.sh`. Tools are found
  through `PATH`, so the firmware build must not depend on files inside the
  submodule.
- ST's F746G-DISCO examples and BSP as the starting point for Ethernet with lwIP
  and for QSPI.
- SEGGER J-Link Software Pack, Ozone debugger, RTT for logging, and
  SystemView for RTOS tracing.
- FreeRTOS (via STM32Cube or standalone), lwIP for Ethernet, Monocypher as the
  only STM32 crypto library, CryptoAuthLib for the ATECC608, and a small custom
  bootloader.
- Raspberry Pi OS for the ground station, plus kernel headers for the optional
  driver.
- Unity (in use since Dec 2), pytest, GitHub Actions.
- Python with the `cryptography` library for signing tools and the daemon.
- Wireshark for inspecting the Ethernet link.

### Build layout

Our makefiles build everything. CubeMX's generated Makefile in
`kepler_demo_stm32f746g-disco/` is never run by us: `mk/cube.mk` includes it to
read its file lists and chip flags, so regenerating can't undo our build
settings. See [build_system.md](documentation/build_system.md). Signing is
planned; the bootloader stages' makefiles exist since Dec 11, the rest since
Nov 27.

```text
Makefile          # make, make flash, make flash-boot, make size, make clean
mk/cube.mk        # reads the generated Makefile's files and flags
mk/common.mk      # shared compiler flags and rules
mk/layout.mk      # where each program sits in internal flash
mk/stage.mk       # what both bootloader stages build alike
app/Makefile      # the application
stage1/Makefile   # the bootloader stages
stage2/Makefile
boot/             # code both stages share
kepler_demo_stm32f746g-disco/
                  # CubeMX output: HAL, startup code, generated Makefile
vendors/          # third-party source kept in this repo, including RTT
tools/debug/      # flash script and Ozone project
```

See [system_boot.md](documentation/system_boot.md) for what the three programs
do.

## How the schedule works

The work is split into seven slices. Each slice builds one feature all the way
through, and ends with something that works, its tests, and a recorded video
clip. The final video is assembled from those clips.

Slices are sized in working days, and each gets a calendar week, so a week with
only two or three working days doesn't break the plan. The estimates add up to
about 22 working days, at roughly 3 to 4 days a week.

Rules:

- **Finish each slice before starting the next.** A half-done slice has no demo
  value.
- **Record the clip on the day a slice works,** while the setup is still on the
  bench.
- **When a week runs short, push the remaining slices back.** Don't squeeze two
  slices into one week.
- **After a gap of more than a week, re-plan** and add a change log entry.
- **Apply once the core milestone is reached** (Dec 18), rather than waiting for
  the end date. The later slices improve the demo and can be mentioned as work
  in progress.

## Done so far (Nov 2 to Nov 6)

- [x] Reflash the on-board ST-LINK with J-Link firmware. Done Nov 4: J-Link
      Commander connects over SWD. Flashing, RTT, SystemView and the virtual
      COM port were tested later, on Nov 26 and 27.
- [x] Set up the Git repo and the `embedded_dev_tooling` submodule.
- [x] Check on paper that the CAN pins are reachable and whether they clash with
      I2C. They are reachable and they do clash; see [Pin
      assignments](#pin-assignments). LED pins chosen.
- [x] Do the hardware setup in CubeMX and generate the code. Done Nov 4 to 6: it
      builds with no warnings, but hasn't run on the board. Settings are in
      [core_cortexM7.md](documentation/core_cortexM7.md),
      [core_NVIC.md](documentation/core_NVIC.md),
      [core_oscillators.md](documentation/core_oscillators.md),
      [middleware_RTOS.md](documentation/middleware_RTOS.md),
      [middleware_LWIP.md](documentation/middleware_LWIP.md),
      [peripheral_CAN.md](documentation/peripheral_CAN.md),
      [peripheral_ETH.md](documentation/peripheral_ETH.md),
      [peripheral_QSPI.md](documentation/peripheral_QSPI.md),
      [peripheral_UART.md](documentation/peripheral_UART.md) and
      [peripheral_GPIO.md](documentation/peripheral_GPIO.md).
- [x] Set up the MPU. Done Nov 6: regions 1 to 6 in CubeMX, and the MemManage
      and HardFault handlers save the fault registers. See
      [MPU](documentation/core_cortexM7.md#mpu). The violation tests are in
      Slice 1.

## Slice 1 (week of Nov 26): Bring-up and CAN Smoke Test

**Estimate:** 2 working days. **Status:** Done (Nov 26 to Nov 29)

**Done when:** the board runs our code, and you know whether CAN works.

- [x] Order at least two ATECC608 breakouts and the ST-SD-uSDv2.0 adapter
      (Nov 26), the parts still unticked under [Materials](#materials). They're
      needed in Slice 8, and shipping is the biggest schedule risk. Ordered
      from Digi-Key by Nov 29.
- [x] Decide how the ATECC608 connects. Decided Nov 26: I2C3 on `PA8` and
      `PC9`, through the microSD adapter. Changed Dec 2 to I2C1 on `PB8` and
      `PB9`, with CAN moved to CN13. See [ATECC608
      wiring](#atecc608-wiring).
- [x] Make the two remaining code fixes in [TODO.md](TODO.md#finish-the-setup):
      the FreeRTOS hook bodies and the `EthIf` stack. Done Nov 26.
- [x] Confirm the tools with `toolchain.sh verify`. Done Nov 26: every tool in
      `stm32.conf` matches.
- [x] Flash with `flash.jlink` and check that LD1 blinks at 1 Hz. Done Nov 26:
      the script works and LD1 blinks. It's now `tools/debug/flash_app.jlink`,
      run with `make flash`. See
      [tools/debug/README.md](tools/debug/README.md).
- [x] Get the RTT source into the repo, because CI can't see
      `~/.embedded-tools`. Done Nov 27: git submodules of SEGGER's GitHub
      repos, RTT at `vendors/segger/rtt/` (V8.58.0) and SystemView at
      `vendors/segger/systemview/` (V4.10).
- [x] Add our own `Makefile`, `mk/common.mk` and `app/Makefile` around the
      generated project, with `-Wl,--print-memory-usage` in the link flags.
      Done Nov 27, plus `mk/cube.mk`, which reads the generated Makefile's
      file lists. The flash image is byte-for-byte identical to CubeMX's
      build. See [build_system.md](documentation/build_system.md).
- [x] Trace and log with SEGGER SystemView, with RTT as its transport. Done
      Nov 27: FreeRTOS events, eight traced interrupts, `LOG()` messages,
      heap plots and the `git describe` version, recorded on the board from
      boot, with no overflows during a ping. A ping takes about 210 µs on the
      board. See [tracing_systemview.md](documentation/tracing_systemview.md).
- [x] Check the MPU on the board: a normal boot first, then the deliberate
      violation tests in a debug build. The normal boot passed Nov 26: LD1
      blinks, all eight threads run, and `fault_record` is all zeros. Done
      Nov 29 with `make flash MPU_TEST=n`: the null guard, RAM no-execute,
      read-only flash and read-only QSPI tests pass. The main stack guard
      test failed: a 72-byte stack frame stepped over the 32-byte guard. On
      Nov 30 the main stack went to 2 KB and the guard to 256 bytes, and the
      test passed. See [Tests](documentation/core_cortexM7.md#tests).
- [x] Send a line out of the UART and confirm it arrives on `/dev/ttyACM0`.
      Done Nov 27: a polled boot line from `defaultTask` arrives at 115200
      8N1, after flashing and after a reset. See
      [peripheral_UART.md](documentation/peripheral_UART.md).
- [x] CAN smoke test (timebox: 2 hours): confirm the transceiver has 3.3 V
      logic, note the module's bitrate, node ID, supply voltage and
      termination, and exchange one frame with it. Use the logic analyzer on TX
      and RX if it fails. Record the result in the notes; it decides Slice 5.
      Done Nov 29: passed, so Slice 5 goes ahead on CAN1. Boot-up, SDO reads,
      NMT start, all six outputs and the inputs work with the BK5120, with no
      bus errors. See [Smoke
      test](documentation/peripheral_CAN.md#smoke-test).

**Notes:**

- The CAN smoke test found that the coupler's PDOs are synchronous: it applies
  outputs and sends its inputs only when a SYNC arrives on `0x080`. Slice 5's
  master has to send SYNC regularly, or set the PDOs to event-driven over SDO.
  The coupler also takes about 3.8 s to answer an NMT reset.
- `app/src/can_smoke.c` stays in `canOpenTask` until Slice 5 replaces it.
  Since Dec 2 it only builds with `CAN_SMOKE=1`, so `canOpenTask` is free for
  Slice 2.

## Slice 2 (week of Nov 30): Unencrypted End-to-End

**Estimate:** 3 working days. **Status:** In progress (started Dec 2)

**Done when:** a CAN module input shows on the Pi, and the `set` command drives
a module output. Record a clip.

The inputs and outputs are the Beckhoff module's six digital inputs and six
digital outputs, reached over CANopen. The red and green LEDs only show the
boot state (from Slice 4), and the blue button is kept for the bootloader. This
was decided on Dec 3, and moved the module's inputs and outputs here from
Slice 5.

- [x] Write the application threads. CubeMX generates their creation code.
      They share the module's state through `app/src/io_state.c` rather than
      queues; see [middleware_RTOS.md](documentation/middleware_RTOS.md).
      Stacks measured on Dec 3 from the high-water marks `trace.c` logs every
      60 s: every thread has at least 50% free, so no sizes changed.
      `linkTask` measured again on Dec 9 with the handshake running: 593
      of 2048 words used, 71% free, so its size stays.
  - `defaultTask`: starts lwIP, then stays as the supervisor: heartbeat LED,
    heap samples, and the status and stack log lines.
  - `canOpenTask`: reads the module's inputs and applies output commands,
    over CANopen.
  - `linkTask`: telemetry / command framing, and owns the UDP socket and (from
    Slice 3) the session keys.

  See [middleware_RTOS.md](documentation/middleware_RTOS.md) for stack sizes and
  priorities.
- [x] Add a minimal hand-written CANopen master in `canOpenTask`, reusing what
      the smoke test proved: NMT start, a periodic SYNC, inputs from TxPDO1 and
      outputs on RxPDO1. This unit samples its inputs only at each SYNC, so
      SYNC must be fast enough, around 20 ms, not to miss a short press of the
      push button on input 3. See
      [peripheral_CAN.md](documentation/peripheral_CAN.md).
- [x] Define a binary telemetry packet format, with no CRC on the link, because
      the AEAD tag will detect corruption. Write host-side unit tests for
      encode/decode. Done Dec 2: CCSDS Space Packets, specified in
      [link_protocol.md](documentation/link_protocol.md), encoded and decoded
      by `app/src/link_packet.c`, with Unity tests run by `make test`. Since
      Dec 3 the vectors are in `tests/vectors/link_protocol.json`, which the C
      and Python tests both read.
- [ ] Bring up UDP over lwIP from ST's example, with static IPs (STM32
      10.1.1.123, Pi 10.1.1.1) and a direct cable to the Pi 5. Leave the
      Ethernet buffers where the linker puts them for now; see [Memory
      placement](documentation/peripheral_ETH.md#memory-placement).
      **Deferred on Dec 3:** UDP is up, with the laptop on the home network as
      the ground station. The Pi and the wired link come later, and need
      addresses that don't clash with the home network's `10.1.1.0/24`.
- [x] Write the first version of the daemon, unencrypted: the 500 ms terminal
      stream and the `set` command. Done Dec 3: `kepler-ground watch` and
      `kepler-ground set`, `on` and `off`; see
      [ground_station/README.md](ground_station/README.md).

**Notes:**

- Dec 2: the CAN smoke test is now behind `CAN_SMOKE=1`, off by default, so
  `canOpenTask` is free for the button and LEDs. With all the debug switches
  off, the `FW_SYSVIEW=0` image is byte-for-byte identical to CubeMX's again.
- Dec 2: UDP is up in `linkTask` (`app/src/link.c`), tested over the home
  network with the laptop (`10.1.1.214`) as the ground station: a heartbeat
  every second, and an echo of each datagram. The ground station's address is
  set in `app/inc/link.h`. Before the direct cable, pick a Pi address that
  doesn't clash with the home network, where `10.1.1.1` is the router. Our
  image no longer matches CubeMX's, because the link is application code.
- Dec 3: the CANopen master runs in `canOpenTask`, and `linkTask` sends
  Status every 500 ms (and at once on an input change) and carries out Set
  outputs, acknowledging every command. Tested over UDP from the laptop. The
  two tasks share state through `app/src/io_state.c`, whose requests merge,
  instead of queues. Still to do: the threads item's `defaultTask` tidy-up,
  a check that pressing the push button shows up, and the Python daemon.
- Dec 3: Keep-alive TC added (`0x022`, every second, not acknowledged). The
  STM32 logs the ground station as lost after 3000 ms without a valid TC. The
  first daemon is in `ground_station/`, managed with uv: `kepler-ground
  daemon` owns the link and logs changes, and `status`, `on`, `off` and `set`
  ask it over a local socket. The daemon logs only changes; `kepler-ground
  watch` prints the stream, one line per Status.
- Dec 3: tested end to end on the board, with the laptop as the ground
  station and SystemView recording. The STM32 logs `ground station found`
  when the daemon starts, and `lost` about 3 s after it stops. `kepler-ground
  on` and `off` drive the module's outputs. Pressing the push button on input
  3 shows in the daemon log as Inputs `0x14`, and releasing it as `0x10`.
  Input 5 (`0x10`) is the E-stop's normally closed contact, so it reads 1 at
  rest. This meets the slice's "Done when" except the clip and the Pi.
- Dec 3: `kepler-ground watch` on the board showed every input change,
  including button taps 60 ms apart, both E-stop contacts, and all six
  outputs, with no lost packets. Over the laptop's Wi-Fi, every other Status
  often arrived up to 300 ms late, while the STM32's uptime showed it sending
  them exactly 500 ms apart; Wi-Fi power saving is the likely cause. `watch`
  now shows both intervals, so a late packet is marked as the network's or
  the STM32's.
- Dec 3: the Pi and the direct cable are deferred, and the UART console moved
  to Slice 4. Until the Pi is set up, the laptop stands in for it in the
  "Done when", so the clip is recorded with the laptop. Stack use measured:
  every thread has at least 50% free.

## Slice 3 (week of Dec 7): Secure Link and Link Attacks

**Estimate:** 3 to 4 working days. **Status:** In progress (started Dec 4)

**Done when:** replay, bit-flip and man-in-the-middle attacks fail visibly, and
Wireshark shows only ciphertext. Record clips.

- [x] Design the handshake and secured packets. Agreed Dec 4; see
      [link_security.md](documentation/link_security.md).
- [x] Add Monocypher 4.0.2 as a submodule, and the script that generates the
      test keys into the git-ignored `keys/` directory. Done Dec 5: `make
      keys`, using `cryptography`, now the ground station's first runtime
      dependency. Since Dec 7 the firmware builds Monocypher too, and a
      generated header carries the keys in; see [Link
      keys](documentation/build_system.md#link-keys).
- [x] Implement the handshake, following SIGMA's sign-and-MAC pattern, which
      TLS 1.3 and IKEv2 also follow: ephemeral X25519 key exchange, with each
      side signing the transcript with its pinned key and sending a Finished
      MAC. SIGMA-I's identity hiding is left out, because both identities are
      fixed; see [Background:
      SIGMA](documentation/link_security.md#background-sigma). Then
      ChaCha20-Poly1305 with 64-bit sequence numbers for replay protection.
      Dec 7: the handshake is written and tested on both ends
      (`app/src/link_handshake.c`, `kepler_ground/handshake.py`), against
      shared vectors; see [Handshake
      tests](documentation/build_system.md#handshake-tests). Dec 9: the
      secured packets too (`link_secure.c`, `secure.py`), and both run in
      `linkTask` and the daemon, tested against a fake STM32 on the PC
      and on the board (Dec 9).
- [x] Use the hardware RNG for keys and check its error flags. Derive each AEAD
      nonce from the sequence number and never repeat one. The RNG part is
      done (Dec 7): `app/src/rng.c`, which zeroes its output and restarts
      the RNG on any error; see [The
      RNG](documentation/link_security.md#the-rng). The nonces are done
      too (Dec 9): `link_secure.c` builds each from the sender's sequence
      number, and refuses to send number 2^64 - 1. Run on the board on
      Dec 9.
- [x] Put device identity signing behind a small interface, and use a software
      Ed25519 test key, so the ATECC608 can be swapped in in Slice 8. Done
      Dec 7: `app/inc/identity.h`, with the test key built in only when
      `LINK_TEST_KEY=1`, the default until Slice 8.
- [x] Add encryption and authentication to the daemon, and carry the `set`
      command over the encrypted link. Dec 9: done and tested against a
      fake STM32 that runs the real handshake; `set` needs a session.
      `on`, `off` and `watch` work on the board (Dec 9).
- [ ] Add security counters to telemetry and show them in the terminal stream
      (0.5 day): bad tags, replays and failed handshakes. Dec 10: done and
      tested on the PC. Status grows to 22 bytes, 46 secured; `status`
      shows both sides' counters, and `watch` a `SEC` column, marking a
      line when a counter goes up; see
      [Counters](documentation/link_security.md#counters). Tick on the
      board.
- [x] Add crypto test coverage (0.5 day): published test vectors (RFC 8439, RFC
      7748, RFC 8032), nonces never repeating, and an injected RNG error
      stopping key generation. The published vectors are done (Dec 5): see
      [Crypto test vectors](documentation/build_system.md#crypto-test-vectors).
      Nonces never repeating is tested on both ends (Dec 9). An injected
      RNG error stopping a handshake is tested since Dec 11: `linkTask`'s
      Hello handling moved to `app/src/link_hello.c`, tested with a fake
      RNG; see [Hello tests](documentation/build_system.md#hello-tests).
- [ ] Build the attacker tool on the Pi 5 (0.5 day): one Python UDP proxy
      between the STM32 and the daemon, with `replay`, `flip-bit` and
      `swap-key` modes. Deferred Dec 11 to the Build demo video step.
- [ ] Build the link attack demos as pytest tests (0.5 day): the link rows in
      [Security demos](#security-demos). Capture with `tcpdump` on the Pi and
      view the result in Wireshark on the laptop. Deferred Dec 11 to the
      Build demo video step.
- [ ] GitHub Actions (0.5 day): build the firmware in a container pinned to the
      same compiler version as local (13.2.1), and run the host unit tests with
      `make test`. CI doesn't check out the private submodule. Deferred Dec
      11 to the Build demo video step.

**Notes:**

- Dec 7: the firmware's crypto layer is in: Monocypher, the RNG wrapper,
  the identity interface and the key header. 17 new C tests and 5 Python
  tests pass. At startup `linkTask` makes an X25519 key and a signature
  and logs how long each takes; not yet run on the board. A fresh clone now
  needs `make keys` before the first `make`.
- Dec 7: the handshake's code and shared vectors are in, 15 C and 19 Python
  tests. The unknown APID example in the packet vectors moved from `0x030`,
  now Hello, to `0x040`.
- Dec 9: secured packets, and the link secured end to end in the firmware
  and the daemon. The STM32 sends nothing but Hello replies until a
  handshake completes, and drops any TC but Hello and Finish that isn't
  secured. The daemon sends a Hello every 2 s until a session is up, and
  ends the session after 1.5 s without a Status. 14 new C tests, 17 new
  Python tests for the secured packets, and the daemon's tests now run
  the real handshake.
- Dec 9, on the board: the STM32 answers a Hello in 50 ms (X25519 key
  15 ms, signature 14 ms), and the session starts 24 ms later. It comes back
  about 2.5 s after a reset. `on`, `off` and `watch` work, and a `tcpdump`
  capture shows only the headers in the clear. `linkTask` uses 593 of its
  2048 words of stack.
- Dec 11: `linkTask`'s Hello handling moved into `app/src/link_hello.c`,
  with 11 host tests that inject each RNG error. With the fake RNG handing
  out the vector's secret, the Hello reply matches `link_handshake.json`.
- Dec 11: the attacker tool, the link attack demos and GitHub Actions are
  deferred to a later step, **Build demo video**, not yet scheduled; see
  [Slice 9](#slice-9-week-of-jan-18-docs-and-video). The defences they'd
  show are already tested on the PC, so nothing else waits for them. Until
  then, this slice's "Done when" is only partly met: the attacks fail in
  the tests, and Wireshark shows only ciphertext, but no clips are
  recorded. What's left here is ticking the counters item on the board.

## Slice 4 (week of Dec 14): Signed Boot

**Estimate:** 4 working days. **Status:** In progress

**Done when:** tampered and old application images and a tampered boot stage 2
are refused, and the LEDs show the boot state. Record clips. **This completes
the core milestone (Dec 18).**

Two bootloader stages, added to this slice on Dec 11. Boot stage 1 is changed
only with the J-Link and checks boot stage 2's signature. Boot stage 2 checks
the application in internal flash. All three are loaded with the J-Link, so this
slice doesn't need QSPI. See [system_boot.md](documentation/system_boot.md).

- [x] Design the internal flash layout: both stages and the application (1 MB,
      single bank, uneven sectors). Done Dec 11: boot stage 1 in sectors 0 and
      1, the signed boot stage 2 image in sector 4 with boot stage 2 linked at
      `0x08020200`, and the signed application image in sectors 5 to 7 with
      the application linked at `0x08040200`. Each image is a 512-byte
      header, the program, and a 64-byte signature; see [Internal
      flash](documentation/system_memory.md#internal-flash).
- [x] Add `stage1/Makefile`, `stage2/Makefile` and their linker scripts, so the
      build produces both stages and the application. Done Dec 11: the
      application moved to `0x08040200`, and each stage checks the next
      program's vector table and jumps to it. On the board, after `make
      flash-boot` and `make flash`, LD1 blinks and the link comes up; see
      [Bootloader stages](documentation/build_system.md#bootloader-stages).
- [x] Write the image check shared by both stages: the header checks and the
      Ed25519 signature with Monocypher, with host unit tests. Done Dec 11:
      `boot/src/boot_image.c`, with 25 tests in `test_boot_image.c`. The
      stages call it once the signing script exists; see [Boot
      tests](documentation/build_system.md#boot-tests).
- [x] Write boot stage 1: check the boot stage 2 image and jump to it, or stop
      and show the error LEDs. Keep it small, with no MPU setup beyond what the
      jump needs. Done Dec 13: on the board it starts a signed boot stage 2, and
      a refused image leaves the LEDs alternating with the reason in
      `stage1_report`.
- [ ] Write boot stage 2: check the application image before jumping to it. Give
      it its own MPU setup, and turn the MPU off before jumping. Boot stage 1
      sets `VTOR` to boot stage 2's vector table at `0x08020200`, and the
      application sets it to its own at `0x08040200`. Dec 13: the check, the
      version counter, the LEDs and the hold work on the board; the MPU setup is
      left, to do with the boot stage 1 protection item.
- [x] Add a version counter so an old signed image cannot be reinstalled. Store
      it in the F7's 1 KB OTP area (per RM0385), or state the limit in the
      threat model. Done Dec 13: in erasable flash sector 3, a weakness kept
      on purpose for the demo, with what production should do with OTP in
      [Version
      counter](documentation/system_threat_model.md#10-version-counter). On
      the board, version 2 then a signed version 1 gave "too old"; `make
      counter-reset` undoes it.
- [x] Write the signing script in Python, for both boot stage 2 and the
      application. Done Dec 12: `tools/boot/sign_image.py`, run by `make` with
      the test boot key from `make keys`, and checked against the C image check
      with shared vectors; see [Signing](documentation/build_system.md#signing).
- [x] Add the boot-state LEDs: both flashing together in the bootloader, both
      alternating on a bootloader error, and green solid while the application
      runs. Add the demo hold: the bootloader stays for `BOOT_HOLD_MS` (a build
      flag, default 0) or while the blue button is held at reset. See [Boot
      state LEDs](documentation/system_boot.md#boot-state-leds). Done Dec 13,
      with the LEDs wired: both flash, then green stays on; B1 held at reset
      keeps them flashing until it's let go; `BOOT_HOLD_MS=3000` adds 3 s.
- [ ] Build the boot attack demos as tests (0.5 day): flipped byte, wrong
      signing key and old signed image, plus a flipped byte in boot stage 2. See
      [Security demos](#security-demos).
- [ ] Protect boot stage 1 with flash write-protection, the MPU and readout
      protection level 1, and test what each one stops, as a separate manual
      step. **Never use readout protection level 2: it is irreversible.**
- [x] Move `fault_record` to RAM that survives reset, and log the reset reason.
      Done Dec 14: a fault log in backup SRAM with a CRC-32, and the reset
      flags read and cleared first in `main()`, both logged at start-up,
      in `app/src/fault_log.c` with 12 host tests. On the board, an
      `MPU_TEST=1` fault was kept across the reset and logged once by the
      next build. See [Fault log and reset
      reason](documentation/core_cortexM7.md#fault-log-and-reset-reason).
- [x] Add a watchdog, so a crashed or hung application resets on its own.
      Added Dec 14: the HardFault handler recorded the fault and then
      looped forever, so a build that crashed before its update confirm
      waited for a manual reset before boot stage 2 rolled it back.
      Done Dec 16: the `IWDG` from CubeMX, started by a supervisor thread,
      `watchDogTask`, which refreshes it only while four threads check in
      on time, with 8 host tests. On the board a normal boot, a halt in
      Ozone, a forced watchdog reset, a fault without a debugger, five kinds
      of hang and a rollback of a crashing update all pass. See
      [core_independent_watchdog.md](documentation/core_independent_watchdog.md).
  - Start the independent watchdog (`IWDG`) in the application, and refresh
    it from a low-priority task only while the other tasks show they're
    alive, so a hung task resets the board too. Either enable it in the
    CubeMX project or set its registers in a USER CODE block; the `.ioc`
    is the user's choice.
  - Leave the boot stages without it: it's off after reset unless the
    hardware-watchdog option byte is set, which stays off, because an
    install takes several seconds.
  - Freeze it while the core is halted (`DBG_IWDG_STOP`), so debugging
    doesn't reset the board.
  - Make the HardFault handler reset the board after `fault_record` is
    saved, and keep the loop only while a debugger is attached.
  - Log a watchdog reset as the reset reason (`IWDGRSTF`), with the
    `fault_record` item above.
  - Test it with an update that faults before it confirms, such as an
    `MPU_TEST` build loaded through a slot: the watchdog or the fault
    handler resets the board, and boot stage 2 rolls it back with no
    button press. That's the crash half of the A/B recovery demo.
- [ ] Add an ISR-driven UART console with DMA on the virtual COM port. The data
      cache stays off, so DMA buffers need no cache maintenance; see
      [peripheral_ETH.md](documentation/peripheral_ETH.md#caches). Moved from
      Slice 2 on Dec 3: SystemView carries the logs until then, and the reset
      log needs a console that works without the debugger.

**Notes:**

## Slice 5 (week of Dec 21): CANopen Monitoring

**Estimate:** 1 to 2 working days, timeboxed. **Status:** Not started

**Done when:** unplugging the CAN module shows as a fault on the Pi, and
plugging it back in recovers without a reset. Record a clip.

The module's inputs and outputs moved to Slice 2 on Dec 3, so this slice only
adds monitoring.

- [ ] Monitor the module's heartbeat, or its PDOs, and report its state in
      telemetry: running, lost, or a bus error. Restart it with NMT when it
      comes back.

**Notes:**

## Week of Dec 28: Off or Catch-up

No slice is planned this week.

## Slice 6 (week of Jan 4): QSPI A/B Slots and Recovery

**Estimate:** 3 working days. **Status:** In progress (started Dec 13, ahead
of the rest of Slice 4)

**Done when:** a new image in the inactive slot is verified and installed, and a
signed image that never confirms itself makes the board fall back to the last
good one. Record a clip.

- [x] Get the QSPI flash working with ST's BSP: erase and write in indirect
      mode, then read back a test pattern in memory-mapped mode (which is
      read-only). Confirm the chip with READ ID. Memory-mapped reads use MPU
      region 2; see [MPU](documentation/core_cortexM7.md#mpu). Done Dec 13
      with our own register-level driver instead of the BSP: READ ID gave
      the N25Q128A, and a 3,000-byte pattern read back without a mismatch.
      Tested in boot stage 2, without the MPU; the application's region 2 is
      tested when the application reads QSPI. See
      [Driver](documentation/peripheral_QSPI.md#driver).
- [x] Lay out slot A, slot B and the update metadata in the 16 MB QSPI flash.
      Done Dec 14: the addresses are in `mk/layout.mk`, and the metadata is
      a 20-byte record with a sequence number and CRC, in two copies, in
      `boot/src/boot_meta.c` with 22 host tests. On the board, the self-test
      wrote both copies, and read the older one back after damaging the
      newer. See [The update
      metadata](documentation/system_memory.md#the-update-metadata).
- [x] Extend boot stage 2: pick the slot to boot, verify the image there, copy
      it into internal flash, and verify the copy. Boot stage 2's MPU setup
      makes internal flash writable for the copy. Done Dec 14 for the pending
      slot, without the MPU, which comes with boot stage 2's MPU setup in Slice
      4: version 2 from slot B was installed and put on trial, and a slot image
      with one byte changed was refused, leaving the running copy. See
      [Installing an update](documentation/system_boot.md#installing-an-update).
- [x] Add the confirm step: a new application must confirm itself as good, or
      the bootloader restores the last good image from the other slot at the
      next reset. Done Dec 14: the application confirms after 5 seconds of
      running, and boot stage 2 rolls back an unconfirmed trial and restores
      the good slot over a refused internal copy, with the rules in
      `boot/src/boot_update.c` and 21 host tests. On the board, version 3
      confirmed and raised the counter, version 4 built with
      `APP_CONFIRM=0` was rolled back to version 3, and an erased sector 5
      was restored. See [Updates and
      recovery](documentation/system_boot.md#updates-and-recovery).
- [x] Pass the booted slot from the bootloader to the application, which then
      shows green solid for A and red solid for B. See [Boot state
      LEDs](documentation/system_boot.md#boot-state-leds). Done Dec 14,
      without passing anything: the application matches its own header and
      signature against each slot's, in `boot/src/boot_slot.c` with 8 host
      tests. Both LEDs on solid means an image in neither slot, such as a
      development build. On the board: green for slot A, red for slot B,
      both for a build flashed directly, and red again after a restore.
- [x] Load test images into the slots with the J-Link until Slice 7. Done
      Dec 14 with `tools/debug/slots.sh`, which also writes and shows the
      metadata. See [`slots.sh`](tools/debug/README.md#slotssh).
- [ ] Add the A/B recovery demo as a test: a signed image that never confirms
      itself. See [Security demos](#security-demos). Dec 14: run by hand
      with `slots.sh` and `APP_CONFIRM=0`; scripting it waits for the other
      boot demos.
- [x] Version images from Git, as its own step after the items above. Added
      Dec 14. Done Dec 14: `tools/boot/git_version.py` through
      `mk/version.mk`, header format 2 with the build ID, `RELEASE=1`, and
      `APP_VERSION` and `STAGE2_VERSION` kept as overrides for test builds.
      On the board, a `v0.0.1` development build ran after the counter was
      erased, `slots.sh show` gave its build `f09515e-dirty`, and the
      application read the same from its own header. See [Image
      versions](documentation/build_system.md#image-versions).
  - Tag releases with semantic versions (`v1.2.3`), and derive the header
    version from the latest tag instead of `APP_VERSION`, packed as
    `major << 24 | minor << 16 | patch` (8, 8 and 16 bits), so the numbers
    still order and the version counter works unchanged. `v1.2.3` is
    `0x01020003`. Builds between tags get the tag's version, which boot
    stage 2 accepts because a version equal to the counter passes.
  - Add the commit hash and a dirty flag to the signed header as a build ID,
    for traceability: header format 2, with `sign_image.py`,
    `boot/src/boot_image.c`, their tests and the vectors. Show it in
    `slots.sh show`, and let the application read it.
  - Refuse to sign a release build from an untagged commit or a dirty tree.
    Dirty includes untracked files, with `git status --porcelain`, because
    the makefiles build sources by wildcard, so a file not yet added to Git
    still ends up in the image. `FW_VERSION`'s `git describe --dirty`
    misses those, so switch it to the same check.
  - Note in the threat model's [Version
    counter](documentation/system_threat_model.md#10-version-counter) that
    production should compare a separate small security counter, raised only
    for security fixes, because each raise of an OTP counter uses OTP bits
    for good. Not built for the demo.

**Notes:**

## Slice 7 (week of Jan 11): Firmware Updates over TFTP

**Estimate:** 1.5 working days. **Status:** In progress, parked Dec 17

**Done when:** the ground station sends a signed image over TFTP, and the board
installs and runs it. Record a clip.

- [ ] Add the authenticated `update` command to the encrypted link and the
      daemon. It turns the TFTP server on, and the server turns off again after
      one transfer or a timeout.
- [ ] Write the TFTP callbacks: refuse reads, refuse any mode but `octet`, write
      each block to the inactive slot, then check the length and hash at close
      and report them over the link. See [lwIP's TFTP
      server](documentation/peripheral_ETH.md#lwips-tftp-server).
- [ ] Mark the update pending and restart into the bootloader, which verifies
      and installs it.
- [ ] Add the "Update gate" demo as a test: `tftp put` with no `update` command
      first gets no reply. See [Security demos](#security-demos).
- [ ] Assess the version counter's risk once updates arrive over the link: the
      counter is in erasable internal flash, sector 3. Check that the update
      path can never erase or write sector 3, and that a signed old image
      sent over TFTP is refused as too old. See [How likely the erase
      is](documentation/system_threat_model.md#how-likely-the-erase-is).

**Notes:**

- **Parked Dec 17** on branch `tftp_loading`. Done so far:
  - QSPI subsector erase, and the Update, Update report and Install packets.
  - The board side of the update: erase with watchdog check-ins, TFTP
    receive, read-back SHA-512, Install and restart (`app/src/update.c`,
    `update_hw.c`, `link.c`), with host tests.
  - The Slots and Slots report packets: spec, test vectors, and the C and
    Python codecs. Nothing sends or answers them yet.

  None of the board code is flashed or tested yet. To pick up, in order:
  1. Slots query, board side: `update_slots()` fills a Slots report from
     the metadata, the running slot, the version counter and the three
     image headers. Refuse it before the confirm and from Ready until the
     transfer ends. Answer it in `link.c`.
  2. Slots query, ground side: `send_slots` in `link.py`, a `slots` request
     in the daemon (store acks for all APIDs, not only Set outputs), the
     `kepler-ground slots` command, and names for `0x026` and `0x027` in
     `tools/wireshark/kepler_link.lua`.
  3. `kepler-ground update image.bin`: send Update, wait for Ready, run
     `tftp -m binary <board> -c put image.bin` (`tftp-hpa`), wait for
     Received, compare the SHA-512 with the file's, then send Install.
  4. Board tests: an update from A to B, a bad image refused, an
     interrupted transfer, and the Update gate demo.
  5. Boot stage 2 on the board still erases a whole sector for the
     metadata. Reflash it so it uses the 4 KB subsector erase too.

## Slice 8 (week of Jan 11): ATECC608 Device Identity

**Estimate:** 2 working days. **Status:** Not started

**Done when:** the handshake is signed by a key generated on the ATECC608, and
reading that key's slot is refused while the chip can still sign. Record a clip.

- [x] Wire the ATECC608 as in [ATECC608 wiring](#atecc608-wiring) and set up
      I2C1 in CubeMX. Done Dec 2, early: the read-only probe
      (`ATECC_PROBE=1`) woke the chip and read revision `00 00 60 03`.
- [ ] Port CryptoAuthLib and read the chip's serial number.
- [ ] Write down the configuration, then generate a P-256 key on the chip and
      lock it as non-readable. **Locking is permanent**, so try it on the spare
      chip first.
- [ ] Swap the device identity from the Slice 3 software test key to the
      ATECC608, behind the same interface. The Pi verifies the P-256 signature.
- [ ] Add the key-read demo as a test: reading the private key slot is refused,
      while the chip can still produce a valid signature. See [Security
      demos](#security-demos).

**Notes:**

## Slice 9 (week of Jan 18): Docs and Video

**Estimate:** 2 working days. **Status:** Not started

**Done when:** the video is recorded and the README is complete. **End date:
Fri Jan 22, 2027.**

- [ ] Add a scripted demo runner and a README table of feature, attack, expected
      result and test link (0.5 day).
- [ ] Finish the README and the docs in `documentation/`: architecture diagram,
      flash layout, design notes, test results, and lessons learned. Bring the
      threat model up to date (see [TODO.md](TODO.md#threat-model)). It must
      state this board's limits: any running code can ask the ATECC608 to sign,
      session keys sit in RAM without isolation, RDP level 1 can be defeated in
      a lab, the I2C wires can be sniffed or spoofed unless protected, boot
      stage 1 can be changed only with the J-Link, and boot stage 2 only with
      the J-Link for now.
- [ ] Assemble a 3 minute demo video from the slice clips: an input change at
      the ground station, an output set by command, a firmware update sent from
      the ground station over TFTP, a failed update falling back to the last
      good image, the ATECC608 refusing to give up its key, tampered and old
      images refused (with the LEDs showing the running version), Wireshark
      showing only ciphertext, a replayed command rejected, and a
      man-in-the-middle handshake failing.

**Notes:**

- Dec 11: the **Build demo video** step takes three items deferred from
  [Slice 3](#slice-3-week-of-dec-7-secure-link-and-link-attacks): the
  attacker tool, the link attack demos with their clips, and GitHub
  Actions. Its date isn't set yet; it may come before this slice or be
  part of it.

## Not scheduled

These are cut from the current schedule. Add them back only if every slice is
done early:

- Installing a new boot stage 2 without the J-Link, for example over TFTP. Boot
  stage 1 already checks it, so only the install path is missing.
- The kernel driver and device tree overlay for the IMU on the Pi.
- SystemView tracing, except when needed for debugging.
- Static analysis in CI (cppcheck or clang-tidy).
- Hardware-in-the-loop tests beyond the attack demos, and fault injection for a
  dropped link or lost module.
- Replacing the hand-written CANopen master with CANopenNode, after the
  project. See [Extensions](TODO.md#extensions-after-the-project).

If slices run late, cut Slice 5 first (the module's I/O still works; only its
fault reporting is lost), then Slice 7 (images are loaded with the J-Link),
then Slice 8 (the software test key stays, and the threat model states it),
then Slice 6.

## Security demos

Each crypto feature gets an attack demo that doubles as a hardware test, so
fault injection, test evidence and the video share the same scripts. Demos use
scripted runs, and the on-path attacker is a controlled setup in which the STM32
is pointed at the attacker tool on the Pi 5, which forwards to the daemon.

| Feature                 | Attack                                                | Expected result                               | Built in |
| ----------------------- | ----------------------------------------------------- | --------------------------------------------- | -------- |
| Signed boot             | Flip an image byte; wrong signing key                 | Boot refused, both LEDs flash alternately     | Slice 4  |
| Rollback counter        | Install v2, then a correctly signed v1                | v1 refused as too old                         | Slice 4  |
| A/B recovery            | Install a signed image that never confirms            | Board reverts to the last good image          | Slice 6  |
| ATECC608 key protection | Read the private key slot                             | Read refused; chip can still sign             | Slice 8  |
| Update gate             | `tftp put` an image with no `update` command first    | No reply: the TFTP server is off, slots untouched | Slice 7 |
| AEAD confidentiality    | Capture traffic while toggling an input               | No readable state; same state differs on wire | Slice 3  |
| AEAD integrity          | Flip one bit of a `set` command                       | Rejected, output unchanged, counter goes up   | Slice 3  |
| Replay protection       | Set DO2 to 0, then resend a captured "DO2 = 1"        | DO2 stays 0, counter goes up                  | Slice 3  |
| Man-in-the-middle       | Swap the X25519 public key in transit                 | Signature check fails, no session is set up   | Slice 3  |

The boot demos also show the result on the red and green boot state LEDs.
Covered by tests rather than live demos: algorithm test vectors, nonces never
repeating, and RNG error handling. Forward secrecy is a design property, stated
in the README without a demo.

Guardrails:

- Never log key material, even in debug builds.
- Keep the test key and debug paths out of the release build.
- Say clearly in the video which demos use the test key.

### Development time

These are working-day estimates, and they assume full days on the project.

| Work                              | When              | Estimate         |
| --------------------------------- | ----------------- | ---------------- |
| Security counters in telemetry    | Slice 3           | 0.5 day          |
| Test vectors, nonce and RNG tests | Slice 3           | 0.5 day          |
| Attacker tool                     | Slice 3           | 0.5 day          |
| Link attack demos                 | Slice 3           | 0.5 day          |
| Boot attack demos                 | Slice 4           | 0.5 day          |
| A/B recovery demo                 | Slice 6           | 0.25 day         |
| Update gate demo                  | Slice 7           | 0.25 day         |
| ATECC608 key-read demo            | Slice 8           | 0.25 day         |
| Demo runner and README table      | Slice 9           | 0.5 day          |
| **Total**                         |                   | **About 3 days** |

## Priorities if time gets tight

1. Encrypted and authenticated link with replay protection.
2. Signed bootloader with rollback.
3. Automated hardware tests and CI.
4. CANopen input and output on the STM32.
5. Optional: kernel driver and device tree overlay on the Pi (Raspberry Pi OS).

## Out of scope

Removed to save time. The first two mean those posting items go unshown or only
partly shown:

- **Yocto:** low-level Linux is shown only if the optional driver gets built.
- **Hardware tests run by GitHub Actions:** hardware tests are still automated
  with local pytest, and CI still runs builds, unit tests and static analysis.
- **Others:** NUCLEO-H563ZI port, Verilog/HDL, GUI, MCUboot, mbedTLS, Pi 4,
  classic SPI, CMake and Ninja, and Pi-side CAN.

## Résumé framing

One line to use, adjusted to match what actually gets built:

> Designed a secure telemetry system on STM32 with FreeRTOS, signed two-stage
> A/B bootloader over QSPI flash, X25519 plus AEAD link encryption with an
> ATECC608-backed device identity, CANopen I/O over CAN, an Ethernet-linked
> Linux ground station, and automated hardware-in-the-loop testing.

If the optional driver gets built, add "a custom I2C kernel driver and device
tree overlay". Don't claim it otherwise. The posting requires this experience,
so if it's skipped, say plainly that kernel work is something to grow into.

When applying, use the posting's title: "Embedded Software Designer".

## Change log

- **Dec 16, 2026:** The watchdog is the independent watchdog (`IWDG`), set up
  in CubeMX, with prescaler 64 and reload 999 for about 2 s. "Do Not
  Generate Function Call" is ticked for `MX_IWDG_Init`, so `main()` doesn't
  start it before the scheduler; `watchDogTask` starts it once every watched
  thread has checked in. `watchDogTask` runs at `osPriorityLow`, the lowest
  level CubeMX offers, shared with `linkTask`. See
  [core_independent_watchdog.md](documentation/core_independent_watchdog.md).
  All five board tests passed the same day, the last a crashing update in
  slot B that was rolled back to slot A with no button press.

- **Dec 13, 2026:** Started Slice 6 ahead of Slice 4's boot attack demos and
  flash protection, which stay open for the Dec 18 milestone. The QSPI flash
  uses our own register-level driver in `boot/`, shared by boot stage 2 and the
  application, instead of ST's BSP, which needs the HAL that boot stage 2
  doesn't have. See [Driver](documentation/peripheral_QSPI.md#driver).

- **Dec 13, 2026:** The version counter is in internal flash sector 3, not
  OTP or the ATECC608, so testing and the rollback demo burn nothing. It's a
  known weakness, kept on purpose because this is a demo; the threat model
  describes what a production build should do with OTP. See [Version
  counter](documentation/system_threat_model.md#10-version-counter).

- **Dec 11, 2026:** Brought the two bootloader stages into Slice 4, which grows
  to 4 working days. Boot stage 1 is changed only with the J-Link and checks
  boot stage 2, a signed image in sector 4 in the same format as the
  application. Installing a new boot stage 2 without the J-Link stays
  unscheduled. See [Internal
  flash](documentation/system_memory.md#internal-flash).
- **Dec 11, 2026:** New order: signed boot (Slice 4), QSPI A/B slots (6),
  TFTP updates (7), ATECC608 device identity (8), then the demo video (9),
  then CANopen monitoring (5). See [Status at a glance](#status-at-a-glance).
- **Dec 11, 2026:** Deferred Slice 3's attacker tool, link attack demos and
  GitHub Actions to a later step, Build demo video.
- **Dec 3, 2026:** The red and green LEDs now only show the boot state:
  flashing together in the bootloader, alternating on a bootloader error, and
  solid green or red for application A or B. This replaces the per-version
  LEDs in Slice 4. The bootloader can stay for a demo, with `BOOT_HOLD_MS` or
  by holding the blue button at reset. The CAN module's inputs and outputs
  replace the button and LEDs as Slice 2's I/O, so Slice 5 shrinks to
  monitoring. The link spec's Inputs and Outputs became the module's PDO
  bytes.
- **Dec 2, 2026:** Added the link protocol spec (CCSDS Space Packets) and its
  encoder and decoder, with Unity host unit tests run by `make test`. UDP is up
  in `linkTask`.
- **Dec 2, 2026:** Started Slice 2. Put the CAN smoke test behind a
  `CAN_SMOKE` build switch, off by default, to free `canOpenTask`.
- **Dec 2, 2026:** Moved CAN1 to `PA11` and `PA12` on the micro-USB connector
  CN13, through a cut USB cable, after checking that U18 (EMIF02-USB03F2)
  doesn't affect CAN. The CAN smoke test passed there. That freed I2C1 on
  `PB8` and `PB9` for the ATECC608B, which replaced the I2C2 placeholder in
  CubeMX. The new read-only probe (`ATECC_PROBE=1`) woke the chip and read its
  revision. The microSD adapter and I2C3 become the fallback. Added
  [system_connections.md](documentation/system_connections.md), which traces
  every pin in the `.ioc`.
- **Nov 30, 2026:** Raised the main stack from 1 KB to 2 KB and its MPU guard
  (region 6) from 32 to 256 bytes, in CubeMX. All five MPU tests now pass.
- **Nov 29, 2026:** Ran the MPU violation tests on the board, which finishes
  Slice 1. Four pass; the main stack guard test showed that the 32-byte guard
  is too small, because a larger stack frame steps over it.
- **Nov 29, 2026:** The CAN smoke test passed against the Beckhoff BK5120:
  boot-up, SDO reads, NMT start, outputs and inputs, with no bus errors. The
  coupler's PDOs turned out to be synchronous, so the test sends a SYNC after
  each output frame. A push button is on input 3 and an E-stop's two contacts
  on inputs 5 and 6.
- **Nov 27, 2026:** The UART works: a polled boot line from `defaultTask`
  arrives on `/dev/ttyACM0` through the J-Link's virtual COM port.
- **Nov 27, 2026:** Chose SEGGER SystemView over plain RTT logging, for its
  timeline of threads and interrupts, and added it: FreeRTOS trace hooks,
  eight traced interrupts, `LOG()` messages, heap plots, timing markers and
  the `git describe` version. `make FW_SYSVIEW=0` removes it all. SEGGER's
  FreeRTOS kernel patch isn't used, because it doesn't fit V10.2.0 or the
  Cortex-M7 port. Recorded on the board the same day. Starting the recording
  in the firmware lets SystemView show start-up; it has to wait until the
  scheduler runs, because an earlier start stopped the board.
- **Nov 27, 2026:** Added our own makefiles: a top-level `Makefile`,
  `mk/cube.mk`, `mk/common.mk` and `app/Makefile`, with output in `build/app/`.
  They read the CubeMX Makefile's file lists instead of copying them, so the
  build layout no longer says "hand-written". The flash image matches CubeMX's
  byte for byte. Moved the flash script and Ozone project to `tools/debug/`,
  added SEGGER RTT (V8.58.0) and SystemView (V4.10) as git submodules under
  `vendors/segger/`, replacing a copied-in RTT, and decided to make the whole
  repo public, with the copyright review deferred.
- **Nov 26, 2026:** Started Slice 1. Filled in the FreeRTOS stack overflow and
  malloc-failed hooks, raised the `EthIf` stack from 350 to 1024 bytes, made
  `defaultTask` blink LD1 at 1 Hz as a heartbeat, and added `flash.jlink` and
  [build_system.md](documentation/build_system.md). `toolchain.sh verify`
  passes. The first J-Link session connected, but `loadfile` failed on a wrong
  path. The earlier build still on the board answered 483 pings with no loss,
  at 2 to 5 ms with spikes up to 216 ms, from a host on Wi-Fi. Flashing with
  `flash.jlink` then worked, and LD1 blinks: the first run of our own build.
  From a wired host it answers pings in 0.54 ms on average, with no loss.
- **Nov 26, 2026:** Chose the ATECC608 wiring: I2C3, with SCL on `PA8` (D10)
  and SDA on `PC9` through a Saiko Systems ST-SD-uSDv2.0 adapter in the microSD
  slot. Added the adapter to Materials and its pinout and the wiring to Pin
  assignments. The CubeMX change waits for Slice 8.
- **Nov 26, 2026:** Put the ATECC608 back in as Slice 8 (week of Jan 11, after
  TFTP). Docs and video become Slice 9, and the end date moves to Jan 22, 2027.
  Slice 1 now orders the parts and decides the I2C wiring. The core milestone
  stays Dec 18.
- **Nov 26, 2026:** Put QSPI A/B slots with recovery (Slice 6) and TFTP updates
  (Slice 7) back into the schedule. Docs and video become Slice 8, and the end
  date moves to Jan 15, 2027. The core milestone stays Dec 18. The ATECC608,
  which was the other Slice 6 option, is now not scheduled.
- **Nov 26, 2026:** Relaxed the schedule, because work won't happen every day.
  The end date is now Jan 8, 2027, with a core milestone on Dec 18: the
  encrypted link, link attacks and signed boot, recorded. Replaced the four
  phases with seven slices, each built end to end and ending with a recorded
  clip, sized in working days with a calendar week each. The button and LEDs
  are the I/O until CANopen in Slice 5, after a 2-hour CAN smoke test in Slice
  1. Signed boot uses one bootloader and internal flash only. QSPI A/B slots and
  the ATECC608 are a choice of one in Slice 6. Two bootloader stages, TFTP,
  the kernel driver, SystemView, static analysis and wider hardware tests are
  not scheduled. This replaces the Dec 12 plan from earlier the same day.
- **Nov 26, 2026:** Moved the deadline from Dec 2 to Dec 12 after a pause from
  Nov 7 to Nov 25 with no progress. Replaced the four weeks with four phases:
  bring-up (Nov 26 to 30), secure link (Dec 1 to 4), bootloader (Dec 5 to 8),
  and tests, docs and video (Dec 9 to 12). The link now comes before the
  bootloader, matching the priorities. The ATECC608 is now optional in Phase 2,
  and two bootloader stages and TFTP are "if on schedule" in Phase 3. CAN has a
  1-day timebox, with the button and LEDs as stand-in I/O. Added a cut order.
- **Nov 5, 2026:** Planned the full MPU setup for Week 1 instead of adding
  regions as needed: QSPI registers and window, RAM with no execute, read-only
  flash, a null guard and a main stack guard, with MemManage fault reporting.
  The bootloader stages' MPU setup stays in Week 2. Threat model R12 is now a
  known limit, because every thread runs privileged.
- **Nov 5, 2026:** Added TFTP firmware updates outside the Week 3 task: in the
  architecture diagram, the daemon's link section, the security demos (the
  "Update gate" test) and the demo video. Enabled lwIP's TFTP server in CubeMX.
- **Nov 5, 2026:** Configured in CubeMX: the UART (USART1 on PA9 and PB7), the
  red and green LEDs on PI3 and PI2, the user button on PI11, HSE in bypass
  mode, QSPI flash size, clock and chip select time, the 48 MHz RNG clock, the
  FreeRTOS overflow and malloc-failed checks, and a 4096-byte `tcpip_thread`
  stack. Confirmed the board is `MB1191-B-04` with the Micron N25Q128A flash,
  and added docs for QSPI, oscillators and lwIP. Switched the PLL to HSE,
  keeping 216 MHz, and restored CAN retransmission and bus-off. Re-enabled the
  CAN interrupts, which had been dropped. Still open, in TODO.md: the QSPI MPU
  region, the `EthIf` stack and the hook bodies.
- **Nov 5, 2026:** Moved outstanding questions and the remaining CubeMX settings
  into [TODO.md](TODO.md). Weekly tasks stay here.
- **Nov 4, 2026:** Rechecked after the latest CubeMX regeneration. QSPI pins,
  the 32,768-byte heap, CAN retransmission, bus-off and the RNG are now in the
  code. Found that the MPU region also blocks the QSPI registers, which should
  fault at startup, and made that the first Week 1 fix. Settled three items from
  RM0385 and the schematic: HSE needs bypass mode, the Ethernet DMA can reach
  DTCM, and 25 MHz is a legal RNG clock.
- **Nov 4, 2026:** Cross-checked the docs against the `.ioc`, generated code,
  linker map and UM1907. Added fixes to Week 1: wrong QSPI pins, HSI as the
  clock source, the RNG clock, and undersized lwIP stacks. Noted that the MPU
  blocks memory-mapped QSPI, and that the RX buffers don't fit in SRAM2, so
  their placement is now an open decision.
- **Nov 4, 2026:** Did the first pass of the CubeMX setup and regenerated the
  code: CAN1 on PB8 and PB9, TIM6 as the HAL time base, final interrupt
  priorities, thread stacks, instruction cache on, and LD1 on PI1 for the blink
  test. It builds with no warnings but hasn't run on the board. Added the
  remaining settings to Week 1, including a heap too small for the lwIP threads.
  Pointed the build layout at the real CubeMX folder.
- **Nov 4, 2026:** Reflashed the on-board ST-LINK with J-Link firmware and
  confirmed an SWD connection to the Cortex-M7. Flashing, RTT, SystemView and
  UART aren't tested yet.
- **Nov 3, 2026:** Turned the data cache off, so DMA needs no MPU regions or
  cache maintenance, and turned the instruction cache on. Revisit only if crypto
  is too slow.
- **Nov 3, 2026:** Chose TFTP for loading firmware images over the network, kept
  off until an authenticated command turns it on. Added a 1-day task to Week 3.
- **Nov 3, 2026:** Checked CAN access against the board schematic. CAN1 is
  reachable on PB8 and PB9 but clashes with I2C1, so the ATECC608 moves to I2C2
  on PF0 and PF1, which still needs a physical wiring route. Added pin
  assignments, a CAN fallback on CN13, and a Week 1 hardware test. CAN is not
  yet tested on hardware.
- **Nov 3, 2026:** Switched from CMake and Ninja to hand-written Makefiles
  alongside CubeMX's, and added the build layout. Added `embedded_dev_tooling`
  as a submodule, with tools found through `PATH`. Added red and green version
  LEDs on two spare outputs. Separate docs now live in `documentation/`, so
  they're no longer out of scope.
- **Nov 2, 2026:** Made the kernel driver and overlay optional: only after the
  video is recorded, timeboxed to 2 to 3 days, and first to skip if behind.
- **Nov 2, 2026:** Applied time savers: removed Yocto, the H563 port, GitHub-run
  hardware tests, the Pi 4, classic SPI and separate design docs. Switched to a
  custom bootloader and Monocypher only. Moved CANopen and an unencrypted
  end-to-end link into Week 1, and timeboxed the ATECC608. Trimmed the attack
  demos to eight and added the daemon design. The kernel driver now targets the
  I2C IMU.
- **Nov 2, 2026:** Added attack demos for each crypto feature, with development
  time in Weeks 2 to 4. Refocused the demo video on five attacks.
- **Nov 2, 2026:** Revised against the Kepler posting. Removed all Verilog/HDL
  work and Pi-side CAN. Added CANopen input, a required Pi kernel driver and
  overlay, and early CI. Made Yocto low priority, committed to the ATECC608 for
  device identity, reordered priorities, and corrected technical details (QSPI,
  RDP level 1 and CI, rollback counter, flash layout, nonces, handshake, cache,
  H563 crypto).
- **Nov 2, 2026:** Plan created from Florian's original 4-week outline. Added
  weekly checklists, ground rules and NUCLEO-H563ZI sourcing notes.
