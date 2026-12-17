# Link Protocol

The packet format between the STM32 ("spacecraft") and the ground station,
carried over UDP. Each packet is a CCSDS Space Packet with a small payload of
our own.

## Why CCSDS

CCSDS, the Consultative Committee for Space Data Systems, writes the data and
communication standards that space agencies and satellite operators share.
Its Space Packet is the usual container for spacecraft telemetry (TM), the
data a spacecraft sends down, and telecommands (TC), the commands the ground
sends up. Ground tools such as Yamcs, OpenC3 COSMOS and XTCE-based systems
decode it. On a real spacecraft the packets travel inside CCSDS link-layer
frames over radio. Here, UDP over Ethernet takes that role, and the packet
layer, the part flight software builds and parses, stays the same. The header
costs 6 bytes and has no options, so following the standard adds almost
nothing.

## Status

Draft, Dec 2, 2026, for Slice 2 (unencrypted). Slice 3 adds encryption and
authentication; see [Security (Slice 3)](#security-slice-3). Dec 16 adds
Update, Update report and Install for firmware updates over TFTP (Slice 7),
the Refused result, and Slots and Slots report, a read-only view of the
images on the board. The firmware doesn't answer Slots yet (Dec 17).

The STM32's encoder and decoder are in `app/src/link_packet.c`, tested on the
PC against the [test vectors](#test-vectors) with `make test`. The firmware
doesn't use them yet: it still sends the bring-up heartbeat described in
[peripheral_ETH.md](peripheral_ETH.md#udp-link).

## Conventions

The key words "MUST", "MUST NOT", "SHOULD" and "MAY" are to be read as
described in BCP 14 (RFC 2119 and RFC 8174) when, and only when, they appear
in all capitals.

- **Byte order:** every multi-byte field is big-endian (network byte order),
  as in CCSDS.
- **Bit numbering:** the diagrams number bits from 0, the most significant bit
  of the first byte, as CCSDS and IETF diagrams do. In C, bit 0 of a diagram
  is `0x80` of the first byte.
- **Fixed layout:** fields have fixed sizes and offsets, with no padding and
  no variable-length encoding.
- **Terms:** *TM* (telemetry) flows from the STM32 to the ground station. *TC*
  (telecommand) flows from the ground station to the STM32. *Sender* and
  *receiver* refer to a single packet.

## Transport

- One UDP datagram carries exactly one Space Packet. Packets MUST NOT be split
  across datagrams or combined in one.
- Both ends use UDP port 5005.
- The STM32 is `10.1.1.123`. The ground station's address is fixed at build
  time in `app/inc/link.h`. The STM32 MUST discard datagrams from any other
  address.
- The largest packets are the Hello reply, 139 bytes, and the secured Slots
  report, 132 bytes, far below Ethernet's 1500, so packets never fragment.

## Packet structure

```text
+----------------------+--------------------------+-------------------+
| Primary header       | Secondary header         | User data         |
| 6 bytes, always      | 4 bytes, TM only         | depends on APID   |
+----------------------+--------------------------+-------------------+
                       |<---------- Packet data field ------------->|
```

### Primary header

This is the CCSDS Space Packet primary header, unchanged from CCSDS 133.0-B-2
section 4.1.3.

```text
 0                   1                   2                   3
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
+-----+-+-+---------------------+---+---------------------------+
| Ver |T|S|        APID         |SF |     Sequence count        |
+-----+-+-+---------------------+---+---------------------------+
|          Data length          |
+-------------------------------+
```

| Field | Bits | Value |
| ----- | ---- | ----- |
| Ver: packet version number | 3 | MUST be `000` |
| T: packet type | 1 | `0` for TM, `1` for TC |
| S: secondary header flag | 1 | `1` for TM, `0` for TC |
| APID: application process ID | 11 | Identifies the packet type; see [APIDs](#apids) |
| SF: sequence flags | 2 | MUST be `11` (unsegmented) |
| Sequence count | 14 | See [Sequence counts](#sequence-counts) |
| Data length | 16 | Bytes in the packet data field, minus 1 |

The Data length field counts everything after the primary header, minus one,
as CCSDS defines it. A packet of N bytes has Data length N - 7.

### Secondary header

Every TM packet has a 4-byte secondary header. TC packets have none.

```text
 0                   1                   2                   3
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
+---------------------------------------------------------------+
|                          Uptime (ms)                          |
+---------------------------------------------------------------+
```

| Field | Bits | Value |
| ----- | ---- | ----- |
| Uptime | 32 | Milliseconds since the STM32 booted, when the packet was built. Wraps after about 49.7 days. |

CCSDS leaves the secondary header's content to each mission. This is not a
CCSDS time code (CUC or CDS), because the STM32 has no clock set to real time.

### Sequence counts

- Each sender keeps one 14-bit count per APID, starting at 0 when it starts
  and incrementing by 1 for each packet it sends with that APID. After 16383
  it wraps to 0.
- In Slice 2, the receiver uses the count only to detect lost packets and to
  match acknowledgements to commands. It MUST NOT reject a packet because of
  its count.
- The count is not a nonce and gives no replay protection: it repeats every
  16384 packets, about 2.3 hours of status packets. Slice 3 adds its own
  64-bit counter for that.

## APIDs

| APID | Name | Type | Direction | Packet size | When |
| ---- | ---- | ---- | --------- | ----------- | ---- |
| `0x010` | Status | TM | STM32 to ground | 22 bytes | Every 500 ms, and when an input changes |
| `0x020` | Set outputs | TC | Ground to STM32 | 8 bytes | On request |
| `0x021` | Command acknowledgement | TM | STM32 to ground | 15 bytes | After each TC, except a valid Keep-alive |
| `0x022` | Keep-alive | TC | Ground to STM32 | 7 bytes | Every 1 s |
| `0x023` | Update | TC | Ground to STM32 | 10 bytes | Starts a firmware update |
| `0x024` | Update report | TM | STM32 to ground | 80 bytes | When the slot is ready for TFTP, and when an update ends or fails |
| `0x025` | Install | TC | Ground to STM32 | 7 bytes | Installs the image an update received |
| `0x026` | Slots | TC | Ground to STM32 | 7 bytes | On request |
| `0x027` | Slots report | TM | STM32 to ground | 108 bytes | Answers a Slots |
| `0x030` | Hello | TC | Ground to STM32 | 39 bytes | Starts the handshake; see [link_security.md](link_security.md#handshake) |
| `0x031` | Hello reply | TM | STM32 to ground | 139 bytes | Answers a Hello |
| `0x032` | Finish | TC | Ground to STM32 | 102 bytes | Completes the handshake. Not acknowledged |

APID `0x7FF` is reserved by CCSDS for idle packets and MUST NOT be used. The
other values are free for later slices, such as CANopen data in Slice 5.

### 0x010 Status

The STM32 sends one every 500 ms, and also as soon as Inputs changes, so a
short press shows on the ground. The next regular one follows 500 ms after
that. User data, after the secondary header:

```text
 0                   1                   2                   3
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
+---------------+---------------+-------------------------------+
|    Inputs     |    Outputs    |      Commands accepted        |
+---------------+---------------+-------------------------------+
|      Commands rejected        |           Bad tags            |
+-------------------------------+-------------------------------+
|           Replays             |       Failed handshakes       |
+-------------------------------+-------------------------------+
```

| Field | Bits | Value |
| ----- | ---- | ----- |
| Inputs | 8 | The CAN module's digital inputs 1 to 6, in bits 7 to 2 (`0x01` to `0x20`), 1 = on. Bits 1 and 0 (`0xC0`) are 0. |
| Outputs | 8 | The CAN module's digital outputs 1 to 6, in bits 7 to 2 (`0x01` to `0x20`), 1 = on. Bits 1 and 0 (`0xC0`) are 0. |
| Commands accepted | 16 | TCs accepted since boot, not counting valid Keep-alives; wraps at 65535 |
| Commands rejected | 16 | TCs rejected since boot, including invalid Keep-alives; wraps at 65535 |
| Bad tags | 16 | TCs refused since boot because their tag was wrong or they weren't secured; stops at 65535 |
| Replays | 16 | TCs refused since boot because their sequence number wasn't new; stops at 65535 |
| Failed handshakes | 16 | Handshakes that failed at the STM32 since boot; stops at 65535 |

Data length is 15. The last three fields are the security counters; see
[Counters](link_security.md#counters) for what each counts, and why they stop at
65535 rather than wrap. Until Dec 10, Status ended after Commands rejected, with
Data length 9. Inputs is the byte the module last sent in its TxPDO1, and
Outputs the byte the STM32 last sent it in RxPDO1, both unchanged. Outputs is
what the STM32 commanded: the module doesn't report its outputs back. See
[peripheral_CAN.md](peripheral_CAN.md) for what is wired to each input.

### 0x020 Set outputs

Sets some or all of the outputs. User data:

```text
 0                   1
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5
+---------------+---------------+
|     Mask      |     Value     |
+---------------+---------------+
```

| Field | Bits | Value |
| ----- | ---- | ----- |
| Mask | 8 | The outputs to change, with the same bits as Outputs in Status |
| Value | 8 | The new state of each output selected by Mask |

Data length is 1. Outputs not selected by Mask keep their state. Bits outside
the defined outputs MUST be 0 in both fields.

### 0x021 Command acknowledgement

The STM32 sends one for each TC it receives from the ground station's address
that passes the checks in [Receiving a packet](#receiving-a-packet) up to and
including the packet type, except a valid Keep-alive. User data, after the
secondary header:

```text
 0                   1                   2                   3
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
+-------------------------------+-------------------------------+
|          TC APID              |       TC sequence count       |
+---------------+---------------+-------------------------------+
|    Result     |
+---------------+
```

| Field | Bits | Value |
| ----- | ---- | ----- |
| TC APID | 16 | The APID of the TC, in the low 11 bits; the top 5 bits are 0 |
| TC sequence count | 16 | The TC's sequence count, in the low 14 bits; the top 2 bits are 0 |
| Result | 8 | See below |

| Result | Meaning |
| ------ | ------- |
| `0` | Accepted and carried out |
| `1` | Unknown APID |
| `2` | Wrong Data length for the APID |
| `3` | Invalid value, such as a reserved bit set |
| `4` | Refused: valid, but not possible now, such as an Install with no image received |

Data length is 8. Result `4` was added on Dec 16, for Update and Install.

### 0x022 Keep-alive

Tells the STM32 that the ground station is there. The ground station sends one
every 1000 ms, whether or not it sends anything else. User data:

```text
 0 1 2 3 4 5 6 7
+---------------+
|   Reserved    |
+---------------+
```

| Field | Bits | Value |
| ----- | ---- | ----- |
| Reserved | 8 | MUST be 0 |

Data length is 0, because a packet data field can't be empty.

- A valid Keep-alive is neither acknowledged nor counted in Status, so it
  doesn't flood the link or the command counters. An invalid one is rejected
  and acknowledged like any other TC.
- The STM32 considers the ground station lost when it has received no valid
  TC of any kind for 3000 ms, and found again at the next valid TC. In this
  version it only logs the change. What it should do then, such as turning
  the outputs off, is still to decide; see [TODO.md](../TODO.md).

### 0x023 Update

Starts a firmware update: the STM32 erases the slot that doesn't hold the
last good image, then turns on its TFTP server for one transfer. See
[peripheral_ETH.md](peripheral_ETH.md#loading-firmware-images-with-tftp).
User data:

```text
 0                   1                   2                   3
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
+---------------------------------------------------------------+
|                         Length (bytes)                        |
+---------------------------------------------------------------+
```

| Field | Bits | Value |
| ----- | ---- | ----- |
| Length | 32 | The size of the signed image that will be sent, 1 to 1,048,576, the size of a slot |

Data length is 3.

- The STM32 acknowledges it at once, before the erase, with Result `0`. It
  answers `3` if Length is out of range, and `4` while another update is
  running or while an image is on trial, not yet confirmed.
- It then erases only the 4 KB subsectors that Length needs, and sends an
  Update report with State Ready once the TFTP server is on, or Erase failed.
- An Update cancels an image received earlier but not yet installed.

### 0x024 Update report

The STM32 sends one when the slot is ready for the TFTP transfer, and one
when the update ends, whether it succeeded or not. User data, after the
secondary header:

```text
 0                   1                   2                   3
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
+---------------+---------------+-------------------------------+
|     State     |     Slot      |   Bytes received (high 16)    |
+---------------+---------------+-------------------------------+
|    Bytes received (low 16)    |    SHA-512, bytes 0 and 1     |
+-------------------------------+-------------------------------+
|                    SHA-512, bytes 2 to 63 ...                 |
+---------------------------------------------------------------+
```

| Field | Bits | Value |
| ----- | ---- | ----- |
| State | 8 | See below |
| Slot | 8 | The slot being written: `0` for A, `1` for B |
| Bytes received | 32 | Image bytes received over TFTP so far |
| SHA-512 | 512 | With State Received, the SHA-512 of the slot's first Length bytes, read back from the flash. Otherwise all zeros |

| State | Name | Meaning |
| ----- | ---- | ------- |
| `0` | Ready | The slot is erased and the TFTP server is on, for one write |
| `1` | Received | The transfer ended with exactly Length bytes, written and read back |
| `2` | Erase failed | The erase failed; the TFTP server stays off |
| `3` | Write failed | Programming the flash failed during the transfer |
| `4` | Incomplete | The transfer ended, or stopped for 10 s, with fewer than Length bytes |
| `5` | Too long | The sender sent more than Length bytes; the transfer was stopped |
| `6` | Timed out | No transfer started within 60 s of Ready; the TFTP server is off |

Data length is 73. After any State but Ready the TFTP server is off again.
Only Received allows an Install. The ground station compares the SHA-512
with its own hash of the file it sent before it sends Install.

### 0x025 Install

Installs the image the last update received. User data:

```text
 0 1 2 3 4 5 6 7
+---------------+
|     Slot      |
+---------------+
```

| Field | Bits | Value |
| ----- | ---- | ----- |
| Slot | 8 | The Slot of the Update report with State Received: `0` for A, `1` for B |

Data length is 0.

- The STM32 answers `3` for a Slot other than `0` or `1`, and `4` unless the
  last Update report for that Slot was Received.
- After acknowledging it with Result `0`, the STM32 marks the slot pending in
  the update metadata and restarts. Boot stage 2 then checks the signature
  and version and installs the image; see
  [system_boot.md](system_boot.md#updates-and-recovery).

### 0x026 Slots

Asks what images the board holds. Read-only: it changes nothing. User
data:

```text
 0 1 2 3 4 5 6 7
+---------------+
|   Reserved    |
+---------------+
```

| Field | Bits | Value |
| ----- | ---- | ----- |
| Reserved | 8 | MUST be 0 |

Data length is 0. The STM32 acknowledges it, then sends a Slots report. It
answers `4`, Refused, before its confirm step has run, about 5 s after
start-up, and while a TFTP transfer could be writing a slot: from Ready
until the transfer ends.

### 0x027 Slots report

The images in internal flash and in the two QSPI slots, as their headers
say, and the update metadata: the same as the top of `slots.sh show`,
without the J-Link. The signatures aren't checked; boot stage 2 checks an
image before it installs or runs it. User data, after the secondary
header:

```text
 0                   1                   2                   3
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
+---------------------------------------------------------------+
|                        Version counter                        |
+---------------+---------------+---------------+---------------+
|    Running    |     Good      |    Pending    |     Trial     |
+---------------+---------------+---------------+---------------+
|           Image: internal flash, 30 bytes, see below ...      |
+---------------------------------------------------------------+
|           Image: QSPI slot A, 30 bytes ...                    |
+---------------------------------------------------------------+
|           Image: QSPI slot B, 30 bytes ...                    |
+---------------------------------------------------------------+
```

| Field | Bits | Value |
| ----- | ---- | ----- |
| Version counter | 32 | The lowest version boot stage 2 accepts, as MAJOR << 24, MINOR << 16, PATCH |
| Running | 8 | The slot the running image came from: `0` A, `1` B, or `0xFF` for neither, as after `make flash` |
| Good | 8 | The good slot in the update metadata, coded the same way |
| Pending | 8 | The pending slot, coded the same way |
| Trial | 8 | The slot on trial, coded the same way |

Each image is:

```text
 0                   1                   2                   3
 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1 2 3 4 5 6 7 8 9 0 1
+---------------+---------------+-------------------------------+
|     Kind      |     Flags     |       Version (high 16)       |
+---------------+---------------+-------------------------------+
|       Version (low 16)        |    Program size (high 16)     |
+-------------------------------+-------------------------------+
|    Program size (low 16)      |    Commit, bytes 0 and 1      |
+-------------------------------+-------------------------------+
|                   Commit, bytes 2 to 19 ...                   |
+---------------------------------------------------------------+
```

| Field | Bits | Value |
| ----- | ---- | ----- |
| Kind | 8 | `0` no image: erased, or not a signed image's header. `1` an image with header format 1, which has no build ID. `2` an image with a build ID |
| Flags | 8 | Bit 7 (`0x01`): built from a tree with changes Git didn't have, "dirty". Other bits 0 |
| Version | 32 | The version in the header, coded as Version counter |
| Program size | 32 | The program's size in the header, without the header and signature |
| Commit | 160 | The Git commit it was built from, with Kind `2` |

Data length is 101. With Kind `0` every other field of the image is 0, and
with Kind `1` Flags and Commit are 0.

## Receiving a packet

A receiver MUST check, in this order, and discard the packet without an
acknowledgement at the first check that fails:

1. The datagram came from the expected address (STM32 only).
2. The datagram is at least 7 bytes: a primary header and one data byte.
3. Ver is `000` and SF is `11`.
4. The datagram's length equals 6 + Data length + 1.
5. T is the type expected in this direction: TC at the STM32, TM at the
   ground station. S matches T as defined above.

After that, Hello (`0x030`) and Finish (`0x032`) go to the handshake, which
makes its own checks and never acknowledges them; see
[link_security.md](link_security.md#what-each-side-does). The STM32
acknowledges every other TC except a valid Keep-alive, with a Result of `1`,
`2` or `3` if a later check fails:

6. The APID is known for this direction.
7. Data length matches the APID.
8. Reserved bits are 0 and values are in range.

The ground station applies checks 6 to 8 as well, and discards TM that fails
them. It SHOULD log and count the TM it discards, and MUST NOT acknowledge
TM.

## Test vectors

Bytes in hex, first byte first. Encoders MUST produce exactly these bytes,
and decoders MUST decode them to these values.

The same vectors are in
[tests/vectors/link_protocol.json](../tests/vectors/link_protocol.json), which
the C and Python unit tests both read. This section is the authority: if the
two ever differ, fix the JSON file.

**Status:** APID `0x010`, sequence count 5, uptime 123456 ms, input 1 on,
output 2 on, 3 commands accepted, 1 rejected, 4 bad tags, 2 replays, 1 failed
handshake.

```text
08 10 c0 05 00 0f 00 01 e2 40 01 02 00 03 00 01 00 04 00 02 00 01
```

**Set outputs:** APID `0x020`, sequence count 7, Mask `0x03`, Value `0x01`
(output 1 on, output 2 off).

```text
10 20 c0 07 00 01 03 01
```

**Command acknowledgement:** APID `0x021`, sequence count 2, uptime 123556
ms, for the Set outputs above, Result 0.

```text
08 21 c0 02 00 08 00 01 e2 a4 00 20 00 07 00
```

**Keep-alive:** APID `0x022`, sequence count 4.

```text
10 22 c0 04 00 00 00
```

**Update:** APID `0x023`, sequence count 9, Length 137,096.

```text
10 23 c0 09 00 03 00 02 17 88
```

**Update report:** APID `0x024`, sequence count 1, uptime 200000 ms, State
Received, Slot B, 3 bytes received, and the SHA-512 of the three bytes
`abc`, the example in FIPS 180-2.

```text
08 24 c0 01 00 49 00 03 0d 40 01 01 00 00 00 03
dd af 35 a1 93 61 7a ba cc 41 73 49 ae 20 41 31
12 e6 fa 4e 89 a9 7e a2 0a 9e ee e6 4b 55 d3 9a
21 92 99 2a 27 4f c1 a8 36 ba 3c 23 a3 fe eb bd
45 4d 44 23 64 3c e8 0e 2a 9a c9 4f a5 4c a4 9f
```

**Install:** APID `0x025`, sequence count 10, Slot B.

```text
10 25 c0 0a 00 00 01
```

**Slots:** APID `0x026`, sequence count 17.

```text
10 26 c0 11 00 00 00
```

**Slots report:** APID `0x027`, sequence count 3, uptime 300000 ms, version
counter 0.0.1, running from slot A, good A, nothing pending or on trial.
Internal flash and slot A hold the same image: Kind `2`, version 0.0.1,
136,520 bytes of program, commit `7b17917a0c3e5d2f4b6a8c9d0e1f2a3b4c5d6e7f`,
not dirty. Slot B holds an image with header format 1: version 0.0.4,
133,660 bytes.

```text
08 27 c0 03 00 65 00 04 93 e0 00 00 00 01 00 00
ff ff 02 00 00 00 00 01 00 02 15 48 7b 17 91 7a
0c 3e 5d 2f 4b 6a 8c 9d 0e 1f 2a 3b 4c 5d 6e 7f
02 00 00 00 00 01 00 02 15 48 7b 17 91 7a 0c 3e
5d 2f 4b 6a 8c 9d 0e 1f 2a 3b 4c 5d 6e 7f 01 00
00 00 00 04 00 02 0a 1c 00 00 00 00 00 00 00 00
00 00 00 00 00 00 00 00 00 00 00 00
```

**Packets that MUST be discarded**, each failing the check given:

| Bytes | Fails |
| ----- | ----- |
| `10 20 c0 07 00 01` | 2: too short |
| `30 20 c0 07 00 01 03 01` | 3: Ver is `001` |
| `10 20 00 07 00 01 03 01` | 3: SF is `00` |
| `10 20 c0 07 00 02 03 01` | 4: length doesn't match Data length |
| `10 20 c0 07 00 01 03 01 00` | 4: one byte more than Data length says |
| `08 10 c0 05 00 0f 00 01 e2 40 01 02 00 03 00 01 00 04 00 02 00 01` at the STM32 | 5: TM sent to the STM32 |

**TCs the STM32 MUST reject with an acknowledgement:**

| Bytes | Result |
| ----- | ------ |
| `10 40 c0 08 00 01 03 01` | 1: unknown APID `0x040` |
| `10 20 c0 09 00 02 03 01 00` | 2: Data length 2 for Set outputs |
| `10 20 c0 0a 00 01 40 40` | 3: reserved bit set in Mask and Value |
| `10 22 c0 05 00 00 01` | 3: Keep-alive's reserved byte isn't 0 |
| `10 22 c0 06 00 01 00 00` | 2: Data length 1 for Keep-alive |
| `10 23 c0 0b 00 03 00 00 00 00` | 3: Update with Length 0 |
| `10 23 c0 0c 00 03 00 10 00 01` | 3: Update with Length 1,048,577, one byte more than a slot |
| `10 23 c0 0d 00 02 00 02 17` | 2: Data length 2 for Update |
| `10 25 c0 0e 00 00 02` | 3: Install with Slot 2 |
| `10 25 c0 10 00 01 01 00` | 2: Data length 1 for Install |
| `10 26 c0 12 00 00 01` | 3: Slots' reserved byte isn't 0 |
| `10 26 c0 13 00 01 00 00` | 2: Data length 1 for Slots |

An Update with Length 1,048,576 exactly, `10 23 c0 0f 00 03 00 10 00 00`, is
valid.

Until Dec 7 the unknown APID example was `0x030`, which is now Hello.

**Packets the ground station MUST discard:**

| Bytes | Fails |
| ----- | ----- |
| `10 20 c0 07 00 01 03 01` | 5: TC sent to the ground station |
| `08 10 c0 05 00 0f 00 01 e2 40 01 02 00 03 00 01 00 04 00 02` | 4: two bytes short of Data length |
| `08 11 c0 05 00 0f 00 01 e2 40 01 02 00 03 00 01 00 04 00 02 00 01` | 6: unknown APID `0x011` |
| `08 10 c0 05 00 09 00 01 e2 40 01 02 00 03 00 01` | 7: Data length 9 for Status, as before Dec 10 |
| `08 10 c0 05 00 0f 00 01 e2 40 41 02 00 03 00 01 00 04 00 02 00 01` | 8: reserved bit `0x40` set in Inputs |
| The Update report above without its last byte | 4: one byte short of Data length |
| The Update report above with State `07` | 8: unknown State |
| The Update report above with Slot `02` | 8: Slot isn't A or B |
| The Update report above with State `00`, Ready | 8: SHA-512 isn't all zeros |
| The Slots report above with Running `02` | 8: Running isn't A, B or none |
| The Slots report above with slot B's Kind `03` | 8: unknown Kind |
| The Slots report above with slot B's Flags `01` | 8: Kind `1` with the dirty flag |
| The Slots report above with slot B's Kind `00` | 8: Kind `0` with a version |

The full bytes of the last eight are in
[tests/vectors/link_protocol.json](../tests/vectors/link_protocol.json).

## Security (Slice 3)

Not part of this version; recorded here so the format leaves room for it. The
design, agreed Dec 4, is in [link_security.md](link_security.md): the
handshake, the secured packet layout, and why the handshake follows SIGMA.

- The plan is to follow CCSDS SDLS (Space Data Link Security, CCSDS 355.0-B)
  in spirit: the primary header stays readable and is authenticated as
  associated data, and a security header and trailer wrap the packet data
  field.
- The security header carries a 64-bit sequence number that never repeats.
  The ChaCha20-Poly1305 nonce comes from it, and the receiver uses it to
  reject replays. The 14-bit sequence count can't do this; see [Sequence
  counts](#sequence-counts).
- The 16-byte Poly1305 tag goes in the trailer, so the largest packet,
  Status, is 46 bytes secured, still far below fragmentation.

## Open questions

- Whether Wireshark's CCSDS dissector can decode these packets with "Decode
  As" on UDP port 5005. Not tried yet.
- Whether the Status period of 500 ms stays fixed or becomes a TC.

## References

- CCSDS 133.0-B-2, Space Packet Protocol (Blue Book).
- CCSDS 355.0-B, Space Data Link Security Protocol (Blue Book).
- RFC 2119 and RFC 8174 (BCP 14), requirement key words.
- RFC 791, for the style of the bit diagrams.
