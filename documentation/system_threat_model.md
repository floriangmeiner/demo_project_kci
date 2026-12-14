# Threat Model and Security Requirements

**Status:** Draft for review (Nov 4, 2026)
**Scope:** STM32 "spacecraft" plus Linux "ground station" demo, framed as a
LEO satellite and its ground segment.

## 1. System framing

The STM32 board plays a small satellite bus computer. The Raspberry Pi plays
the ground station. Ethernet stands in for the RF space link, so anything a
radio eavesdropper or a rogue uplink transmitter could do, a host on the
Ethernet segment can do.

Three things about LEO shape the model:

- **The link is public.** Anyone with an antenna in the footprint can listen
  and transmit during a pass. The link must be treated as hostile.
- **There is no hands-on recovery after launch.** A bricked satellite is a
  lost satellite, so availability and safe fallback matter as much as
  secrecy. Every security check must fail to a known good image, never to a
  dead board.
- **Physical access happens before launch.** Integration, test and shipping
  sites are where hands touch the hardware. On orbit, the realistic threats
  arrive over the link or through a bad update.

The real-world analogue is CCSDS Space Data Link Security (SDLS, CCSDS
355.0-B): authenticated encryption, sequence numbers with an anti-replay
window, and managed keys. This demo is a small, honest version of that idea.

```text
Ground segment

+--------------------------+   signed image   +--------------------------+
| Signing host (offline)   |----------------->| Ground station (Pi 5)    |
|  Ed25519 signing key     |      (TB1)       |  Raspberry Pi OS daemon  |
+--------------------------+                  +------------+-------------+
                                                           ^
                 Ethernet link (TB2): encrypted telemetry  |
                 and commands, signed images over TFTP     |
                                                           v
Space segment (STM32F746G-DISCO)
+------------------------------------------------------------------------+
| Boot stage 1: immutable root of trust, holds the Ed25519 public key    |
|      | verifies boot stage 2                                           |
|      v                                                                 |
| Boot stage 2: copies QSPI slot A or B to internal flash, verifies the  |
|      | copy and its version                                            |
|      v                                                                 |
| Application (FreeRTOS, started by defaultTask)                         |
|                                                                        |
|   EthIf <--> tcpip_thread <--> linkTask --I2C (TB3)--> ATECC608        |
|                                session keys,          P-256 identity   |
|                                AEAD                   key              |
|                                   ^                                    |
|                                   | queues                             |
|                                   v                                    |
|                  CAN <--> canOpenTask                                  |
|                                                                        |
| Reachable from outside (TB4): SWD debug port, QSPI flash, I2C bus      |
+------------------------------------------------------------------------+
                  |
                  | CAN
                  v
          CANopen IO module
```

## 2. Assets

| ID | Asset                            | Property that matters           |
| -- | -------------------------------- | ------------------------------- |
| A1 | Firmware signing private key     | Confidentiality (offline only)  |
| A2 | Boot root of trust: boot stage 1 | Integrity, immutability         |
|    | and the public key it trusts     |                                 |
| A3 | Firmware images (A/B slots)      | Integrity, authenticity         |
| A4 | Anti-rollback version state      | Integrity, monotonic            |
| A5 | Device long-term link key        | Confidentiality, non-export     |
| A6 | Session keys and nonces          | Confidentiality, uniqueness     |
| A7 | Telecommands (uplink)            | Integrity, authenticity, fresh  |
| A8 | Telemetry (downlink)             | Integrity, then confidentiality |
| A9 | Satellite availability           | Must always boot something good |

Note that commands (A7) are the crown jewel of a real mission. A forged
command can deorbit or burn out a spacecraft; leaked telemetry usually
cannot. Integrity and freshness come before confidentiality.

## 3. Attackers

