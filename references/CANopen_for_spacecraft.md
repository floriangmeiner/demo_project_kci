# CANopen for Spacecraft: a Guide to ECSS-E-ST-50-15C

How European spacecraft use CAN and CANopen, explained for readers who know CAN
basics but haven't read the standard, and how this project's CAN link
compares.

Written on Dec 3, 2026, from the standard itself: **ECSS-E-ST-50-15C, Space
engineering: CANbus extension protocol, 1 May 2015**. ECSS publishes it free
on its [standard
page](https://ecss.nl/standard/ecss-e-st-50-15c-space-engineering-canbus-extension-protocol-1-may-2015/).
The PDF isn't stored in this repo, because it's copyrighted by ESA for the
members of ECSS. CEN publishes the same text as EN 16603-50-15. Clause numbers
below refer to the ECSS PDF, so you can look each one up.

## In one paragraph

The standard says how to use a CAN bus for on-board communication and control
on a spacecraft. It doesn't change CAN itself: the data link and physical
layer still follow ISO 11898-1 and ISO 11898-2 (2003 editions). On top of CAN
it recommends CANopen as the application layer, following CiA 301 version
4.2.0. It then restricts CANopen and adds what spacecraft need and CANopen
doesn't provide: a hardened physical layer, a **redundant pair of buses** with
a protocol for switching between them, and **spacecraft time distribution**.
It also defines a **minimal subset** for very simple nodes that can't afford a
full CANopen stack. As with all ECSS standards, a mission may tailor it.

## Background: ECSS, CAN and CANopen

- **ECSS** (European Cooperation for Space Standardization) writes the
  standards that ESA, European national agencies and industry use on space
  projects. Document names show the branch: `E` is engineering, `ST` means a
  standard, `50` is communications, and the final `C` is the issue.
- **CAN** (Controller Area Network, ISO 11898) defines layers 1 and 2: how
  frames with an 11-bit or 29-bit identifier and up to 8 data bytes are sent,
  arbitrated and checked. It says nothing about what the identifiers or bytes
  mean.
- **CANopen** (CiA 301, from CAN in Automation) is a higher layer protocol
  that gives them meaning. Each node has an **object dictionary** (OD): a
  table of everything it exposes, addressed by a 16-bit index and an 8-bit
  sub-index. Its messages are:

  | Object | What it does | In this project |
  | ------ | ------------ | --------------- |
  | NMT (network management) | The master starts, stops and resets nodes | NMT start to node 4 |
  | SDO (service data object) | Reads or writes one OD entry, with a reply | The smoke test's reads |
  | PDO (process data object) | Carries up to 8 bytes of live data, with no overhead | Inputs on TxPDO1, outputs on RxPDO1 |
  | SYNC | A broadcast tick that synchronous PDOs act on | Sent every 20 ms |
  | EMCY (emergency) | A node reports an error | Logged if received |
  | Heartbeat or node guarding | Shows that a node is alive, and its NMT state | Not used yet |
  | Boot-up | A node announces it has started | Answered with NMT start |

The standard picks CANopen because its redundancy handling is simple to build
on, and because Electronic Data Sheets (EDS files, CiA 306) make devices from
different suppliers interoperable (clause 4.6).

## How the standard is organised

| Clause | Subject | Normative |
| ------ | ------- | --------- |
| 1 to 3 | Scope, references, terms | - |
| 4 | Overview of every other clause | No, informative |
| 5 | Physical and data link layer | Yes |
| 6 | The CANopen layer: which CANopen services are required or optional | Yes |
| 7 | Time distribution | Yes |
| 8 | Bus redundancy management | Yes |
| 9 | Minimal CANopen subset for very simple nodes | Yes |
| 10 | Connectors and pin assignments | Yes |
| 11 | CANopen applicability matrix: CiA 301 item by item | Yes |
| Annex A | Electrical connectivity, including bus management and redundancy (A.4) | No, informative |

Clause 4 is the best place to start: about ten pages that summarise the rest.

## Communication model

The network is a strict master and slave arrangement (clause 4.5): one master
and up to 126 slave nodes. The master is the CANopen NMT master, and on a
redundant network it's also the **Redundancy Master** (clause 8.1). Every node
connects to both buses:

```text
Master (prime)      ──┬── CAN bus, nominal ───┬───────────────┬──
Master (redundant)  ──┼── CAN bus, redundant ─┼─────────┬─────┼──
                      │                       │         │     │
                      │                   Slave node i  Slave node j
                      │                   (both buses)  (both buses)
```

Only one master is active at a time, and in normal operation only one bus
carries traffic; the other is a cold spare (clause 4.8.1).

## Physical layer (clause 5)

Most of this clause tightens ISO 11898-2 where a spacecraft needs more.

- **Topology:** linear multi-drop, like any CAN bus. Equal cable lengths
  between devices, and equal stub lengths, are to be avoided, so reflections
  don't add up at one frequency. A stub may be at most a third of the
  network's critical length (clause 5.1).
- **Termination:** 120 Ω at each end of each bus. Terminators may not be built
  into slave nodes, so adding or removing a slave never changes the
  termination (clause 5.1.1.2).
- **Size:** each node's interface must work in a network of at least 64 nodes
  with ISO transceivers, or 32 with the RS-485 option (clause 5.1.3).
- **Cable:** shielded twisted pair, with the shield terminated as
  ECSS-E-ST-20-07 requires (clause 5.2.1).
- **Transceivers:** ISO 11898-2, or RS-485 transceivers wired so that they
  drive the bus only for dominant bits. The two kinds may never share a bus.
  Bus pins must withstand -10 V to +15 V relative to chassis ground, a node
  that transmits nonstop (a "babbling idiot") must be contained, and an
  unpowered node must not disturb the bus (clause 5.3).
- **Faults the bus must survive** (clause 5.3.3): a node unplugged, unpowered
  or losing ground; CAN_H or CAN_L broken; CAN_H or CAN_L shorted to ground,
  to a fault voltage or to each other, with communication resuming once the
  fault is removed; and the loss of one terminator. Some of these stop
  communication on that bus, which is what the redundant bus is for.
- **Isolation:** if a node isolates its bus interface, both the signals and
  the transceiver's supply are isolated (clause 5.3.4).
- **Bit rate:** every transceiver must support **1 Mbit/s**. A device that
  supports other rates must support them from this list, in order: 500, 250,
  then 125 kbit/s (clause 5.4).
- **Bit timing:** configurable time quanta and sample point, calculated with
  the method from an iCC 2012 CAN paper, choosing the option that allows the
  most propagation delay within the oscillator tolerance. The resynchronisation
  jump width must be configurable from 1 to the smaller of 4 and phase segment
  1. Nodes resynchronise only on recessive-to-dominant edges (clause 5.4.3).
- **Data link:** plain ISO 11898-1, so both 11-bit and 29-bit identifiers are
  allowed (clause 5.6).

## The CANopen layer (clause 6)

What a full node, as opposed to a minimal one, must implement:

| CANopen feature | Requirement | Clause |
| --------------- | ----------- | ------ |
| SDO | Optional. If present, as CANopen defines it. Configuration can be done on the ground from a PC instead | 6.1 |
| PDO | Required, as CANopen defines it | 6.2 |
| SYNC | Required for any device that communicates synchronously. Exactly one SYNC producer per network | 6.3, 6.9 |
| EMCY | Optional. If present, only for errors, with every CANopen error code | 6.4 |
| NMT module control | Required: start, stop, enter pre-operational, reset node, reset communication | 6.5.1 |
| Heartbeat | **Required.** Node guarding alone isn't enough, although CANopen allows either. Every slave consumes the Redundancy Master's heartbeat | 6.5.2 |
| Boot-up message | Required | 6.5.3 |
| NMT state machine | Required, as in CiA 301 | 6.5.4 |
| Device Configuration File | Required for every device, as CiA 306 defines it | 6.6 |
| Object dictionary | Required. It may be hard-coded if the node has no SDO | 6.8 |
| Built-in self-test | If a device has one, an OD object starts it and another holds the result | 6.7 |

Identifiers and node IDs get space-specific rules (clause 6.10):

- The **node ID is hard-coded** in the node and can only be changed in a
  special maintenance mode. The node doesn't communicate until a valid one is
  active.
- **No single point failure may make a node accept a wrong node ID or
  COB-ID** (the CAN identifier of a communication object). So the assignment
  needs protection, such as redundant straps in a connector.
- Node IDs and COB-IDs must stay changeable until system-level testing is
  complete, without requalifying the device.
- Hot-redundant nodes on the same bus must use different COB-IDs, so their
  messages can be told apart.

## Time distribution (clause 7)

CANopen has a TIME object, but the standard calls it inadequate for
spacecraft and replaces it with its own protocol built on PDOs (clause 4.7).

- **Time format:** a node that keeps time uses **Spacecraft Elapsed Time
  (SCET)** in the CCSDS Unsegmented time Code (CUC): a 32-bit count of
  seconds ("coarse time") and up to 24 bits of binary fractions of a second
  ("fine time"). Optionally it can use UTC in the CCSDS Day Segmented format
  (CDS): a 16-bit day, a 32-bit millisecond of the day and 16 bits of
  sub-milliseconds (clause 7.1).
- **Objects:** each such node has a Local SCET Set object, to set its time
  over the bus, and a Local SCET Get object, to read it back, or the UTC
  equivalents.
- **Basic protocol:** one Time Producer sends its time in the single
  **Spacecraft Time PDO**. Each consumer maps it to its Local SCET Set object,
  and reports its own time in its own Local Time PDO, so the master can check
  it (clause 7.2.2).
- **High-resolution protocol:** the time sent means "the time at the
  preceding SYNC". The producer samples its clock when the SYNC goes out, and
  each consumer samples its own when the SYNC arrives, so both refer to the
  same instant on the bus. The SYNC producer and the Time Producer must be
  separate entities. The standard notes that microsecond accuracy is possible
  at 1 Mbit/s (clauses 4.7.1 and 7.2.3).

CUC is the same format CCSDS uses for time in Space Packet secondary headers,
so a spacecraft can carry one time base from its CAN bus to the ground link.

## Bus redundancy (clause 8)

This is the part that ISO 11898 and CANopen leave out entirely.

### Two ways to build a node

- **Selective bus access:** one CAN controller, switched between the two
  buses, so the node talks on one bus at a time. The application chooses
  which (clause 8.2.3).
- **Parallel bus access:** one CAN controller per bus, so the node can use
  both at once. The Redundancy Master uses this to listen to the spare bus
  passively (clause 8.2.2).

Both may be used in the same system. The scheme in the standard is for a
**cold-redundant** bus pair. Hot or warm redundancy, and redundancy of nodes
rather than buses, are left to each application (clause 4.8.1).

### Parameters

Each node keeps these in its object dictionary, writable over SDO so they can
be changed after a failure investigation (clause 8.3.1):

| Index | Sub-index | Name | Meaning |
| ----- | --------- | ---- | ------- |
| `0x1016` | 1, or one per slave in the master | Consumer heartbeat time | Longest gap allowed between heartbeats from a node, in ms |
| `0x1017` | - | Producer heartbeat time | How often this node sends its own heartbeat, in ms |
| `0x2000` | 1 | Bdefault | The bus to use after power-on or reset |
| `0x2000` | 2 | Ttoggle | How many consumer heartbeat times to listen on one bus before switching |
| `0x2000` | 3 | Ntoggle | How many times to switch before giving up |
| `0x2000` | 4 | Ctoggle | How many switches have been made |

### The protocol

The master decides which bus is active simply by **sending its heartbeat on
it**, and slaves follow that heartbeat (clauses 8.3.2 and 8.3.3):

1. At power-on, a node uses bus `Bdefault`, sends its boot-up message there,
   and enters pre-operational.
2. The master sends its heartbeat periodically on the active bus. Each slave
   sends its own heartbeat on the bus it believes is active.
3. To switch buses, the master stops its heartbeat on one bus and starts it
   on the other.
4. A slave that misses the master's heartbeat for `Ttoggle` heartbeat times
   enters pre-operational, which stops its PDOs, and switches bus. It may
   first send an EMCY.
5. On the new bus it starts its heartbeat and waits for an NMT message from
   the master. Any NMT message on a bus marks that bus as active.
6. Without an NMT message it keeps toggling, up to `Ntoggle` times, then stays
   on the bus it ended on. With an even `Ntoggle`, that's `Bdefault`.
7. Once it finds the active bus, it saves that bus as the new `Bdefault`, and
   the master commands it back to operational.

Entering pre-operational while switching keeps a node from sending PDOs on
the wrong bus or half-way through a switch, without stopping its application.

```text
Slave, normal operation on bus A
        │
        │ master heartbeat missing for Ttoggle × consumer heartbeat time
        v
Enter pre-operational (PDOs stop), optionally send EMCY
        │
        v
Switch to bus B, start own heartbeat, listen for NMT ◄──────────┐
        │                                                       │
        ├── NMT message received ──> bus B is active,           │
        │                            Bdefault := B,             │
        │                            master sets operational    │
        │                                                       │
        └── nothing for Ttoggle ──> switch again, if fewer ─────┘
                                    than Ntoggle switches so far
```

## The minimal subset (clause 9)

This is for "highly asymmetrical" systems: a capable master and very simple
slaves, such as sensors or actuators with little processing power and no need
for in-flight reconfiguration. The object dictionary can be **hard-coded** and
not reachable by SDO, but an EDS file still has to describe it.

- **Objects:** 4 transmit and 4 receive PDOs, NMT error control and SYNC,
  using the default identifiers (transmit PDO 1 at `0x180` plus the node ID,
  and so on). Nothing else is needed (clause 9.3).
- **Only the master starts an exchange** (clause 9.4.1). There are two kinds:
  - an **unconfirmed command**: the master sends a PDO and the slave doesn't
    answer;
  - a **telemetry request**: the master sends a PDO naming what it wants, and
    the slave answers with a data PDO. A SYNC may trigger the answer instead.
- **PDOs use transmission type 254** (manufacturer specific), with no inhibit
  time, no event timer and no remapping of any kind (clauses 9.4.2 to 9.4.5).
- **Forbidden on slaves:** NMT module control (so slaves need no state
  machine), the TIME object, EMCY messages and the boot-up message. A slave
  that gets a malformed message ignores it rather than replying with an SDO
  abort (clauses 9.4.6 to 9.4.9).
- **Heartbeat may still be used,** so even minimal slaves can follow the bus
  redundancy protocol (clause 9.4.9.1).

## Connectors (clause 10)

| Connector | Use | Pins |
| --------- | --- | ---- |
| MIL-C D38999 Series III, shell A, layout 35 (6 pins), configuration B | Both buses in one connector | 1 CAN_H and 2 CAN_L nominal; 4 CAN_H and 5 CAN_L redundant |
| MIL-C D38999 Series III, shell A, layout 98 (3 pins), configuration D | One bus per connector, keyed N for the primary and A for the secondary | 1 CAN_H, 2 CAN_L |
| 9-pin D-sub, as CiA 303-1 | ISO transceivers | 2 CAN_L, 3 CAN_GND, 7 CAN_H; 6 GND and 9 CAN_V+ optional |
| 9-pin D-sub, custom | RS-485 option, both buses | 1 and 6 nominal, 9 and 5 redundant |

Units carry receptacles with male contacts, and cables carry plugs with
female contacts (clause 5.2.2).

## How this project compares

| Topic | ECSS-E-ST-50-15C | This project now |
| ----- | ---------------- | ---------------- |
| Physical layer | ISO 11898-2, 120 Ω at both ends, none inside slaves | ISO 11898-2 (SN65HVD230), with a 120 Ω resistor across the coupler's bus connector |
| Bit rate | 1 Mbit/s mandatory; 500 kbit/s allowed as an extra | 500 kbit/s, set by the coupler |
| Bus redundancy | Two buses, heartbeat-based switching | One bus |
| Master role | One NMT master, also SYNC producer and Redundancy Master | The STM32: NMT start and SYNC every 20 ms |
| Node monitoring | Heartbeat, mandatory | None yet. The coupler's heartbeat is off (`0x1017` is 0); the master watches for PDOs instead |
| Boot-up | Required for full nodes, forbidden in the minimal set | The coupler sends one; the master answers with NMT start |
| PDOs | CANopen PDOs; type 254 in the minimal set | Synchronous PDOs (type 1) |
| Time | SCET (CUC) or UTC (CDS), in a Spacecraft Time PDO | None on CAN. The link's Status packet carries uptime in ms, not CUC |
| Node ID | Hard-coded, protected against single faults | DIP switches on the coupler (node 4) |
| Configuration files | A DCF or EDS for every device | Beckhoff provides the coupler's EDS; the STM32 has none |

### Talking points for an interview

- **The project already follows the standard's master pattern:** one master
  that owns NMT and is the only SYNC producer, with synchronous PDOs for
  process data.
- **Heartbeat is the natural next step,** and Slice 5 needs it anyway:
  enable the coupler's producer heartbeat (`0x1017`) and consume it in the
  master. It's also the basis of the standard's redundancy protocol.
- **Redundancy is possible on this hardware.** The STM32F746 has two CAN
  controllers, CAN1 and CAN2, so it could act as a parallel-access Redundancy
  Master with a second transceiver and bus. The coupler has one CAN port, so
  it couldn't follow, but the master side could be shown.
- **Time ties to the CCSDS link.** Changing the Status packet's uptime to
  CUC, and distributing it on CAN in a Spacecraft Time PDO, would give one
  time base from the CAN bus to the ground.
- **The minimal subset supports the hand-written master.** Clause 9 accepts
  hard-coded object dictionaries and fixed PDO mappings for simple nodes,
  which is how `app/src/canopen_master.c` works on the master side. A full
  stack such as CANopenNode is the route to a compliant full node; see
  [TODO.md](../TODO.md#extensions-after-the-project).

## Implementations and further reading

- [ESA: CAN - Controller Area Network
  Bus](https://www.esa.int/Enabling_Support/Space_Engineering_Technology/Onboard_Computer_and_Data_Handling/CAN_-_Controller_Area_Network_Bus),
  ESA's overview page.
- [Open source implementation of the ECSS CAN bus extension protocol for
  CubeSats](https://indico.esa.int/event/162/contributions/1195/attachments/1176/1389/artur_scholz.pdf),
  a presentation at an ESA workshop.
- [HW/SW stacks for ECSS
  CAN](https://indico.esa.int/event/22/contributions/1984/attachments/1695/1987/1_-_HWSW_stacks_for_ECSSCAN.pdf),
  ESA-supported hardware and software developments.
- [CANopen library demonstration on SAMV71
  MCU](https://indico.esa.int/event/276/contributions/4537/attachments/3473/4601/W41_-_CANopen_library_demonstration_on_SAMV71_MCU.pdf),
  an ESA-funded CANopen library for space microcontrollers.
- [ECSS-E-ST-50-15C compliant CAN for space systems (MSc
  dissertation)](https://fenix.tecnico.ulisboa.pt/downloadFile/1126295043838962/MsC_Dissertation.pdf),
  a worked implementation.
- [CANopenNode](https://github.com/CANopenNode/CANopenNode), the open-source
  CANopen stack considered as an extension for this project.

These were found on Dec 3, 2026 but not read in full; everything above comes
from the standard itself.

Related documents in this repo:

- [peripheral_CAN.md](../documentation/peripheral_CAN.md): this project's
  CAN bus, transceiver, coupler and CANopen master.
- [link_protocol.md](../documentation/link_protocol.md): the CCSDS Space
  Packet link, whose time field could become CUC.
