"""Writes and reads the update metadata record in QSPI flash, for loading
and checking it through the J-Link. tools/debug/slots.sh runs it.

    python meta.py write --good A --pending B --trial none out.bin
    python meta.py write --clear out.bin
    python meta.py sig-offset internal_head.bin
    python meta.py state --meta ... --internal ... --slot-a ... --slot-b ...

write makes a file to load at QSPI_META_1: the record, then 0xFF up to and
through the first record's worth of QSPI_META_2, so the J-Link leaves copy
2 erased and boot stage 2 reads the new copy 1 whatever copy 2 held before.
It needs all three of --good, --pending and --trial, each A, B or none, so
nothing is written that wasn't named. --clear, on its own, writes all three
as none, so no slot is in use.

sig-offset prints where an image's signature starts, from the
HEADER_READ_SIZE dump of its header, in hex for J-Link savebin.

state is what tools/debug/slots.sh show prints: the board state in words,
the images in internal flash and in the two slots, and the raw metadata
records, all by CPU address. See tools/debug/slots_show.md. With --images,
dumps of the whole images, it also checks each signature against the public
keys in keys/ and names the ones it's valid with. That needs the
cryptography package, so run it through uv then; everything else needs
only the standard library. Boot stage 2 still checks each image itself,
version included, before it installs or runs it. The header is the one
tools/boot/sign_image.py writes; see
documentation/system_memory.md#the-signed-images.

The record is the one in boot/inc/boot_meta.h, which has the field table;
documentation/system_memory.md#the-update-metadata describes how boot stage 2
uses it.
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

# The signed image header's first fields, as tools/boot/sign_image.py
HEADER_MAGIC = b"KPLR"
HEADER_SIZE = 512
SIGNATURE_SIZE = 64
HEADER_FIELDS = "<4sHHIII"  # magic, format, header size, program size,
                            # version, load address
HEADER_FIELDS_SIZE = struct.calcsize(HEADER_FIELDS)
# Format 2 adds the build ID after them: a flags word, bit 0 dirty, and
# the 20-byte commit hash. Format 1 has zeros there and is still accepted.
HEADER_FORMATS = (1, 2)
BUILD_FIELDS = "<I20s"
FLAG_DIRTY = 0x1
HEADER_READ_SIZE = HEADER_FIELDS_SIZE + struct.calcsize(BUILD_FIELDS)
SLOT_OFFSETS = (0x000000, 0x100000)  # QSPI_SLOT_A and _B, as mk/layout.mk

# CPU addresses, for state: QSPI is mapped at 0x90000000
QSPI_BASE = 0x90000000
META_ADDRESSES = tuple(QSPI_BASE + offset for offset in META_OFFSETS)
SLOT_ADDRESSES = tuple(QSPI_BASE + offset for offset in SLOT_OFFSETS)
INTERNAL_ADDRESS = 0x08040000  # APP_IMAGE, as mk/layout.mk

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


TABLE_FORMAT = "{:<12}{:<10}{:<6}{:<9}{:<7}{}"


def address_name(address: int) -> str:
    return f"0x{address:08X}"


def table(copies: list[dict | None],
          addresses: tuple[int, int] = META_ADDRESSES) -> list[str]:
    """The two copies as a table, one row each, by CPU address. The copy
    boot stage 2 uses is marked current, and the other valid one
    previous."""
    chosen = newest(copies)
    lines = [TABLE_FORMAT.format("Record at", "Sequence", "Good", "Pending",
                                 "Trial", "").rstrip(),
             TABLE_FORMAT.format("---------", "--------", "----", "-------",
                                 "-----", "").rstrip()]
    for index, (address, record) in enumerate(zip(addresses, copies)):
        if record is None:
            lines.append(f"{address_name(address):<12}not valid")
        else:
            mark = "<- current" if index == chosen else "(previous)"
            lines.append(TABLE_FORMAT.format(
                address_name(address), record["sequence"],
                SLOT_NAMES[record["good"]],
                SLOT_NAMES[record["pending"]], SLOT_NAMES[record["trial"]],
                mark))
    return lines


def decode_header(raw: bytes) -> dict | str:
    """An image's header fields, or the text "erased" or "no image". raw is
    the header's start: HEADER_FIELDS_SIZE bytes or more, HEADER_READ_SIZE
    for the build ID. "build" is None for format 1, which has none."""
    if len(raw) < HEADER_FIELDS_SIZE:
        return "no image"
    if raw == b"\xff" * len(raw):
        return "erased"
    magic, fmt, header_size, program_size, version, load_address = (
        struct.unpack_from(HEADER_FIELDS, raw))
    if (magic != HEADER_MAGIC or fmt not in HEADER_FORMATS
            or header_size != HEADER_SIZE):
        return "no image"
    build = None
    if fmt == 2 and len(raw) >= HEADER_READ_SIZE:
        flags, commit = struct.unpack_from(BUILD_FIELDS, raw,
                                           HEADER_FIELDS_SIZE)
        build = {"commit": commit.hex(), "dirty": bool(flags & FLAG_DIRTY)}
    return {"version": version,
            "image_size": HEADER_SIZE + program_size + SIGNATURE_SIZE,
            "load_address": load_address, "format": fmt, "build": build}


def version_text(version: int) -> str:
    """A packed version as MAJOR.MINOR.PATCH, as tools/boot/git_version.py
    packs it"""
    return f"{version >> 24}.{(version >> 16) & 0xFF}.{version & 0xFFFF}"


def build_text(header: dict) -> str:
    """The build ID as a short hash, with -dirty, or "none" for format 1"""
    build = header["build"]
    if build is None:
        return "none"
    return build["commit"][:7] + ("-dirty" if build["dirty"] else "")


def load_keys(directory: Path) -> dict[str, bytes]:
    """The raw 32-byte Ed25519 public keys in directory, by file name"""
    return {path.name: path.read_bytes()
            for path in sorted(directory.glob("*.pub"))
            if path.stat().st_size == 32}


def signed_by(image: bytes, keys: dict[str, bytes]) -> list[str]:
    """The names of the keys whose signature on image checks out. The
    signature covers the header and the program, as sign_image.py signs.
    Needs the cryptography package, so it's imported only here."""
    from cryptography.exceptions import InvalidSignature
    from cryptography.hazmat.primitives.asymmetric.ed25519 import (
        Ed25519PublicKey,
    )
    header = decode_header(image[:HEADER_READ_SIZE])
    if isinstance(header, str) or len(image) < header["image_size"]:
        return []
    signed = image[:header["image_size"] - SIGNATURE_SIZE]
    signature = image[len(signed):header["image_size"]]
    names = []
    for name, raw in keys.items():
        try:
            Ed25519PublicKey.from_public_bytes(raw).verify(signature, signed)
        except (InvalidSignature, ValueError):
            continue
        names.append(name)
    return names


