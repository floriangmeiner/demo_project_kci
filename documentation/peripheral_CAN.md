# CAN Peripheral

How CAN1 is set up on the STM32F746G-DISCO to talk to the CANopen IO module.

These values are from the CubeMX project (`kepler_demo_stm32f746g-disco.ioc`),
and `MX_CAN1_Init` matches them. Nothing has been tested on hardware.

## Settings

| Setting               | Value        | Result                                        |
| --------------------- | ------------ | --------------------------------------------- |
| CAN1 RX               | `PB8`        | CN7 pin 10 (D15)                              |
| CAN1 TX               | `PB9`        | CN7 pin 9 (D14)                               |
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

PB8 and PB9 also go to CN2 and the camera connector, with 2.7 kohm pull-ups to
3.3 V. Both connectors stay empty, and the transceiver needs 3.3 V logic. See
[Pin assignments](../PLAN.md#pin-assignments).

## Transceiver

The transceiver is a [Waveshare SN65HVD230 CAN
Board](https://www.waveshare.com/sn65hvd230-can-board.htm), built around TI's
SN65HVD230. Its schematic and TI's datasheet are in
[`vendors/waveshare/SN65HVD230_CAN_board/`](../vendors/waveshare/SN65HVD230_CAN_board/).

From the schematic (dated 2011; check the labels printed on your board):

| Board pin | Signal | SN65HVD230 pin | Connect to |
| --------- | ------ | -------------- | ---------- |
| P1 pin 1 | CAN_TX | 1 (D, driver input) | `PB9`, CN7 pin 9 |
| P1 pin 2 | CAN_RX | 4 (R, receiver output) | `PB8`, CN7 pin 10 |
| P1 pin 3 | GND | 2 (GND) | GND, CN6 pin 6 |
| P1 pin 4 | 3.3 V | 3 (VCC) | 3.3 V, CN6 pin 4 |
| can1 pin 2 | CANH | 7 | The module's CANH |
| can1 pin 1 | CANL | 6 | The module's CANL |

What this means for the board:

- **3.3 V logic, so it's safe on `PB8`.** The chip runs from the 3.3 V pin,
  and its receiver output swings only to that supply. The datasheet limits the
  D and R pins to VCC + 0.5 V.
- **It has a 120 ohm terminator, R2, across CANH and CANL,** soldered in with
  no jumper. So this board is one end of the bus, and the module's end needs
  its own 120 ohm. With both, CANH to CANL measures about 60 ohm with the power
  off.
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
terminals sit on the rail, so changing it changes which bit is which.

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
| Boot-up | Module to STM32, once at power-up | `0x704` | `00` |
| NMT start ("go operational") | STM32 to all nodes | `0x000` | `01 04` (or `01 00` for all nodes) |
| SDO request | STM32 to module | `0x604` | 8 bytes |
| SDO response | Module to STM32 | `0x584` | 8 bytes |
| TxPDO1, digital inputs (`0x6000`) | Module to STM32, when an input changes | `0x184` | 1 byte: inputs 1 to 6 |
| RxPDO1, digital outputs (`0x6200`) | STM32 to module | `0x204` | 1 byte: outputs 1 to 6 |
| RxPDO2, analog outputs (`0x6411`) | STM32 to module | `0x304` | 2 × 16 bits: KL4002 channels 1 and 2 |

PDOs only flow once the module is operational, after NMT start. Inputs are
sent when they change (event-driven, the default). Which bit belongs to which
terminal channel follows the rail order above; confirm it on the bench.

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