| ID | Attacker                     | Can do                            |
| -- | ---------------------------- | --------------------------------- |
| T1 | Link eavesdropper            | Read every frame on the link      |
| T2 | Active link attacker         | Inject, replay, reorder, drop,    |
|    | (rogue uplink)               | modify frames; impersonate either |
|    |                              | end                               |
| T3 | Malicious update             | Deliver a forged, corrupted or    |
|    |                              | old (validly signed) image        |
| T4 | Pre-launch physical access   | Probe SWD, I2C and QSPI buses;    |
|    | (integration site, supply    | read or rewrite external flash;   |
|    | chain)                       | attach a debugger                 |
| T5 | Compromised application task | Code execution in one FreeRTOS    |
|    | (bug in a parser)            | task; tries to reach keys, boot   |
|    |                              | code or other tasks               |

## 4. Trust boundaries

- **TB1, signing host to device.** Only images signed by A1 cross into the
  boot chain. The signing key never touches the device or the CI runner.
- **TB2, ground station to satellite.** The link. Nothing received is
  trusted until the AEAD tag and sequence number check pass.
- **TB3, application to secrets.** Application tasks may ask for crypto
  operations but should never read A5 directly.
- **TB4, outside world to chip.** Debug port, external QSPI flash and the
  I2C bus to the secure element are all reachable by T4.

## 5. Scope

**In scope:** T1, T2, T3, and T5 within what the MPU can enforce. T4 limited
to non-invasive access: a debugger on SWD, reading or rewriting QSPI flash,
sniffing or driving the I2C bus.

**Out of scope, stated as limits:**

- Invasive and lab attacks: voltage or clock glitching, laser fault
  injection, decapping, side-channel power analysis. RDP level 1 on STM32F2
  and F7 parts has published glitching bypasses; the demo says so rather
  than claiming protection it does not have.
- Compromise of the ground station host itself, and of the signing host.
- RF jamming and denial of service on the link (detected, not prevented).
- Radiation-induced upsets. These are a safety problem, not a security one,
  though signature checks and A/B fallback also catch a corrupted image.
- Key revocation and over-the-air rekeying (named as future work).

## 6. Requirements

Each requirement names the threats it answers.

| ID  | Requirement                                  | Threats      |
| --- | -------------------------------------------- | ------------ |
| R1  | Immutable boot stage 1 verifies a            | T3, T4       |
|     | signature on every image before running it   |              |
|     | (signed boot)                                |              |
| R2  | The trusted public key (or its hash) cannot  | T4, T5       |
|     | be rewritten after provisioning              |              |
| R3  | Reject any image older than the stored       | T3           |
|     | minimum version (anti-rollback); state is    |              |
|     | monotonic and survives power loss            |              |
| R4  | A/B slots with a confirm step; a failed or   | T3, A9       |
|     | unconfirmed image falls back, never bricks   |              |
| R5  | Verify images held in external QSPI after    | T4           |
|     | copying to internal flash, not before (no    |              |
|     | check-then-use gap)                          |              |
| R6  | Mutually authenticated handshake with        | T1, T2       |
|     | ephemeral keys (forward secrecy)             |              |
| R7  | AEAD on every frame (ChaCha20-Poly1305 or    | T1, T2       |
|     | AES-GCM); never reuse a nonce under one key  |              |
| R8  | Strict sequence numbers with a replay window | T2           |
|     | in both directions; rekey before wrap        |              |
| R9  | Keys and nonces from a true hardware RNG,    | T1, T2       |
|     | health-checked at start-up                   |              |
| R10 | Device long-term key is never readable by    | T4, T5       |
|     | the application or over the debug port       |              |
| R11 | Debug and readout locked at RDP level 1 in   | T4           |
|     | the "flight" build. **Never RDP level 2.**   |              |
| R12 | Boot stage 1 and key regions                 | T4, T5       |
|     | write-protected; MPU keeps app tasks out of  |              |
|     | boot and key RAM                             |              |
| R13 | Log security events (bad signature, replay,  | All          |
|     | bad tag, rollback attempt) to persistent     |              |
|     | storage and downlink them                    |              |

## 7. Hardware mapping