def signature_text(names: list[str] | None) -> str:
    if names is None:
        return ""
    if not names:
        return "not valid with any key in keys/"
    return "valid: " + ", ".join(names)


# --- The board state summary, for slots.sh show ---------------------------

def signature_offset(header_raw: bytes) -> int | None:
    """Where an image's signature starts, from its header, or None"""
    header = decode_header(header_raw)
    if isinstance(header, str):
        return None
    return header["image_size"] - SIGNATURE_SIZE


def read_part(path: Path | None) -> bytes:
    return path.read_bytes() if path is not None and path.exists() else b""


def same_image(head_a: bytes, sig_a: bytes, head_b: bytes,
               sig_b: bytes) -> bool:
    """As boot_slot_same_image(): the identifying header bytes, magic to
    load address, and the signature both match"""
    return (len(head_a) >= HEADER_FIELDS_SIZE and
            len(sig_a) == SIGNATURE_SIZE and
            head_a[:HEADER_FIELDS_SIZE] == head_b[:HEADER_FIELDS_SIZE] and
            sig_a == sig_b)


def running_slot(internal: tuple[bytes, bytes],
                 slots: list[tuple[bytes, bytes]]) -> int:
    """As boot_slot_running(): the slot holding the image in internal
    flash, A first, or 0xFF"""
    for slot_number, (head, sig) in enumerate(slots):
        if same_image(internal[0], internal[1], head, sig):
            return slot_number
    return SLOTS["none"]


def first_step(record: dict | None) -> tuple[str, int]:
    """As boot_update_first(): "install", "rollback" or "none", and the
    slot to install from"""
    none = SLOTS["none"]
    if record is None:
        return "none", none
    if record["pending"] != none:
        return "install", record["pending"]
    if (record["trial"] != none and record["good"] != none
            and record["good"] != record["trial"]):
        return "rollback", record["good"]
    return "none", none


