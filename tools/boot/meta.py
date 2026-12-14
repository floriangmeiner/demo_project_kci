"""Writes and reads the update metadata record in QSPI flash, for loading
and checking it through the J-Link. tools/debug/slots.sh runs it.

    python meta.py write --good A --pending B --trial none out.bin
    python meta.py show copy1.bin copy2.bin
    python meta.py show --at 0x200000 0x210000 copy1.bin copy2.bin
    python meta.py slots slot_a.bin slot_b.bin
    python meta.py slots --images a.bin b.bin slot_a.bin slot_b.bin
    python meta.py state --meta ... --internal ... --slot-a ... --slot-b ...

write makes a file to load at QSPI_META_1: the record, then 0xFF up to and
through the first record's worth of QSPI_META_2, so the J-Link leaves copy
2 erased and boot stage 2 reads the new copy 1 whatever copy 2 held before.

show decodes the two copies, each a BOOT_META_SIZE dump read from
QSPI_META_1 and QSPI_META_2, and says which one boot stage 2 would use.
Each copy is shown by its QSPI offset; --at gives the offsets, which
default to mk/layout.mk's at the time of writing.

slots decodes the start of each slot's signed image header, a
HEADER_FIELDS_SIZE dump from QSPI_SLOT_A and QSPI_SLOT_B, and shows its
version and image size. With --images, dumps of the whole slots, it also
checks each signature against the public keys in keys/ and names the ones
it's valid with. That needs the cryptography package, so run it through uv
then; everything else needs only the standard library. Boot stage 2 still
checks each image itself, version included, before it installs it. The
header is the one tools/boot/sign_image.py writes; see
documentation/system_memory.md#the-signed-images.

state is what tools/debug/slots.sh show prints: the board state in words,
the images in internal flash and in the two slots, and the raw metadata
records, all by CPU address. See tools/debug/slots_show.md.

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
HEADER_VERSION = 1
HEADER_SIZE = 512
SIGNATURE_SIZE = 64
HEADER_FIELDS = "<4sHHIII"  # magic, format, header size, program size,
                            # version, load address
HEADER_FIELDS_SIZE = struct.calcsize(HEADER_FIELDS)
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


TABLE_FORMAT = "{:<%d}{:<10}{:<6}{:<9}{:<7}{}"


def offset_name(offset: int) -> str:
    return f"0x{offset:06X}"


def address_name(address: int) -> str:
    return f"0x{address:08X}"


def table(copies: list[dict | None],
          offsets: tuple[int, int] = META_OFFSETS,
          name=offset_name) -> list[str]:
    """The two copies as a titled table, one row each, by QSPI offset, or
    as name gives each offset. The copy boot stage 2 uses is marked
    current, and the other valid one previous."""
    chosen = newest(copies)
    names = [name(offset) for offset in offsets]
    width = max(11, max(len(text) for text in names) + 2)
    form = TABLE_FORMAT % width
    lines = ["Update metadata in QSPI flash",
             form.format("Record at", "Sequence", "Good", "Pending",
                         "Trial", "").rstrip(),
             form.format("---------", "--------", "----", "-------",
                         "-----", "").rstrip()]
    for index, (text, record) in enumerate(zip(names, copies)):
        if record is None:
            lines.append(f"{text:<{width}}not valid")
        else:
            mark = "<- current" if index == chosen else "(previous)"
            lines.append(form.format(
                text, record["sequence"],
                SLOT_NAMES[record["good"]],
                SLOT_NAMES[record["pending"]], SLOT_NAMES[record["trial"]],
                mark))
    return lines


def decode_header(raw: bytes) -> dict | str:
    """A slot's image header fields, or the text "erased" or "no image"."""
    if len(raw) != HEADER_FIELDS_SIZE:
        return "no image"
    if raw == b"\xff" * HEADER_FIELDS_SIZE:
        return "erased"
    magic, fmt, header_size, program_size, version, load_address = (
        struct.unpack(HEADER_FIELDS, raw))
    if (magic != HEADER_MAGIC or fmt != HEADER_VERSION
            or header_size != HEADER_SIZE):
        return "no image"
    return {"version": version,
            "image_size": HEADER_SIZE + program_size + SIGNATURE_SIZE,
            "load_address": load_address}


SLOT_FORMAT = "{:<6}{:<10}{:<9}{:<13}{}"
SLOT_FORMAT_VERIFIED = "{:<6}{:<10}{:<9}{:<13}{:<14}{}"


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
    header = decode_header(image[:HEADER_FIELDS_SIZE])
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