How well each candidate board meets each requirement. "SW" means done in
software with no hardware help. "Partial" means met against the in-scope
attackers but with a stated limit.

| Req | F746-DISCO + ATECC608          | STM32H573I-DK                    |
| --- | ------------------------------ | -------------------------------- |
| R1  | SW verify (Ed25519 or P-256)   | HW PKA verify; ST or OEM         |
|     |                                | immutable root of trust          |
| R2  | Key hash in OTP + write        | Provisioned into secure option   |
|     | protection on boot stage 1     | bytes and the RoT, then locked   |
| R3  | Partial, on purpose: erasable  | Counter in secure flash behind   |
|     | flash sector 3; OTP for        | TrustZone                        |
|     | production. See section 10     |                                  |
| R4  | MCUboot or custom, SW          | Same, plus OEMiRoT               |
| R5  | Copy QSPI to internal flash,   | Same, or OTFDEC decrypt-on-fly   |
|     | then verify                    |                                  |
| R6  | ECDH in ATECC608 (P-256) or    | HW PKA, keys in secure world     |
|     | X25519 in SW                   |                                  |
| R7  | SW ChaCha20-Poly1305           | HW AES-GCM                       |
| R8  | SW                             | SW                               |
| R9  | On-chip RNG                    | On-chip RNG                      |
| R10 | Partial: key stays in the      | Yes: secure world, plus SAES     |
|     | ATECC608, but the app can use  | with a hardware unique key       |
|     | it as an oracle                |                                  |
| R11 | RDP level 1 (partial,          | Product state "Closed" with a    |
|     | glitchable)                    | regression password              |
| R12 | Partial: WRP on boot stage 1;  | TrustZone + MPU                  |
|     | the MPU blocks code in RAM and |                                  |
|     | writes to flash, but every     |                                  |
|     | thread is privileged, so it    |                                  |
|     | doesn't separate threads       |                                  |
| R13 | Any board                      | Any board                        |

The F207 plus ATECC608 maps the same as the F746 column on every row, only
slower, so it is not listed separately (see the first note below).

Notes on the mapping:

- **The F207 adds nothing over the F746.** It is slower, has less RAM, and
  has no QSPI or crypto hardware (the crypto variant is the F217). Drop it.
- **ATECC608 bus exposure.** A T4 attacker on the I2C bus can talk to the
  secure element directly. Use the ATECC608's IO protection key to bind it
  to this MCU, and accept that the binding secret then sits in MCU flash
  under RDP level 1.
- **ATECC608 locking is irreversible.** Locking its config and data zones
  cannot be undone, which is the same class of step as RDP level 2. Buy a
  spare and write the config down before locking.
- **The H5 equivalent of the RDP rule.** H5 parts use product states instead
  of RDP levels. "Closed" can be regressed with a provisioned password;
  "Locked" is permanent. The ground rule becomes: **never set the "Locked"
  product state**, and never close the part before the regression password
  is provisioned and tested.
- **NUCLEO-H563ZI check.** As far as I know the H563 has TrustZone but not
  the AES, SAES and PKA blocks; those come with the H573. Worth confirming
  in the datasheet before ordering, since the plan lists the H563 as having
  hardware crypto.

## 8. Recommendation