def counter_value(raw: bytes) -> int:
    """As boot_counter_value(): the highest version among the sector's
    records, each stored inverted, so erased flash reads as 0"""
    words = struct.unpack(f"<{len(raw) // 4}I", raw[:len(raw) // 4 * 4])
    return max((~word & 0xFFFFFFFF for word in words), default=0)


STATE_LABEL = "  {:<19}{}"


def board_state(record: dict | None, internal_header: bytes, running: int,
                slot_headers: list[bytes],
                counter: int | None = None) -> list[str]:
    """The plain-language summary: what runs, the slot fields, and what
    boot stage 2 does as soon as show lets the board run on"""
    none = SLOTS["none"]

    def slot_text(slot_number: int) -> str:
        header = decode_header(slot_headers[slot_number])
        name = SLOT_NAMES[slot_number]
        if isinstance(header, str):
            return f"{name} ({header})"
        return f"{name} (version {version_text(header['version'])})"

    internal = decode_header(internal_header)
    if isinstance(internal, str):
        running_text = "no valid image in internal flash"
    elif running == none:
        running_text = (f"version {version_text(internal['version'])}, "
                        "not from a slot "
                        "(flashed straight to internal flash)")
    else:
        running_text = (f"version {version_text(internal['version'])}, the "
                        f"image in slot {SLOT_NAMES[running]}")

    lines = ["Board state", STATE_LABEL.format("Running:", running_text)]
    if counter is not None:
        lines.append(STATE_LABEL.format(
            "Version counter:",
            f"{version_text(counter)}, the lowest version boot stage 2 "
            "accepts"))
    if record is None:
        lines.append(STATE_LABEL.format(
            "Metadata:", "no valid record, so no slot is in use"))
        good = pending = trial = none
    else:
        good, pending, trial = (record["good"], record["pending"],
                                record["trial"])
    lines.append(STATE_LABEL.format(
        "Good slot:",
        f"{slot_text(good)}, the fallback for a rollback or restore"
        if good != none else "none: nothing to roll back or restore to"))
    lines.append(STATE_LABEL.format(
        "Pending:",
        f"{slot_text(pending)}, to be installed" if pending != none
        else "nothing"))
    lines.append(STATE_LABEL.format(
        "On trial:",
        f"{slot_text(trial)}, waiting for the application to confirm it"
        if trial != none else "nothing"))

    step, slot_number = first_step(record)
    if step == "install":
        now = f"installs slot {slot_text(slot_number)} and puts it on trial"
    elif step == "rollback":
        now = (f"rolls back: installs slot {slot_text(slot_number)} over "
               f"the unconfirmed slot {SLOT_NAMES[trial]}")
    else:
        now = "checks and runs the image in internal flash as it is"
    lines.append(STATE_LABEL.format("Boot stage 2 now:", now))
    if step == "none":
        lines.append(STATE_LABEL.format(
            "If it's refused:",
            f"restores slot {slot_text(good)}" if good != none
            else "stops with the LEDs alternating: there is no good slot"))
    return lines


STATE_IMAGE_FORMAT = "  {:<16}{:<12}{:<10}{:<15}{:<13}{}"
STATE_IMAGE_FORMAT_VERIFIED = "  {:<16}{:<12}{:<10}{:<15}{:<13}{:<33}{}"


def slot_roles(slot_number: int, record: dict | None, running: int) -> str:
    roles = []
    if record is not None:
        if record["good"] == slot_number:
            roles.append("good")
        if record["pending"] == slot_number:
            roles.append("pending")
        if record["trial"] == slot_number:
            roles.append("on trial")
    if running == slot_number:
        roles.append("in internal flash")
    return ", ".join(roles)


def internal_role(internal_header: bytes, running: int) -> str:
    if isinstance(decode_header(internal_header), str):
        return ""
    if running == SLOTS["none"]:
        return "running, not from a slot"
    return "running, copy of QSPI Slot " + SLOT_NAMES[running]


def state_images(internal_header: bytes, slot_headers: list[bytes],
                 addresses: tuple[int, int, int], record: dict | None,
                 running: int,
                 signatures: list[list[str] | None] | None = None
                 ) -> list[str]:
    """The image in internal flash and the two slots, by CPU address, each
    with its role: running, or in the current metadata record"""
    verified = signatures is not None
    form = STATE_IMAGE_FORMAT_VERIFIED if verified else STATE_IMAGE_FORMAT
    columns = ["Image", "At", "Version", "Build", "Image size"]
    if verified:
        columns.append("Signature")
    columns.append("Role")
    lines = ["Images" + (" (signatures checked against keys/)"
                         if verified else ""),
             form.format(*columns).rstrip(),
             form.format(*("-" * len(c) for c in columns)).rstrip()]
    rows = [("Internal flash", internal_header,
             internal_role(internal_header, running))]
    rows += [(f"QSPI Slot {SLOT_NAMES[n]}", head,
              slot_roles(n, record, running))
             for n, head in enumerate(slot_headers)]
    for index, ((name, head, role), address) in enumerate(zip(rows,
                                                              addresses)):
        header = decode_header(head)
        if isinstance(header, str):
            version, build, size = header, "", ""
        else:
            version = version_text(header["version"])
            build = build_text(header)
            size = f"{header['image_size']:,} B"
        cells = [name, address_name(address), version, build, size]
        if verified:
            cells.append(signature_text(signatures[index])
                         if not isinstance(header, str) else "")
        cells.append(role)
        lines.append(form.format(*cells).rstrip())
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
    write.add_argument("--good", type=slot)
    write.add_argument("--pending", type=slot)
    write.add_argument("--trial", type=slot)
    write.add_argument("--clear", action="store_true",
                       help="write good, pending and trial all as none")
    write.add_argument("output", type=Path)

    offset_type = lambda text: int(text, 0)  # noqa: E731

    sig_offset = commands.add_parser(
        "sig-offset", help="print where an image's signature starts, in "
        "hex for savebin, from its header; nothing if it has none")
    sig_offset.add_argument("header", type=Path)

    state = commands.add_parser(
        "state", help="the board state summary, the images and the raw "
        "metadata records, as slots.sh show prints them")
    state.add_argument("--meta", nargs=2, type=Path, required=True,
                       metavar="COPY", help="the two metadata copies")
    state.add_argument("--meta-at", nargs=2, type=offset_type,
                       default=META_ADDRESSES, metavar="ADDRESS",
                       help="the copies' CPU addresses")
    state.add_argument("--slot-at", nargs=2, type=offset_type,
                       default=SLOT_ADDRESSES, metavar="ADDRESS",
                       help="the slots' CPU addresses")
    state.add_argument("--internal-at", type=offset_type,
                       default=INTERNAL_ADDRESS, metavar="ADDRESS",
                       help="the internal image's CPU address")
    state.add_argument("--counter", type=Path,
                       help="the version counter's sector")
    for name in ("internal", "slot-a", "slot-b"):
        state.add_argument(f"--{name}", nargs=2, type=Path, required=True,
                           metavar=("HEADER", "SIGNATURE"),
                           help="its header fields and signature; a "
                           "missing signature file means none was read")
    state.add_argument("--images", nargs=3, type=Path, metavar="IMAGE",
                       help="the internal image and each whole slot, to "
                       "check the signatures (needs the cryptography "
                       "package)")
    state.add_argument("--keys", type=Path, default=Path("keys"))

    args = parser.parse_args(argv)

    if args.command == "sig-offset":
        offset = signature_offset(args.header.read_bytes())
        if offset is not None:
            print(f"{offset:X}")
        return 0

    if args.command == "state":
        copies = [decode(path.read_bytes()) for path in args.meta]
        chosen = newest(copies)
        record = copies[chosen] if chosen >= 0 else None
        internal = (read_part(args.internal[0]), read_part(args.internal[1]))
        slot_parts = [(read_part(p[0]), read_part(p[1]))
                      for p in (args.slot_a, args.slot_b)]
        running = running_slot(internal, slot_parts)
        slot_headers = [head for head, _ in slot_parts]
        signatures = None
        if args.images:
            keys = load_keys(args.keys)
            signatures = [signed_by(path.read_bytes(), keys)
                          if path.exists() else None
                          for path in args.images]
        counter = (counter_value(args.counter.read_bytes())
                   if args.counter is not None and args.counter.exists()
                   else None)
        lines = board_state(record, internal[0], running, slot_headers,
                            counter)
        lines += [""] + state_images(
            internal[0], slot_headers,
            (args.internal_at, *args.slot_at), record, running, signatures)
        lines += ["", "Metadata records (raw)"]
        lines += ["  " + line for line in table(copies, tuple(args.meta_at))]
        for line in lines:
            print(line)
        return 0

    if args.command == "write":
        if not 0 <= args.sequence <= 0xFFFFFFFF:
            parser.error("the sequence is a 32-bit number")
        fields = {"--good": args.good, "--pending": args.pending,
                  "--trial": args.trial}
        missing = [name for name, value in fields.items() if value is None]
        if args.clear:
            if len(missing) < 3:
                parser.error("--clear writes every slot field as none: give "
                             "it on its own")
            good = pending = trial = SLOTS["none"]
        elif missing:
            parser.error(f"missing {', '.join(missing)}: give all three of "
                         "--good, --pending and --trial, each A, B or none, "
                         "or --clear on its own to write all three as none")
        else:
            good, pending, trial = fields.values()
        record = encode(args.sequence, good, pending, trial)
        args.output.write_bytes(load_image(record))
        print(f"Wrote {args.output}: {describe(decode(record))}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
