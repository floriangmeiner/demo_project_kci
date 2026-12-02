# STM32 Secure Telemetry Link

A demo project built to show that I can do the work described in Kepler
Communications' [Embedded Software Designer
role](https://jobs.lever.co/kepler/accae2f6-7ffe-49a8-a485-ee9c13421c95) in
Toronto.

An STM32 board plays the "spacecraft" and a Raspberry Pi 5 plays the "ground
station". The STM32 boots only signed firmware, reads digital I/O from a CANopen
module over CAN, and sends that state to the Pi over an encrypted, authenticated
Ethernet link. The Pi displays the state and can send commands back to set the
module's outputs.

**Status (Dec 2, 2026):** in progress; Slice 1, bring-up, is done. The core
(encrypted link, link attacks and signed boot) is due Dec 18, 2026, and the full
demo Jan 22, 2027. CAN, Ethernet, QSPI, I2C1, the UART, the LEDs, the user
button and the MPU are configured in CubeMX, and the generated code builds with
no warnings. The on-board debugger runs J-Link firmware. The current build, with
the MPU, fault reporting and an LD1 heartbeat, flashes and runs on the board,
and answers pings over Ethernet in about 0.5 ms. Deliberate MPU violation tests
all raise the expected faults. It's traced with SEGGER SystemView, and sends a
boot line over the UART to the virtual COM port. A CAN smoke test drives the
Beckhoff CANopen module's outputs and reads its inputs, and a read-only probe
wakes the ATECC608B secure element on I2C1. No other application code exists
yet, so everything below describes the planned design. See [PLAN.md](PLAN.md)
for the schedule and [TODO.md](TODO.md) for open questions.

## Documentation

| Document                                                                    | What it covers                                            |
| --------------------------------------------------------------------------- | --------------------------------------------------------- |
| [Plan](PLAN.md)                                                             | Schedule, materials, build layout and security demos      |
| [To do](TODO.md)                                                            | Outstanding questions and unfinished setup work           |
| [Build system](documentation/build_system.md)                               | Build and flash commands, tools, outputs and CubeMX regeneration |
| [Build dependency map](documentation/build_dependency_map.md)               | Charts of how the makefiles, targets, files and variables connect |
| [Tracing with SystemView](documentation/tracing_systemview.md)              | Recording threads and interrupts, logging, plotting and timing with SEGGER SystemView |
| [Known issues](documentation/known_issues.md)                               | Behavior with a known cause, and how to work around it    |
| [Boot](documentation/system_boot.md)                                               | The three programs, slots A and B, and boot checks        |
| [Cryptography](documentation/system_cryptography.md)                               | What each cryptographic technique does and why it's used  |
| [Memory](documentation/system_memory.md)                                           | Flash and RAM layout, and where keys and images live      |
| [Threat model](documentation/system_threat_model.md)                               | Assets, attackers, trust boundaries and security requirements |
| [System connections](documentation/system_connections.md)                     | Every `.ioc` pin traced from the MCU outward, net by net  |
| [Cortex-M7](documentation/core_cortexM7.md)                                 | Instruction cache, core interface settings and the MPU    |
| [Oscillators](documentation/core_oscillators.md)                            | Crystals vs. crystal oscillators, clock sources and HSE setup |
| [NVIC](documentation/core_NVIC.md)                                          | Interrupt priorities and the FreeRTOS limit               |
| [FreeRTOS middleware](documentation/middleware_RTOS.md)                     | Threads, stack sizes, priorities and thread rules         |
| [lwIP middleware](documentation/middleware_LWIP.md)                         | lwIP threads, key settings and the CubeMX stack-size unit problem |
| [lwIP call flow](references/lwIP_call_flow.md)                              | Sequence diagrams of the lwIP send and receive paths      |
| [Ethernet peripheral](documentation/peripheral_ETH.md)                      | Ethernet settings, DMA tradeoffs, memory and caches       |
| [CAN peripheral](documentation/peripheral_CAN.md)                           | CAN1 pins, the SN65HVD230 transceiver board, bit timing, sample point and interrupts |
| [QSPI peripheral](documentation/peripheral_QSPI.md)                         | QSPI settings, the flash size code, clock and pins        |
| [UART peripheral](documentation/peripheral_UART.md)                         | What the UART is for, USART1 settings and DMA options        |
| [GPIO peripheral](documentation/peripheral_GPIO.md)                         | GPIO pin settings and the LD1 wiring                      |
| [Job mapping](documentation/job-description-to-project-mapping.md)          | What part of the project covers each posting requirement  |
| [Reference books](references/ebooks/reference_books.md)                     | Books used for this project, cited in IEEE style          |
| [License](licensing/LICENSE)                                                | MIT, covering this project's own work only                |
| [Third-party notices](licensing/third-party-notices.md)                     | Third-party software and documents, their licenses and owners |
| [Third-party material](vendors/README.md)                                   | Datasheets, schematics and other documents kept for reference, and who owns them |

## What the demo shows

- A change on a CANopen input appears in a terminal stream on the Pi, updated
  every 500 ms, with stale data clearly flagged.
- A command from the Pi sets a CANopen output over the encrypted link.
- Attacks fail visibly: a tampered firmware image, an old signed image, a
  replayed command, and a man-in-the-middle during the handshake are all
  rejected, and a packet capture shows only ciphertext.

## Hardware architecture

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

The cryptography is explained in
[documentation/system_cryptography.md](documentation/system_cryptography.md).

## How the project maps to the job description

See
[documentation/job-description-to-project-mapping.md](documentation/job-description-to-project-mapping.md)
for a table of what part of the project covers each requirement in the posting.

## Optional: Linux kernel integration

If time remains after the demo video is recorded, I'll add a minimal out-of-tree
I2C kernel driver and device tree overlay for an IMU on the Pi 5. This is my
first kernel work, so it's timeboxed to protect the core demo.

## Out of scope

- VHDL, Verilog and any FPGA programming
- Yocto image
- GUI
- Hardware tests triggered from GitHub Actions; these run locally with pytest
