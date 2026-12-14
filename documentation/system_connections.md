# System Connections

Every pin set up in the CubeMX project (`kepler_demo_stm32f746g-disco.ioc`),
traced from the MCU outward, so each net can be walked from end to end.

Traced on Dec 2, 2026, after CAN1 moved to CN13 and the ATECC608 to I2C1, from
the [B-04
schematic](../vendors/st_microelectronics/stm32f746g-disco/MB1191_B-04/mb1191-f746ngh6-b04-schematic.pdf)
(MB1191 B-04) and the [Waveshare SN65HVD230 CAN board
schematic](../vendors/waveshare/SN65HVD230_CAN_board/SN65HVD230-CAN-Board-Schematic.pdf).
Only pins in the `.ioc` are listed. If the `.ioc` changes, update this file.

## How to read a path

```text
(U5A.B15 PA12 OTG_FS_P) -> R125 -> USB_FS1_P -> (CN13.3 DP)
 |       |    |            |       |             |      |
 |       |    |            |       |             |      label on the pin
 |       |    |            |       |             RefDes.Pin
 |       |    |            |       net label after the series part
 |       |    |            series part
 |       |    net label at the MCU pin
 |       port name
 RefDes.Pin (U5 ball)
```

- A bracketed group is one pin: RefDes.Pin, then its port or pin name, then any
  net labels on it. Labels joined by `=` are the same net under different
  names, such as `ARD_D15 = EXT_SCL = DCMI_SCL`.
- Bare names between brackets are series parts (resistors, solder bridges) or
  net labels, in the order the signal passes them.
- `wire` is a jumper wire we added, not a board trace.
- The **Branches** column lists other places the same net goes, such as
  pull-ups, filter capacitors and unused connectors. A branch starts at the
  MCU pin unless it says otherwise.
- `WS:` marks parts on the Waveshare CAN board, whose RefDes overlap the
  DISCO's (both have a `P1`). `AF:` marks pins and parts on the Adafruit
  ATECC608 breakout.
- U5 is the STM32F746NGH6, drawn as two units on schematic page 3: U5A (ports
  A, B, C, H, J, K) and U5B (ports D, E, F, G, I).
- SB means solder bridge. "Open" means not fitted by default.

## CAN1

| `.ioc` signal | Path, MCU outward | Branches |
| ------------- | ----------------- | -------- |
| CAN1_TX | (U5A.B15 PA12 OTG_FS_P) -> R125 0 Ω -> USB_FS1_P -> (CN13.3 DP) -> wire, green -> (WS:P1.1 CAN_TX) -> (WS:U1.1 D) | U18 on both sides of R125: OTG_FS_P -> (U18.C3 D+out), USB_FS1_P -> (U18.C1 D+in) |
| CAN1_RX | (U5A.C15 PA11 OTG_FS_N) -> R132 0 Ω -> USB_FS1_N -> (CN13.2 DM) -> wire, white -> (WS:P1.2 CAN_RX) -> (WS:U1.4 R) | U18 on both sides of R132: OTG_FS_N -> (U18.D3 D-out), USB_FS1_N -> (U18.D1 D-in) |

