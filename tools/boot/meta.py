"""Writes and reads the update metadata record in QSPI flash, for loading
and checking it through the J-Link. tools/debug/slots.sh runs it.

    python meta.py write --good A --pending B --trial none out.bin
    python meta.py show copy1.bin copy2.bin
    python meta.py show --at 0x200000 0x210000 copy1.bin copy2.bin

write makes a file to load at QSPI_META_1: the record, then 0xFF up to and
through the first record's worth of QSPI_META_2, so the J-Link leaves copy
2 erased and boot stage 2 reads the new copy 1 whatever copy 2 held before.

show decodes the two copies, each a BOOT_META_SIZE dump read from
QSPI_META_1 and QSPI_META_2, and says which one boot stage 2 would use.
Each copy is shown by its QSPI offset; --at gives the offsets, which
default to mk/layout.mk's at the time of writing.

The record is the one in boot/inc/boot_meta.h, which has the field table;
documentation/system_memory.md#the-update-metadata describes how boot stage 2
uses it. Only the standard library is needed.
"""
from __future__ import annotations

import argparse
import struct
import sys
import zlib
from pathlib import Path

MAGIC = 0x444D504B  # "KPMD" read as a little-endian word
FORMAT = 1
SIZE = 20
COPY_DISTANCE = 0x10000  # QSPI_META_2 - QSPI_META_1, as mk/layout.mk
META_OFFSETS = (0x200000, 0x210000)  # QSPI_META_1 and _2, as mk/layout.mk

SLOTS = {"a": 0, "b": 1, "none": 0xFF}
SLOT_NAMES = {value: name.upper() if name != "none" else "none"
              for name, value in SLOTS.items()}


def encode(sequence: int, good: int, pending: int, trial: int) -> bytes:
    body = struct.pack("<IHHIBBBB", MAGIC, FORMAT, SIZE, sequence,
                       good, pending, trial, 0)
    return body + struct.pack("<I", zlib.crc32(body))


def decode(raw: bytes) -> dict | None:
    """The record's fields, or None if boot stage 2 would reject it."""
    if len(raw) != SIZE:
        return None
    magic, fmt, size, sequence, good, pending, trial, reserved, crc = (
        struct.unpack("<IHHIBBBBI", raw))
    if (magic != MAGIC or fmt != FORMAT or size != SIZE or reserved != 0
            or crc != zlib.crc32(raw[:16])):
        return None
    if any(slot not in SLOT_NAMES for slot in (good, pending, trial)):
        return None
    return {"sequence": sequence, "good": good, "pending": pending,
            "trial": trial}


def newest(copies: list[dict | None]) -> int:
    """0 or 1, as boot_meta_newest(): the valid copy with the higher
    sequence, copy 0 on a tie; -1 if neither is valid"""
    if copies[0] and copies[1]:
        return 1 if copies[1]["sequence"] > copies[0]["sequence"] else 0
    if copies[0]:
        return 0
    if copies[1]:
        return 1
    return -1


def load_image(record: bytes) -> bytes:
    """What to load at QSPI_META_1: the record, and copy 2 left erased"""
    return record.ljust(COPY_DISTANCE + SIZE, b"\xff")


def describe(record: dict) -> str:
    return (f"sequence {record['sequence']}, "
            f"good {SLOT_NAMES[record['good']]}, "
            f"pending {SLOT_NAMES[record['pending']]}, "
            f"trial {SLOT_NAMES[record['trial']]}")


TABLE_FORMAT = "{:<11}{:<10}{:<6}{:<9}{}"


def offset_name(offset: int) -> str:
    return f"0x{offset:06X}"


def table(copies: list[dict | None],
          offsets: tuple[int, int] = META_OFFSETS) -> list[str]:
    """The two copies as a titled table, one row each, by QSPI offset"""
    lines = ["Update metadata in QSPI flash",
             TABLE_FORMAT.format("Record at", "Sequence", "Good", "Pending",
                                 "Trial"),
             TABLE_FORMAT.format("---------", "--------", "----", "-------",
                                 "-----")]
    for offset, record in zip(offsets, copies):
        if record is None:
            lines.append(f"{offset_name(offset):<11}not valid")
        else:
            lines.append(TABLE_FORMAT.format(
                offset_name(offset), record["sequence"],
                SLOT_NAMES[record["good"]],
                SLOT_NAMES[record["pending"]], SLOT_NAMES[record["trial"]]))
    return lines


def slot(text: str) -> int:
    try:
        return SLOTS[text.lower()]
    except KeyError:
        raise argparse.ArgumentTypeError("a slot is A, B or none")


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.split("\n")[0])
    commands = parser.add_subparsers(dest="command", required=True)

    write = commands.add_parser("write", help="make a file to load at "
                                "QSPI_META_1")
    write.add_argument("--sequence", type=int, default=1)
    write.add_argument("--good", type=slot, default=SLOTS["none"])
    write.add_argument("--pending", type=slot, default=SLOTS["none"])
    write.add_argument("--trial", type=slot, default=SLOTS["none"])
    write.add_argument("output", type=Path)

    show = commands.add_parser("show", help="decode the two copies")
    show.add_argument("--at", nargs=2, type=lambda text: int(text, 0),
                      default=META_OFFSETS, metavar="OFFSET",
                      help="the QSPI offsets the copies were read from")
    show.add_argument("copy1", type=Path)
    show.add_argument("copy2", type=Path)

    args = parser.parse_args(argv)

    if args.command == "write":
        if not 0 <= args.sequence <= 0xFFFFFFFF:
            parser.error("the sequence is a 32-bit number")
        record = encode(args.sequence, args.good, args.pending, args.trial)
        args.output.write_bytes(load_image(record))
        print(f"Wrote {args.output}: {describe(decode(record))}")
        return 0

    copies = [decode(path.read_bytes()) for path in (args.copy1, args.copy2)]
    for line in table(copies, tuple(args.at)):
        print(line)
    chosen = newest(copies)
    if chosen < 0:
        print("Boot stage 2 uses: neither, so no slot is in use")
    else:
        print("Boot stage 2 uses: the record at "
              f"{offset_name(args.at[chosen])}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