Build on the **F746-DISCO plus ATECC608**. It meets every requirement
against the in-scope attackers, it is already owned, and it keeps the
schedule. Its two honest gaps are R10 (the app can use the key even
if it cannot read it) and R11 (RDP level 1 is glitchable). Both get stated
in the README as known limits, which is itself a good signal for the role.
A third gap, R3's erasable version counter, is a choice for the demo, not a
limit of the board; see [section 10](#10-version-counter).

Keep the **STM32H573I-DK** as the stretch port. It closes R10 and R11 with
TrustZone and lifecycle states, and that before-and-after comparison makes a
strong interview story. It does not justify a board change now unless it can
arrive this week.

## 9. Open questions

- Board choice: confirm the recommendation above, or switch now.
- Are you willing to lock an ATECC608 (irreversible), or should the demo
  run with an unlocked part and say so?
- Ed25519 in software for boot, or P-256 everywhere so boot and link share
  the ATECC608? P-256 everywhere is simpler; Ed25519 is faster in software.

## 10. Version counter

> **Known weakness, on purpose. This is a demo, not production.** The
> version counter is kept in erasable flash, so anyone who can erase that
> flash can lower it and reinstall an old, correctly signed image. A
> production build must keep it in OTP, as described below.

### Where the counter is stored

| | Demo (this repo) | Production (not built) |
| - | ---------------- | ---------------------- |
| Memory | STM32F746 internal flash | STM32F746 OTP area |
| Place | Sector 3, `0x08018000` to `0x0801FFFF`, 32 KB | Part of the 1 KB at `0x1FF0F000`, for example blocks 4 to 15 |
| Set in | `COUNTER_START`, `COUNTER_SIZE` and `COUNTER_SECTOR` in `mk/layout.mk` | A release build switch, not yet written |
| Written by | Boot stage 2 only, after a good check | Boot stage 2 only, after the application confirms itself |
| Erased by | `make counter-reset` (the J-Link), or any code that drives the flash controller | Nothing: OTP can't be erased |
| Room | 8,192 raises, then the sector is erased and starts again | About 192 raises for the life of the device |

The counter is not in QSPI flash, the ATECC608, backup SRAM or the image
header. The header holds only each image's own version, which the counter
is compared with.

### What the demo does

Boot stage 2 keeps the lowest application version it accepts in sector 3 of
internal flash, `0x08018000`, 32 KB. The sector is a list of 32-bit
records. Each record holds a version, inverted, so erased flash
(`0xFFFFFFFF`) reads as version 0. The counter is the highest version in
the list.

- Boot stage 2 reads the counter, then refuses an application whose version is
  lower, with `BOOT_IMAGE_TOO_OLD`. The version is read only after the
  signature check, so it can't be edited to get past the counter.
- After a good check, boot stage 2 writes the application's version into the
  next erased record if it is higher than the counter, then starts the
  application.
- `make counter-reset` erases sector 3 with the J-Link, which sets the
  counter back to 0. A board needs it once, before boot stage 2 first uses the
  counter, because sector 3 may still hold old code. Old code reads as a
  very high counter that refuses every image.

The code is `boot/src/boot_counter.c` (reading the records, with host unit
tests) and `boot/src/boot_counter_flash.c` (writing them on the board).

### Why erasable flash

- Every write to OTP is permanent. Testing the counter, and repeating the
  rollback demo, would use up OTP on the only board, with no way back.
- With sector 3, the rollback demo can be run as often as needed:
  `make counter-reset` puts the board back.

### What the counter compares

Since Dec 14 the version is the image's release tag, `vX.Y.Z` packed as
`X << 24 | Y << 16 | Z`, so every release raises the counter; see [Image
versions](build_system.md#image-versions). That's fine for erasable flash,
with 8,192 raises before the sector starts again.

In OTP it would not be. Each raise of an OTP counter uses bits for good, and
about 192 raises would last only as many releases. A production build
should keep a separate small security counter in the header, raised only
for a release that fixes a security problem, and compare that with the OTP
counter instead of the release version. Releases that only add features
then use no OTP, and an old image with a known flaw is still refused. Not
built for the demo.

### Weaknesses this leaves

| Weakness | Who can use it | Production answer |
| -------- | -------------- | ----------------- |
| Sector 3 can be erased, which lowers the counter to 0 | Anyone with the debugger (T4); code that can drive the flash controller (T5) | OTP, which can't be erased |
| When all 8,192 records are used, boot stage 2 erases the sector before writing; a reset in between loses the counter | Someone who can cut the power at that moment, after 8,192 raises | OTP isn't erased, so there is no window |
| The counter is raised before the application confirms itself | Nobody; but a bad update can't fall back to the older image | Raise it only after the confirm step (Slice 6) |
| A failed write still starts the application | Nobody; the counter just stays lower | Record the failure and report it in telemetry (R13) |

### How likely the erase is

Erasing sector 3 takes one of two things:

- **The debug port.** Someone connects a J-Link or another SWD or JTAG
  probe and erases the sector. In orbit, nobody can reach the debug port, so
  this attack needs access before launch (T4), at the integration site or
  in the supply chain. Readout protection level 1 (R11) and
  write protection (R12) are meant to close that window before launch.
- **Code on the STM32.** Any code running on the chip can unlock the flash
  controller and erase sector 3. Today that means boot stage 2, which only ever
  writes the counter, or a bug in the application that an attacker can use
  to run code (T5). The planned MPU setup blocks flash writes from the
  application, which narrows this.

**Today the risk is low.** The debug port can't be reached in orbit, and
nothing that arrives over the link writes flash.

**The TFTP update (Slice 7) changes that, and must be assessed then.** For
the first time, data from the ground (T3) decides what gets written to
flash, and the update code needs to erase and program flash to do it. Before
that slice is done, check:

- that the update path writes only to the inactive slot in QSPI, and can
  never erase or program internal flash sector 3, whatever the image's
  length, address or block number says;
- whether the code that writes flash is in the application, where an
  application bug could reach it, or only in boot stage 2;
- that the MPU still blocks flash writes from every application thread
  while an update runs;
- that a rejected or interrupted transfer leaves the counter unchanged;
- what an attacker who sends a correctly signed old image over TFTP sees:
  it must be refused as too old, as on the board on Dec 13.

If any of these fails, the erasable counter stops being a demo shortcut
and becomes a real way to roll the firmware back from the ground.

### What production should do with OTP

A production build would choose the OTP back end, for example with a
`make RELEASE=1` switch. **That switch doesn't exist in this repo**, and
nothing in it writes OTP. This is what it should do.

**The OTP area.** RM0385 describes 1,024 bytes of OTP at `0x1FF0F000`, in 16
blocks of 64 bytes, with 16 lock bytes from `0x1FF0F400`. Each bit can be
programmed from 1 to 0 once and never erased. Writing `0x00` to a block's
lock byte makes the whole block read-only. Check these addresses against
RM0385 before writing a single byte.

**The same records, without the erase.** Keep the record format the demo
uses: one 32-bit word per raise, holding the inverted version, and the
counter as the highest version written. `boot_counter_value()` reads OTP
words unchanged. Only two things differ:

- the records start in OTP, not at `0x08018000`;
- there is no erase. When every record is used, the counter stays at its
  last value, and boot stage 2 reports that it couldn't raise it.

Each word is written once, from erased to its value, which the flash
controller allows.

**Budget the space.** 1 KB is 256 words, shared with anything else kept in
OTP, such as the boot key's hash (R2). For example, blocks 0 and 1 could
hold the key hash and be locked, and blocks 4 to 15 the counter: 192
raises for the life of the device. Don't lock the counter's blocks, because
a locked block takes no more raises.

**Raise rarely, with a security version.** 192 raises is too few to raise on
every build. Give the header a separate security version, in its reserved
bytes, and raise that only when a release fixes a security flaw. Ordinary
releases keep the same security version, so they install without using
OTP.

**Raise only after the confirm step.** OTP can't be lowered. If boot stage 2
raised the counter before a new image proved itself, a bad update could
never fall back to the previous image. Raise it only after the application
confirms itself (R4, Slice 6), and keep the previous slot until then.

**Lock everything around it.** The counter is only as strong as the code
that reads it: write-protect boot stages 1 and 2 (R12), set readout
protection level 1 (R11, **never level 2**), and refuse the test boot key in
a release build.

**Test it on a spare board.** Every test write uses OTP for good. Run the
first release build on a board kept for the purpose, not on the
development board, and write down each word written.