def slot_table(headers: list[dict | str],
               offsets: tuple[int, int] = SLOT_OFFSETS,
               signatures: list[list[str] | None] | None = None
               ) -> list[str]:
    """The two slots' headers as a titled table, one row each, with each
    signature's result if signatures is given"""
    verified = signatures is not None
    signatures = signatures or [None, None]
    title = ("Slot images in QSPI flash (signatures checked against keys/)"
             if verified else
             "Slot images in QSPI flash (headers only, signatures not "
             "checked)")
    columns = ["Slot", "At", "Version", "Image size", "Load address"]
    form = SLOT_FORMAT
    if verified:
        columns.append("Signature")
        form = SLOT_FORMAT_VERIFIED
    lines = [title, form.format(*columns).rstrip(),
             form.format(*("-" * len(c) for c in columns)).rstrip()]
    for name, offset, header, names in zip("AB", offsets, headers,
                                           signatures):
        if isinstance(header, str):
            lines.append(f"{name:<6}{offset_name(offset):<10}{header}")
        else:
            lines.append(form.format(
                name, offset_name(offset), header["version"],
                f"{header['image_size']:,} B",
                f"0x{header['load_address']:08X}",
                signature_text(names)).rstrip())
    return lines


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
    """As boot_slot_same_image(): the identifying header bytes and the
    signature both match"""
    return (len(head_a) == HEADER_FIELDS_SIZE and
            len(sig_a) == SIGNATURE_SIZE and
            head_a == head_b and sig_a == sig_b)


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
        return f"{name} (version {header['version']})"

    internal = decode_header(internal_header)
    if isinstance(internal, str):
        running_text = "no valid image in internal flash"
    elif running == none:
        running_text = (f"version {internal['version']}, not from a slot "
                        "(flashed straight to internal flash)")
    else:
        running_text = (f"version {internal['version']}, the image in slot "
                        f"{SLOT_NAMES[running]}")

    lines = ["Board state", STATE_LABEL.format("Running:", running_text)]
    if counter is not None:
        lines.append(STATE_LABEL.format(
            "Version counter:",
            f"{counter}, the lowest version boot stage 2 accepts"))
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


STATE_IMAGE_FORMAT = "  {:<16}{:<12}{:<9}{:<13}{}"
STATE_IMAGE_FORMAT_VERIFIED = "  {:<16}{:<12}{:<9}{:<13}{:<33}{}"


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
    columns = ["Image", "At", "Version", "Image size"]
    if verified:
        columns.append("Signature")
    columns.append("Role")
    lines = ["Images" + (" (signatures checked against keys/)"
                         if verified else ""),
             form.format(*columns).rstrip(),
             form.format(*("-" * len(c) for c in columns)).rstrip()]
    rows = [("Internal flash", internal_header,
             internal_role(internal_header, running))]
    rows += [(f"QSPI Slot {SLOT_NAMES[n]}", head, slot_roles(n, record, running))
             for n, head in enumerate(slot_headers)]
    for index, ((name, head, role), address) in enumerate(zip(rows,
                                                              addresses)):
        header = decode_header(head)
        if isinstance(header, str):
            version, size = header, ""
        else:
            version = str(header["version"])
            size = f"{header['image_size']:,} B"
        cells = [name, address_name(address), version, size]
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

    slots = commands.add_parser("slots", help="decode the two slots' "
                                "image headers")
    slots.add_argument("--at", nargs=2, type=lambda text: int(text, 0),
                       default=SLOT_OFFSETS, metavar="OFFSET",
                       help="the QSPI offsets the headers were read from")
    slots.add_argument("slot_a", type=Path)
    slots.add_argument("slot_b", type=Path)
    slots.add_argument("--images", nargs=2, type=Path, metavar="IMAGE",
                       help="each whole slot, from which each image is "
                       "taken at the size its header gives; checks their "
                       "signatures (needs the cryptography package)")
    slots.add_argument("--keys", type=Path, default=Path("keys"),
                       help="the public keys to check against: each "
                       "32-byte .pub file; keys/ by default")

    offset_type = lambda text: int(text, 0)  # noqa: E731

    sig_offset = commands.add_parser(
        "sig-offset", help="print where an image's signature starts, in "
        "hex for savebin, from its header; nothing if it has none")
    sig_offset.add_argument("header", type=Path)

    state = commands.add_parser(
        "state", help="the board state summary, the slots and the raw "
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
        lines += ["  " + line for line in
                  table(copies, tuple(args.meta_at), address_name)[1:]]
        for line in lines:
            print(line)
        return 0

    if args.command == "slots":
        headers = [decode_header(path.read_bytes())
                   for path in (args.slot_a, args.slot_b)]
        signatures = None
        if args.images:
            keys = load_keys(args.keys)
            signatures = [signed_by(path.read_bytes(), keys)
                          if path.exists() else None
                          for path in args.images]
        for line in slot_table(headers, tuple(args.at), signatures):
            print(line)
        return 0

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
