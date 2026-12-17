# Memory

Where code, images and cryptographic material live in this system.

This is the proposed layout, and nothing is built yet. Addresses and sizes may
change. The sector map and RAM addresses match the reference manual (RM0385 Rev
9), which puts the 1 KB OTP area at `0x1FF0F000`. The internal flash layout
and the signed image format were proposed for Slice 4 on Dec 11, with both
bootloader stages.

## Overview

| Memory             | Size   | On which bus    | Contents                                          |
| ------------------ | ------ | --------------- | ------------------------------------------------- |
| Internal flash     | 1 MB   | Inside the STM32 | Boot stage 1, boot stage 2, provisioning data, running application |
| QSPI flash         | 16 MB  | QSPI            | Update images in slots A and B, update metadata   |
| ATECC608           | 16 slots | I2C           | Device private key, optional counter              |
| OTP                | 1 KB   | Inside the STM32 | Unused; the version counter in a production build |
| SRAM               | 320 KB | Inside the STM32 | Stacks, heap, network buffers, session keys       |
| Backup SRAM        | 4 KB   | Inside the STM32 | Fault log                                         |
| Pi 5 microSD       | Varies | Inside the Pi   | Daemon, ground station private key, device public key |

## Internal flash

The sectors are uneven, and erasing clears a whole sector, so the layout follows
sector boundaries.

| Sector | Address      | Size   | Contents                                               |
| ------ | ------------ | ------ | ------------------------------------------------------ |
| 0-1    | `0x08000000` | 64 KB  | Boot stage 1 and the boot public key (write-protected)      |
| 2      | `0x08010000` | 32 KB  | Reserved for provisioning data; not built              |
| 3      | `0x08018000` | 32 KB  | The version counter (erasable: a demo, not production) |
| 4      | `0x08020000` | 128 KB | The signed boot stage 2 image                               |
| 5-7    | `0x08040000` | 768 KB | The signed application image                           |

- **Boot stage 1** is the code at the reset address, so it goes in sector 0. Two
  sectors leave room: it needs Monocypher's signature check and SHA-512, a
  few GPIO pins and its own startup, and Monocypher as a whole is about 47 KB
  in the application build. It's changed only with the J-Link.
- **Sector 2** was planned for provisioning data such as the ground station
  public key. That key is built into the application for now, which the
  boot signature covers, so nothing needs this sector yet.