U18 is an EMIF02-USB03F2 USB filter. With R125 and R132 fitted, its 33 Ω
series resistors are bypassed, so it only adds ESD diodes to GND and up to
20 pF per line. CN13.1 (VBUS) and CN13.4 (ID) stay unconnected in the cable.
WS:U1 is the SN65HVD230. Its bus side, CANH (WS:U1.7) and CANL (WS:U1.6), goes
to WS:can1 pins 2 and 1. See [peripheral_CAN.md](peripheral_CAN.md#transceiver)
and [CAN wiring](../PLAN.md#can-wiring).

## I2C1

| `.ioc` signal | Path, MCU outward | Branches |
| ------------- | ----------------- | -------- |
| I2C1_SCL | (U5A.A7 PB8 ARD_D15 = EXT_SCL = DCMI_SCL) -> (CN7.10 SCL/D15) -> wire -> (AF:SCL) | R54 2.7 kΩ to 3V3; AF:R5 10 kΩ to VCC; EXT_SCL -> (CN2.3); DCMI_SCL -> R1 100 Ω -> (P1.28) camera; SB1 (open) -> (CN5.6 A5) |
| I2C1_SDA | (U5A.B4 PB9 ARD_D14 = EXT_SDA = DCMI_SDA) -> (CN7.9 SDA/D14) -> wire -> (AF:SDA) | R46 2.7 kΩ to 3V3; AF:R4 10 kΩ to VCC; EXT_SDA -> (CN2.1); DCMI_SDA -> R2 100 Ω -> (P1.27) camera; SB4 (open) -> (CN5.5 A4) |

AF is the Adafruit #4314 breakout with the ATECC608B, at 7-bit address `0x60`.
Its VCC comes from the breadboard's 3.3 V rail. CN2 and the camera connector
(P1) stay empty, or whatever is plugged in shares the bus. See [ATECC608
wiring](../PLAN.md#atecc608-wiring).

## USART1 (virtual COM port)

| `.ioc` signal | Path, MCU outward | Branches |
| ------------- | ----------------- | -------- |
| USART1_TX | (U5A.E15 PA9) -> R64 0 Ω -> VCP_TX -> SB13 -> STLINK_RX -> (U14.13 PA3) | R63 (not fitted) -> OTG_FS_VBUS |
| USART1_RX | (U5A.B5 PB7 VCP_RX) -> SB12 -> STLINK_TX -> (U14.12 PA2) | None |

U14 is the on-board STM32F103 debugger, which now runs J-Link firmware. It
passes the UART to the PC over USB on CN14.

## SWD (debug)

| `.ioc` signal | Path, MCU outward | Branches |
| ------------- | ----------------- | -------- |
| SYS_JTMS-SWDIO | (U5A.A15 PA13 SWDIO) -> SB17 -> T_JTMS -> (U14.27 PB14) | From T_JTMS: R127 100 Ω -> T_SWDIO_IN -> (U14.25 PB12) |
| SYS_JTCK-SWCLK | (U5A.A14 PA14 SWCLK) -> SB14 -> T_JTCK -> (U14.26 PB13) | None |

## QUADSPI

| `.ioc` signal | Path, MCU outward | Branches |
| ------------- | ----------------- | -------- |
| QUADSPI_CLK | (U5A.M5 PB2) -> R44 0 Ω -> QSPI_CLK -> (U3.6 C) | None |
| QUADSPI_BK1_NCS | (U5A.B6 PB6 QSPI_NCS) -> (U3.1 S#) | R57 10 kΩ to 3V3 |
| QUADSPI_BK1_IO0 | (U5B.N10 PD11 QSPI_D0) -> (U3.5 DQ0) | None |
| QUADSPI_BK1_IO1 | (U5B.M10 PD12 QSPI_D1) -> (U3.2 DQ1) | None |
| QUADSPI_BK1_IO2 | (U5B.A3 PE2 QSPI_D2) -> (U3.3 DQ2/Vpp/W#) | None |
| QUADSPI_BK1_IO3 | (U5B.M11 PD13 QSPI_D3) -> (U3.7 DQ3/HOLD#) | None |

U3 is the N25Q128A13EF840E QSPI flash (schematic page 7).

## ETH (RMII)

| `.ioc` signal | Path, MCU outward | Branches |
| ------------- | ----------------- | -------- |
| ETH_REF_CLK | (U5A.N2 PA1 RMII_REF_CLK) -> (U9.14 nINT/REFCLKO) | R77 4.7 kΩ to 3V3 |
| ETH_MDIO | (U5A.P2 PA2 RMII_MDIO) -> (U9.12 MDIO) | R65 1.5 kΩ to 3V3 |
| ETH_MDC | (U5A.M3 PC1 RMII_MDC) -> (U9.13 MDC) | None |
| ETH_CRS_DV | (U5A.R3 PA7 RMII_CRS_DV) -> R66 33 Ω -> (U9.11 CRS_DV/MODE2) | After R66: R67 4.7 kΩ to 3V3 |
| ETH_RXD0 | (U5A.N5 PC4 RMII_RXD0) -> R69 33 Ω -> (U9.8 RXD0/MODE0) | After R69: R70 4.7 kΩ to 3V3 |
| ETH_RXD1 | (U5A.P5 PC5 RMII_RXD1) -> R71 33 Ω -> (U9.7 RXD1/MODE1) | After R71: a 4.7 kΩ strap, probably R73 (the drawing is unclear) |
| ETH_TX_EN | (U5B.B8 PG11 RMII_TX_EN) -> (U9.16 TXEN) | None |
| ETH_TXD0 | (U5B.B3 PG13 RMII_TXD0) -> (U9.17 TXD0) | None |
| ETH_TXD1 | (U5B.A4 PG14 RMII_TXD1) -> (U9.18 TXD1) | None |

U9 is the LAN8742A Ethernet PHY (schematic page 12). It connects to the RJ45
jack, CN8, through differential pairs that the MCU doesn't touch. The pull-ups
on the PHY side of R66, R69 and R71 set the PHY's mode when it starts up.

## RCC (clocks)

| `.ioc` signal | Path, MCU outward | Branches |
| ------------- | ----------------- | -------- |
| RCC_OSC_IN | (U5A.G1 PH0) -> R30 100 Ω -> OSC_25M -> (X2.3 OUT) | From OSC_25M: R78 100 Ω -> (U9.5 XTAL1/CLKIN) |
| RCC_OSC_OUT | (U5A.H1 PH1) -> not connected | None |
| RCC_OSC32_IN | (U5A.E1 PC14) -> R32 0 Ω -> (X3.1) | At X3.1: C13 4.7 pF to GND |
| RCC_OSC32_OUT | (U5A.F1 PC15) -> R31 0 Ω -> (X3.2) | At X3.2: C12 4.7 pF to GND |

X2 is a 25 MHz oscillator (NZ2520SB-25.00M) that drives both the MCU and the
Ethernet PHY. That's why HSE runs in bypass mode and `PH1` is left free. X3 is
the 32.768 kHz crystal (NX3215SA). See
[core_oscillators.md](core_oscillators.md).

## GPIO

| `.ioc` signal | Path, MCU outward | Branches |
| ------------- | ----------------- | -------- |
| LD1 (`GPIO_Output`) | (U5B.D14 PI1 ARD_D13) -> SB8 -> R59 510 Ω -> (LD1.1 A) -> LD1.2 -> GND | (CN7.6 SCK/D13) |
| EXT_LD_GN (`GPIO_Output`) | (U5B.C14 PI2 ARD_D8) -> (CN7.1 D8) -> series resistor -> green LED -> GND | None |
| EXT_LD_RD (`GPIO_Output`) | (U5B.C13 PI3 ARD_D7) -> (CN4.8 D7) -> series resistor -> red LED -> GND | None |
| B1_USER (`GPIO_Input`) | (U5B.F3 PI11 B_USER) -> SB6 -> R18 10 kΩ -> (B1.3) -> B1.4 -> VDD | After SB6: C10 100 nF to GND; at B1.3: R19 10 kΩ to GND |

B1's pins 2 and 3 are joined, and so are pins 1 and 4. See
[peripheral_GPIO.md](peripheral_GPIO.md) for the button and LED circuits.
