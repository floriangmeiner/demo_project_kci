# CAN Peripheral

How CAN1 is set up on the STM32F746G-DISCO to talk to the CANopen IO module.

These values are from the CubeMX project (`kepler_demo_stm32f746g-disco.ioc`),
and `MX_CAN1_Init` matches them. Tested on hardware on Nov 29, 2026, on
`PB8` and `PB9`, and again on Dec 2 after moving to `PA11` and `PA12`: see
[Smoke test](#smoke-test).

## Settings

| Setting               | Value        | Result                                        |
| --------------------- | ------------ | --------------------------------------------- |
| CAN1 RX               | `PA11`, AF9  | CN13 pin 2 (micro-USB D-)                     |
| CAN1 TX               | `PA12`, AF9  | CN13 pin 3 (micro-USB D+)                     |
| APB1 clock            | 54 MHz       | Clock source for CAN1                         |
| Prescaler             | 6            | 111.1 ns per time quantum (TQ)                |
| Time segment 1        | 15 TQ        | With the 1 TQ sync segment, 16 TQ before the sample |
| Time segment 2        | 2 TQ         | 2 TQ after the sample                         |
| Sync jump width       | 1 TQ         | CubeMX default; fine for a short bus          |
| Bit time              | 18 TQ, 2 µs  | Exactly 500 kbit/s                            |
| Sample point          | 16/18        | 88.9%                                         |
| Mode                  | Normal       | Sends and receives on the real bus            |
| Automatic retransmission | Enabled   | A frame that hits an error or loses arbitration is sent again |
| Automatic bus-off management | Enabled | The controller can rejoin the bus after heavy errors |

CAN1 moved from `PB8` and `PB9` on the Arduino header to CN13 on Dec 2, to free
I2C1 for the ATECC608. A micro-USB plug cable connects CN13 to the
transceiver: D+ (green) to CAN_TX, D- (white) to CAN_RX, VBUS not connected.
On the board, the lines pass a USB filter, U18, which doesn't affect CAN. Keep
USB_OTG_FS disabled, and never plug a USB cable into CN13. See [CAN
wiring](../PLAN.md#can-wiring) and
[system_connections.md](system_connections.md#can1).

## Transceiver

The transceiver is a [Waveshare SN65HVD230 CAN
Board](https://www.waveshare.com/sn65hvd230-can-board.htm), built around TI's
SN65HVD230. Its schematic and TI's datasheet are in
[`vendors/waveshare/SN65HVD230_CAN_board/`](../vendors/waveshare/SN65HVD230_CAN_board/).

From the schematic (dated 2011; check the labels printed on your board):

| Board pin | Signal | SN65HVD230 pin | Connect to |
| --------- | ------ | -------------- | ---------- |
| P1 pin 1 | CAN_TX | 1 (D, driver input) | `PA12`, CN13 pin 3 (D+) |
| P1 pin 2 | CAN_RX | 4 (R, receiver output) | `PA11`, CN13 pin 2 (D-) |
| P1 pin 3 | GND | 2 (GND) | Breadboard GND rail |
| P1 pin 4 | 3.3 V | 3 (VCC) | Breadboard 3.3 V rail |
| can1 pin 2 | CANH | 7 | The module's CANH |
| can1 pin 1 | CANL | 6 | The module's CANL |

What this means for the board:

- **3.3 V logic, so it's safe on `PA11`.** The chip runs from the 3.3 V pin,
  and its receiver output swings only to that supply. The datasheet limits the
  D and R pins to VCC + 0.5 V.
- **It has a 120 ohm terminator, R2, across CANH and CANL,** soldered in with
  no jumper. So this board is one end of the bus, and the module's end needs
  its own 120 ohm. With both, CANH to CANL measures about 60 ohm with the power
  off.
- **Never fit a jumper on the can1 header.** It's the bus connection, CANH on
  pin 2 and CANL on pin 1, not a termination jumper. A jumper there shorts
  CANH to CANL, bypassing R2 and taking down the whole bus. This happened on
  Nov 29; see [Smoke test](#smoke-test).
- **Slope control, not high-speed mode.** R1, 10 kohm from the Rs pin to
  ground, slows the bus edges to about 15 V/µs, which reduces electrical
  noise. The datasheet gives 70 to 125 ns of delay from D to the bus in this
  mode, small next to the 2 µs bit at 500 kbit/s. Connecting Rs straight to
  ground would give high-speed mode, which only matters near 1 Mbit/s.
- **No standby control.** Rs is tied to ground through R1, so the
  transceiver is always on. Standby would need Rs pulled up to 3.3 V.
- **Vref (pin 5) isn't connected.** It's an optional VCC/2 reference output.

## CANopen module

The CANopen IO module is a Beckhoff BK5120 CANopen Bus Coupler with Bus
Terminals. Manuals are in [`vendors/beckhoff/`](../vendors/beckhoff/), one
folder per part; the coupler's is `bk5120/bk51x0en.pdf` (version 3.3.0), cited
below as "the BK51x0 manual".

### Hardware configuration

Left to right, as built on Nov 28, 2026:

| Position | Part | What it is | Channels |
| -------- | ---- | ---------- | -------- |
| 0 | BK5120 | CANopen Bus Coupler | - |
| 1 to 3 | KL1002 (3×) | Digital input, 24 V DC | 2 each, 6 in total |
| 4 | KL2012 | Digital output, 24 V DC, 0.5 A | 2 |
| 5, 6 | KL2032 (2×) | Digital output, 24 V DC, 0.5 A | 2 each |
| 7 | KL9100 | Potential feed terminal, 24 V DC | - |
| 8 | KL4002 | Analog output, 0 to 10 V | 2 |
| 9 | KL9010 | End terminal | - |

That's 6 digital inputs, 6 digital outputs and 2 analog outputs. The order
matters: the coupler maps the channels into its process data in the order the
terminals sit on the rail, so changing it changes which bit is which. Input
_n_ is bit _n_ − 1 of the input byte, and output _n_ is bit _n_ − 1 of the
output byte (confirmed on Nov 29).

What's wired to the inputs:

| Input | Terminal | Bit | Wired to | Reads |
| ----- | -------- | --- | -------- | ----- |
| 3 | Second KL1002, channel 1 | `0x04` | Momentary push button | 1 while pressed |
| 5 | Third KL1002, channel 1 | `0x10` | E-stop, normally closed contact | 1 at rest, 0 when pressed |
| 6 | Third KL1002, channel 2 | `0x20` | E-stop, normally open contact | 0 at rest, 1 when pressed |

The E-stop's two contacts disagree when the wiring is sound: `0x10` at rest,
`0x20` when pressed. Both on, or both off for longer than a moment, means a
broken wire or a stuck contact.

The contacts are break-before-make: while the E-stop moves, the normally
closed one opens before the normally open one closes, so both read 0 for a
moment. Seen on the board on Dec 3 with `kepler-ground watch`, as one
20 ms CANopen cycle with inputs `0x00`, both on pressing and on releasing.
So a check for a wiring fault has to allow a short both-off window, around
100 ms, before it reports one.

The push button isn't debounced: on Dec 3 some presses showed as pulses of
one 20 ms cycle, which could be contact bounce. Telemetry shows each change
as it is, which is fine for showing inputs, but anything a press triggers
needs debouncing first.

### Settings

The BK5120 is set with 8 DIP switches, read only at power-up (BK51x0 manual,
sections 4.2 and 4.3). Change them with the power off.

| Switches | Sets | Set to | Value |
| -------- | ---- | ------ | ----- |
| 1 to 6 | Node ID, binary: switch 1 is 2^0, switch 6 is 2^5; 0 isn't allowed | Only switch 3 on | **Node ID 4** |
| 7, 8 | Bitrate: 0 0 auto, 1 0 500 kbit/s, 0 1 250 kbit/s, 1 1 125 kbit/s | 7 on, 8 off | **500 kbit/s** |

All 8 switches, 1 to 8: `0010 0010`. The bitrate matches CAN1's.

| Item | Value | Source |
| ---- | ----- | ------ |
| Supply | 24 V DC (−15 % to +20 %), on the coupler's 24 V and 0 V terminals; the outputs and the KL4002 run from the power contacts, fed with 24 V | BK51x0 manual, technical data |
| Bus connector | 5-pin open style: pin 2 CAN-L, pin 3 screen, pin 4 CAN-H, pin 1 CAN GND (optional), pin 5 unused | Section 3.3.3.9 |
| Termination | None on the coupler. Beckhoff's ZS1052-3000 connector has a switchable one, but it's an option. **Fit a 120 ohm resistor across pins 2 and 4** | Section 3.3.3.9 and the BK5120 description |
| CAN GND | Optional, as the bus connection is isolated. Connecting pin 1 to the STM32's GND gives both transceivers a common reference, which the manual recommends | Section 3.3.3.9 |
| Profile | CiA 401 (DS401 version 1): digital inputs at `0x6000`, digital outputs at `0x6200`, analog outputs at `0x6411` | Object directory |
| Heartbeat | Off by default: producer heartbeat time `0x1017` is 0. The coupler answers node guarding without setup | Object `0x1017` |

### Frames to expect at node ID 4

Default CANopen identifiers are a function code plus the node ID (BK51x0
manual, default identifiers):

| Frame | Direction | ID | Data |
| ----- | --------- | -- | ---- |
| Boot-up | Module to STM32, at power-up and about 3.8 s after an NMT reset | `0x704` | `00` |
| SYNC | STM32 to all nodes | `0x080` | None |
| NMT start ("go operational") | STM32 to all nodes | `0x000` | `01 04` (or `01 00` for all nodes) |
| SDO request | STM32 to module | `0x604` | 8 bytes |
| SDO response | Module to STM32 | `0x584` | 8 bytes |
| TxPDO1, digital inputs (`0x6000`) | Module to STM32, after each SYNC on this unit | `0x184` | 1 byte: inputs 1 to 6 |
| RxPDO1, digital outputs (`0x6200`) | STM32 to module, applied at the next SYNC on this unit | `0x204` | 1 byte: outputs 1 to 6 |
| RxPDO2, analog outputs (`0x6411`) | STM32 to module | `0x304` | 2 × 16 bits: KL4002 channels 1 and 2 |

PDOs only flow once the module is operational, after NMT start. The manual's
default is event-driven PDOs (transmission type 255): inputs are sent when they
change, and outputs apply as they arrive. **This unit's PDOs are set to
synchronous instead** (transmission type 1, saved in the coupler before it
came to this project). It sends its inputs, and applies the outputs it has
received, only when a SYNC arrives:

| Object | Value read on Nov 29 | Meaning |
| ------ | -------------------- | ------- |
| `0x1400` sub-index 1 | `0x204` | RxPDO1 COB-ID, the default |
| `0x1400` sub-index 2 | 1 | RxPDO1 applied at every SYNC |
| `0x1600` | 1 object: `0x62000108` | RxPDO1 carries `0x6200` sub-index 1, 8 bits |
| `0x1800` sub-index 1 | `0x184` | TxPDO1 COB-ID, the default |
| `0x1800` sub-index 2 | 1 | TxPDO1 sent at every SYNC |
| `0x1001` | 0 | Error register: no errors |

So the CANopen master either sends SYNC regularly, or sets both transmission
types to 255 over SDO. A change made over SDO lasts until the next reset,
unless it's saved with object `0x1010`, which changes the coupler's
configuration for good. Decided Dec 3: the master sends SYNC every 20 ms and
leaves the coupler's saved configuration alone.

### CANopen master

`app/src/canopen_master.c` runs in `canOpenTask` in every build, since Dec 3.
It's the minimal master Slice 2 needs, polled with no CAN interrupts:

- **Every 20 ms:** it sends the outputs on RxPDO1 (`0x204`), then a SYNC
  (`0x080`). At the SYNC the coupler applies the outputs and answers with its
  inputs on TxPDO1 (`0x184`). Sampling every 20 ms catches a short press of
  the push button, and sending the outputs every cycle restores them within
  one cycle if the coupler restarts.
- **NMT start only, no SDO:** it sends NMT start at power-up, whenever the
  coupler sends a boot-up frame, and every second while no inputs arrive. So a
  coupler powered up late or restarted is picked up without resetting the
  STM32.
- **Online or offline:** the coupler counts as offline after 200 ms without
  inputs. This is logged only; reporting it in telemetry is Slice 5. See
  [Messages the firmware logs](tracing_systemview.md#messages-the-firmware-logs)
  for what the master logs.
- **Filter:** CAN1's filter bank 0 accepts only `0x184`, `0x704` (boot-up)
  and `0x084` (EMCY), so other traffic can't fill the 3-frame receive FIFO.
- **No acknowledging node:** frames left in the transmit mailboxes are
  aborted when all three are full, so a missing coupler can't block the
  master.

It shares the inputs and outputs with `linkTask` through `app/src/io_state.c`;
see [Rules for threads](middleware_RTOS.md#rules-for-threads). Tested Dec 3
over UDP from the laptop: Set outputs changed the outputs byte, and Status
reported the inputs.

### Smoke test

`app/src/can_smoke.c`, run from `canOpenTask`, is a temporary test of the bus
and the coupler, now replaced by the [CANopen master](#canopen-master). Since
Dec 2 it's
off by default, so `canOpenTask` is free for the application; run it with
`make flash CAN_SMOKE=1`. It never returns, so the master doesn't run in that
build. It prints each step and every frame to
`/dev/ttyACM0` at 115200 8N1:

1. Listens for 1 s.
2. Sends NMT reset communication and waits up to 10 s for the boot-up frame.
3. Reads the device type, the input and output counts, the RxPDO1 and
   TxPDO1 settings, and the error register over SDO.
4. Sends NMT start, then asks for the NMT state by node guarding.
5. Then, every 500 ms: sends one output bit on RxPDO1, moving along the six
   outputs, followed by a SYNC, and prints the inputs that come back. Every
   10 s it also prints the CAN error counters and the NMT state, and reads
   back the output byte the coupler holds.

Results on Nov 29, 2026:

| Check | Result |
| ----- | ------ |
| Boot-up after NMT reset communication | `0x704` `00`, after 3.8 s |
| Device type (`0x1000`) | `0x000B0191`: CiA 401 with digital inputs, digital outputs and analog outputs |
| Input bytes, output bytes, analog outputs | 1, 1 and 2 |
| NMT state after start | Operational (`05`, then `85` with the toggle bit) |
| Outputs | The coupler holds each value sent, and the output LEDs walk along the rail |
| Inputs | The push button and both E-stop contacts show on `0x184` |
| Errors | TEC and REC 0 throughout, no EMCY frames |

On Dec 2 the same test passed again with CAN1 on `PA11` and `PA12` through
CN13.

Problems found on the way, on Nov 29:

- **No loop from TX back to RX at first.** CAN1's last error code was "bit
  dominant", and driving `PB9` low by hand left `PB8` high. The cause was a
  jumper on the transceiver board's can1 header, which shorted CANH to CANL.
  With the bus shorted, the transceiver can't drive a dominant level, so its
  receiver always reads recessive. Removing the jumper fixed it.
- **The boot-up frame came after the first 2 s timeout.** The coupler takes
  about 3.8 s to answer an NMT reset, so the timeout is now 10 s.
- **The outputs didn't change, and no inputs arrived,** because the PDOs are
  synchronous; see above. The test now sends a SYNC after each output frame.

Inputs are only sampled at each SYNC, so with SYNC every 500 ms a short
button press can be missed.

## Bitrate

The CANopen module must use the same bitrate. The BK5120 is set to 500
kbit/s; see [Settings](#settings-1). Other standard rates keep the same
segments and change only the prescaler:

| Bitrate    | Prescaler |
| ---------- | --------- |
| 500 kbit/s | 6         |
| 250 kbit/s | 12        |
| 125 kbit/s | 24        |

## Sample point

The sample point is the moment in each bit when a node reads the bus as 0 or 1.
Sampling late gives the signal time to travel the bus and settle. Sampling too
late leaves little time after the sample to correct for clock differences
between nodes.

This matters for CANopen for three reasons:

- **Every node reads the same bus.** Nodes acknowledge and arbitrate within a
  single bit, so their timing has to line up. Very different sample points eat
  into that margin, and can show up as error frames that are hard to diagnose.
- **CANopen sets a common target.** CAN itself doesn't fix a sample point, so
  devices from different vendors could disagree. CiA 301 is reported to
  recommend 87.5%, and CANopen devices are normally set close to that. Published
  tables give 85% to 90% as the valid range at 500 kbit/s. This comes from
  secondary sources, not CiA 301 itself.
- **The module's value is fixed by its vendor.** We can only adjust our side, so
  staying near 87.5% is the best way to match a module we don't control.

We use 88.9% because exactly 87.5% isn't available with this clock. The 54 MHz
clock gives 108 clock cycles per bit, and 87.5% needs a TQ count divisible by 8,
which can't divide 108 evenly. 18 TQ can, and 88.9% is within the published
range. A short bench bus has plenty of margin either way.

## Clock accuracy

Every CAN bit is timed from the APB1 clock, so nodes need accurate clocks to
stay in step. The PLL now runs from HSE, fed by X2, the board's 25 MHz
oscillator, rather than HSI, the chip's internal RC oscillator, which is much
less accurate. The system clock stays at 216 MHz and APB1 at 54 MHz, so the
settings above didn't change. See [core_oscillators.md](core_oscillators.md).

- **HSE mode:** choose "BYPASS Clock Source". In the B-04 schematic
  (`mb1191-f746ngh6-b04-schematic.pdf`, PDF page 3), X2 is a complete oscillator
  module (NZ2520SB) whose output drives `PH0` through R30, and `PH1` isn't
  connected. Crystal mode expects a crystal across both pins. See
  [core_oscillators.md](core_oscillators.md).
- **PLL values:** M = 25, N = 432, P = 2 and Q = 9 give 216 MHz, and 48 MHz on
  the PLLQ output.

## Interrupts

All four CAN1 interrupts are enabled at priority 5, under System Core > NVIC.
Priority 5 is the limit set by `configLIBRARY_MAX_SYSCALL_INTERRUPT_PRIORITY`,
so their handlers may call FreeRTOS `FromISR` functions.

The firmware's use of each one is planned, and node ID values depend on the
module.

| Interrupt       | Fires when                          | What it's for                                                  | HAL callback                                  |
| --------------- | ----------------------------------- | -------------------------------------------------------------- | --------------------------------------------- |
| `CAN1_TX_IRQn`  | A transmit mailbox finishes         | Tells the CANopen task it can send the next NMT or SDO request | `HAL_CAN_TxMailbox0CompleteCallback` (also 1, 2) |
| `CAN1_RX0_IRQn` | A frame is waiting in FIFO 0        | SDO responses from the module (`0x580` + node ID), carrying input states | `HAL_CAN_RxFifo0MsgPendingCallback`  |
| `CAN1_RX1_IRQn` | A frame is waiting in FIFO 1        | Heartbeats from the module (`0x700` + node ID), used to detect a lost module | `HAL_CAN_RxFifo1MsgPendingCallback` |
| `CAN1_SCE_IRQn` | The error state or bus status changes | Counts errors and reports bus-off in telemetry, such as during a wiring fault | `HAL_CAN_ErrorCallback`            |

Using two receive FIFOs keeps heartbeats separate, so a burst of SDO traffic
can't delay or overflow the frames that show the module is still alive.

Handlers should stay short: copy the frame, pass it to the CANopen task through
a queue, and return. CANopen logic runs in the task, not the interrupt.

## Code needed beyond CubeMX

CubeMX enables the interrupts in the NVIC, but the firmware still has to:

1. Call `HAL_CAN_ConfigFilter` to send SDO responses to FIFO 0 and heartbeats to
   FIFO 1. **Without a filter, CAN1 receives nothing.**
2. Call `HAL_CAN_ActivateNotification` for each interrupt source used.
3. Call `HAL_CAN_Start`.

## How the `.ioc` stores these settings

`MX_CAN1_Init` has both of these on:

- **`AutoRetransmission = ENABLE`.** The `.ioc` stores this as `NART=ENABLE`,
  which looks backwards. The name comes from the hardware's "no automatic
  retransmission" bit, but CubeMX labels the setting "Automatic Retransmission",
  and the HAL clears that bit when this is enabled.
- **`AutoBusOff = ENABLE`.** The `.ioc` stores this as `ABOM=ENABLE`.

## Sources

- [Beckhoff: CANopen baud rate and bit
  timing](https://infosys.beckhoff.com/content/1033/el6751/2519212043.html)
- [ST community: bxCAN bit time configuration on
  STM32](https://community.st.com/t5/stm32-mcus/can-bxcan-bit-time-configuration-on-stm32-mcus/ta-p/689864)
- [CANpie: CAN bit timing
  reference](https://canpie.sourceforge.net/page.api_bitiming.html)
- [Zephyr commit on CiA 301 sample point
  defaults](https://mirrors.sustech.edu.cn/git/12411711/zephyr/-/commit/fba27b4bde47e97175adf87c8bcd06aadcd8a43b)