- **Sector 3** holds the version counter since Dec 13: a list of 32-bit
  records, each a version written by boot stage 2. It's erasable on purpose, so
  testing burns no OTP; that is a weakness a production build must not
  have. See [Version
  counter](system_threat_model.md#10-version-counter).
- **Boot stage 2** has sector 4 to itself, so replacing it erases only that
  sector. It needs the same signature check, and from Slice 6 the QSPI
  driver and the copy into internal flash, so 128 KB leaves room.
- **The application** has sectors 5 to 7, the largest, so erasing it never
  touches either stage. Its image is limited to the 768 KB it runs from.
- **Write protection** later covers sectors 0 and 1, so code can't rewrite boot
  stage 1 or its key. Boot stage 2 isn't write-protected, so it can be replaced;
  boot stage 1's signature check is what protects it.

### The signed images

Boot stage 2 and the application use the same image format, signed with the same
boot key. Boot stage 1 checks the boot stage 2 image, and boot stage 2 checks
the application image, with the same code. An image is a 512-byte header, then
the program as linked, then a 64-byte Ed25519 signature over everything before
it. For the application:

```text
0x08040000  +---------------------------+
            | Header, 512 bytes         |  ---+
0x08040200  +---------------------------+     |
            | Application: vector table |     | signed
            | first, then code and data |     |
            +---------------------------+  ---+
            | Signature, 64 bytes       |
            +---------------------------+
```

The boot stage 2 image has the same shape at `0x08020000`, with boot stage 2
linked at `0x08020200`.

- **The signature covers one continuous block,** the header and the
  program, so it's checked with a single call to Monocypher's
  `crypto_ed25519_check()`, and the signing script uses `cryptography`'s
  standard Ed25519. The header's fields are signed too, so its version can't
  be changed.
- **The program is linked 512 bytes after the image start.** Its vector
  table comes first, and `VTOR` needs it aligned to the table's size rounded
  up to a power of two: 114 entries of 4 bytes, so 512. That's why the header
  is 512 bytes, most of it reserved.
- **The header records the build,** from format 2 on: the commit the image
  was built from and whether the tree was dirty. See [Image
  versions](build_system.md#image-versions).
- **The signature goes after the program,** where the header's Image size
  says. The largest application is 786,432 - 512 - 64 = 785,856 bytes, and
  the largest boot stage 2 is 131,072 - 512 - 64 = 130,496 bytes.

All fields are little-endian, like the CPU:

| Offset | Size | Field | Value |
| ------ | ---- | ----- | ----- |
| 0 | 4 | Magic | `KPLR`, bytes `4b 50 4c 52` |
| 4 | 2 | Header version | `2`; `1` is still accepted |
| 6 | 2 | Header size | `512` |
| 8 | 4 | Image size | Bytes of program after the header, not counting the signature |
| 12 | 4 | Version | The image's version: the latest `vX.Y.Z` tag as `X << 24 \| Y << 16 \| Z` |
| 16 | 4 | Load address | Where the program is linked: `0x08020200` for boot stage 2, `0x08040200` for the application |
| 20 | 4 | Build flags | Bit 0: built from a dirty tree. Other bits zero. Format 1: zero |
| 24 | 20 | Commit | The commit hash the image was built from; zeros outside Git. Format 1: zeros |
| 44 | 468 | Reserved | All zeros |

Format 1, used until Dec 14, is the same without the build ID: bytes 20 to
43 are reserved zeros. Boot stage 2 accepts both, so images signed before
format 2 still install.

The header is read before the signature has been checked, so every field is
untrusted until then. Boot stage 1 checking boot stage 2, and boot stage 2
checking the application, both check in this order:

1. Magic, header version (1 or 2) and header size.
2. Image size: the program and the signature must fit in the image's
   sectors, sector 4 or sectors 5 to 7.
3. Load address: the only one allowed for that image.
4. The signature, over the 512 + Image size bytes.
5. That the vector table's stack pointer is in RAM and its reset handler is
   inside the program, before jumping.
6. The version: at least the version counter, for the application only. Boot
   stage 1 doesn't check boot stage 2's version, because only the J-Link
   installs boot stage 2 for now. A refused image gives `BOOT_IMAGE_TOO_OLD`.

**Development builds** need both stages on the board, because the
application no longer starts from the reset address. `make` signs boot stage 2
and every application build with a test boot key from the git-ignored
`keys/`, like the link's test keys; see
[Signing](build_system.md#signing). The stages are loaded once, and a
J-Link load of the application only erases sectors 5 to 7, so they stay.

## QSPI flash: images A and B

QSPI is memory-mapped at `0x90000000` for reading.

| Address      | Size     | Contents                                            |
| ------------ | -------- | --------------------------------------------------- |
| `0x90000000` | 1 MB     | Slot A: signed application image                    |
| `0x90100000` | 1 MB     | Slot B: signed application image                    |
| `0x90200000` | 64 KB    | Update metadata, copy 1                             |
| `0x90210000` | 64 KB    | Update metadata, copy 2                             |
| `0x90220000` | About 13.9 MB | Unused                                         |

- **Slots:** one holds the last good image and the other receives the next
  update. [system_boot.md](system_boot.md) describes how they're used.
- **Metadata:** records which slot is active and whether an update is pending.
  Two copies mean a power cut during a write can't lose both. See [The update
  metadata](#the-update-metadata).
- **Addresses** are set in `mk/layout.mk`, as `QSPI_SLOT_A`, `QSPI_SLOT_B`,
  `QSPI_META_1` and `QSPI_META_2`, offsets from the start of the flash.
- **Trust:** QSPI isn't protected, so anyone with the board could rewrite it.
  Images aren't trusted until their signature passes, and a bad metadata value
  can only cause a failed check or a recovery, never unsigned code running.
  Secrets never go here.

**Flash chip:** this board (`MB1191-B-04`) should have the Micron N25Q128A,
which is now obsolete, and later boards use different chips. The notes below are
for the N25Q128A. See [Flash chip](peripheral_QSPI.md#flash-chip).

- **Alignment:** the flash has 65,536 pages of 256 bytes and 256 sectors of 64
  KB, each divided into 4 KB subsectors. All the addresses above start on a 64
  KB sector boundary, so erasing one area can't touch its neighbour.
- **Time to update a slot:** a 1 MB slot is 16 sectors and 4,096 pages. Erasing
  takes about 11 seconds, or 48 at most. Programming takes about 2 seconds, or
  20 at most. Erase before the TFTP transfer starts, as
  [peripheral_ETH.md](peripheral_ETH.md#loading-firmware-images-with-tftp) says,
  and keep the watchdog from firing during these waits. Boot stage 2 runs
  without it. The application's watchdog resets the board if `defaultTask`
  goes 5 s without checking in, so an erase there must check in between
  sectors; see
  [core_independent_watchdog.md](core_independent_watchdog.md).
- **Wear:** each sector is rated for at least 100,000 erase cycles, so the
  metadata copies won't wear out in this demo.

### The update metadata

Each copy is a 20-byte record at the start of its 64 KB sector, written by
`boot/src/boot_meta_flash.c` (since Dec 14, 2026). All fields are
little-endian:

| Offset | Size | Field | Value |
| ------ | ---- | ----- | ----- |
| 0 | 4 | Magic | `KPMD` |
| 4 | 2 | Format | `1` |
| 6 | 2 | Size | `20` |
| 8 | 4 | Sequence | One higher than the newest valid copy at the time of writing |
| 12 | 1 | Good slot | The last image the application confirmed |
| 13 | 1 | Pending slot | An image written and waiting for boot stage 2 to install it |
| 14 | 1 | Trial slot | An image installed and waiting for the application to confirm it |
| 15 | 1 | Reserved | `0` |
| 16 | 4 | CRC-32 | Of bytes 0 to 15, as in zlib |

A slot field is `0` for slot A, `1` for slot B, or `0xFF` for none, which
is what erased flash reads as.

- **Reading:** both copies are read, and the valid one with the higher
  sequence number wins. A copy is valid only if its magic, format, size,
  reserved byte, CRC and slot fields are all right.
- **Writing:** the copy that isn't the newest valid one is erased, then
  written with the next sequence number and read back. A power cut during
  the write leaves the other copy, the previous record, as the newest.
  Since Dec 17, 2026 only the record's 4 KB subsector is erased, at most
  0.8 s instead of 3 s for the whole sector, so `linkTask` can write the
  record for a TFTP update within its watchdog deadline. The rest of each
  64 KB sector stays unused.
- **No valid copy,** as on a fresh board, means no slot is in use, and
  boot stage 2 boots the image already in internal flash.
- **Trust:** the metadata only says where to look. Whatever it says, boot stage
  2 checks the image's signature and version before running it.
- **Used by:** boot stage 2, which installs the pending slot and puts it on
  trial, and rolls back or restores from the good slot. The application
  confirms a trial, which makes it the good slot. Both since Dec 14, 2026;
  see [Updates and recovery](system_boot.md#updates-and-recovery).
- **Tools:** `tools/boot/meta.py` writes and decodes records on the PC, and
  `tools/debug/slots.sh` loads them, and the slot images, through the
  J-Link. See [tools/debug/README.md](../tools/debug/README.md#slotssh).

## Where cryptographic material lives

| Item                               | Location                         | Protection                                 |
| ---------------------------------- | -------------------------------- | ------------------------------------------ |
| Boot private key (Ed25519)         | Developer's laptop, never on the board | Kept off the system                  |
| Boot public key (Ed25519)          | Boot stages 1 and 2 in internal flash | Not secret; must not be replaceable  |
| Device private key (P-256)         | ATECC608 slot                    | Generated on the chip, can't be read out   |
| Device public key (P-256)          | Pi 5 microSD                     | Not secret; must not be replaceable        |
| Ground station private key (Ed25519) | Pi 5 microSD                   | File permissions only                      |
| Ground station public key (Ed25519) | Internal flash, sector 2        | Not secret; must not be replaceable        |
| Temporary X25519 keys, session keys | STM32 and Pi RAM                | Never stored; wiped after use              |
| Version counter                    | Internal flash, sector 3 (demo); OTP in production | Can only increase; the demo's can be erased |
| Software test key                  | Development builds only          | Must stay out of the release build         |

## Devices on the I2C bus

**STM32 bus:** the ATECC608 is the only storage device planned, at 7-bit address
`0x60`. There's no separate EEPROM in the design, because nothing needs one.

The ATECC608 has its own internal EEPROM, split into these zones:

| Zone          | Size                   | Planned use                                        |
| ------------- | ---------------------- | -------------------------------------------------- |
| Data          | 1208 bytes, 16 slots   | Device private key in one slot; the rest unused for now |
| Configuration | Access rules per slot  | Locked once set, which is permanent                |
| OTP           | 64 bytes               | Unused                                             |
| Counters      | 2 monotonic counters   | Unused; the version counter is in flash sector 3   |

The exact slot assignment will be decided during provisioning. The ATECC608's
I2C wires aren't protected, so someone with the board could watch or fake that
traffic. The private key itself never crosses the bus.

**Pi bus:** the only device is the IMU, used if the optional kernel driver gets
built. It stores no project data.

## RAM

| Memory      | Address      | Size   | Contents                                          |
| ----------- | ------------ | ------ | ------------------------------------------------- |
| DTCM        | `0x20000000` | 64 KB  | Stacks and session keys                           |
| SRAM1       | `0x20010000` | 240 KB | FreeRTOS heap, lwIP, general data                 |
| SRAM2       | `0x2004C000` | 16 KB  | Ethernet DMA descriptors and buffers              |
| Backup SRAM | `0x40024000` | 4 KB   | Fault log, kept across resets                     |

Backup SRAM avoids wearing out flash with fault logs. Its contents aren't secret
and shouldn't be trusted without checking them, and secrets never go there.
Since Dec 14 it holds the fault log at its start, a record ending in a
CRC-32: 36 bytes, and 40 since Dec 16, when the watchdog added a word for the
threads it found late. The reset reason is read from `RCC_CSR` at start-up
and kept in normal RAM. See [Fault log and reset
reason](core_cortexM7.md#fault-log-and-reset-reason).

This table is the target, and three things don't match it yet:

- **One RAM region:** the linker script treats all 320 KB as one region,
  starting in DTCM, so the current build fills DTCM first and runs about 5 KB
  into SRAM1, ending at `0x200115D0`. Splitting it needs linker script changes.
- **Thread stacks:** they come from the FreeRTOS heap, so they live wherever the
  heap goes. They can't be in DTCM while the heap is in SRAM1, unless the heap
  moves or `linkTask` gets a static stack. See
  [middleware_RTOS.md](middleware_RTOS.md#memory).
- **SRAM2:** 16 KB can't hold the 12 generated RX buffers, and the main stack
  starts at the top of it. See [Memory
  placement](peripheral_ETH.md#memory-placement).

## Not used

The board's external SDRAM isn't part of the design.
