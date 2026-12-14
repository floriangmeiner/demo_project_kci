"""Turns a linked program into a signed image for the bootloader stages.

    python sign_image.py --key keys/boot_test.seed --load-address 0x08040200 \\
        --region-size 786432 --version 0x00010002 \\
        --commit 3f2a9c1e... [--dirty] program.bin image.bin

Run by the boot stage 2 and application makefiles through uv, because it needs
the cryptography package; see mk/sign.mk. program.bin is the program as
linked, from objcopy -O binary, starting at its vector table.

The image is a 512-byte header, the program, then a 64-byte Ed25519
signature over the header and the program. The header is format 2: after
the version and load address comes the build ID, a flags word (bit 0:
built from a dirty tree) and the 20-byte commit hash. mk/version.mk works
out the version and build ID from Git. boot stages 1 and 2 check it
with boot/src/boot_image.c. The format and the order of the checks are in
documentation/system_memory.md#the-signed-images.

The script refuses a program the bootloader would refuse, so a bad build
fails here rather than on the board: too big for its region, too small for
its two vectors, or a vector table that doesn't fit the load address.
"""
from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

from cryptography.hazmat.primitives.asymmetric.ed25519 import (
    Ed25519PrivateKey,
)

MAGIC = b"KPLR"
HEADER_VERSION = 2
HEADER_SIZE = 512
COMMIT_SIZE = 20
FLAG_DIRTY = 0x1
SIG_SIZE = 64
SEED_SIZE = 32

# The STM32F746's RAM, where the initial stack pointer must point; as
# boot/inc/boot_vectors.h
RAM_START = 0x20000000
RAM_END = 0x20050000


class ImageError(ValueError):
    """The program can't become an image the bootloader would accept."""


def header(program_size: int, version: int, load_address: int,
           commit: bytes = bytes(COMMIT_SIZE), dirty: bool = False) -> bytes:
    """The 512-byte header, little-endian, reserved bytes zero."""
    fields = struct.pack("<4sHHIIII20s", MAGIC, HEADER_VERSION, HEADER_SIZE,
                         program_size, version, load_address,
                         FLAG_DIRTY if dirty else 0, commit)
    return fields.ljust(HEADER_SIZE, b"\x00")


def check_program(program: bytes, load_address: int,
                  region_size: int) -> None:
    """Refuses what boot_image_check() would refuse, apart from the
    signature, which this script makes."""
    if len(program) < 8:
        raise ImageError(f"program is {len(program)} bytes, too small for "
                         "its stack pointer and reset handler")
    room = region_size - HEADER_SIZE - SIG_SIZE
    if len(program) > room:
        raise ImageError(f"program is {len(program)} bytes, but the region "
                         f"has room for {room}")

    sp, reset = struct.unpack_from("<II", program)
    if sp % 4 or not RAM_START < sp <= RAM_END:
        raise ImageError(f"stack pointer 0x{sp:08x} isn't in RAM: is this "
                         "a vector table?")
    offset = (reset & ~1) - load_address
    if not reset & 1 or not 8 <= offset < len(program):
        raise ImageError(f"reset handler 0x{reset:08x} isn't inside a "
                         f"program linked at 0x{load_address:08x}: wrong "
                         "load address?")


def build_image(program: bytes, *, seed: bytes, version: int,
                load_address: int, region_size: int,
                commit: bytes = bytes(COMMIT_SIZE),
                dirty: bool = False) -> bytes:
    """Header, program and signature, ready to write at the image's start.
    Ed25519 is deterministic, so the same inputs give the same bytes."""
    if len(seed) != SEED_SIZE:
        raise ImageError(f"key is {len(seed)} bytes, expected {SEED_SIZE}")
    if not 0 <= version <= 0xFFFFFFFF:
        raise ImageError(f"version {version} doesn't fit in 32 bits")
    if len(commit) != COMMIT_SIZE:
        raise ImageError(f"commit is {len(commit)} bytes, expected "
                         f"{COMMIT_SIZE}")
    check_program(program, load_address, region_size)

    signed = header(len(program), version, load_address, commit,
                    dirty) + program
    key = Ed25519PrivateKey.from_private_bytes(seed)
    return signed + key.sign(signed)


def _int(text: str) -> int:
    return int(text, 0)


def _commit(text: str) -> bytes:
    try:
        raw = bytes.fromhex(text)
    except ValueError:
        raw = b""
    if len(raw) != COMMIT_SIZE:
        raise argparse.ArgumentTypeError("a commit is 40 hex digits")
    return raw


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--key", type=Path, required=True,
                   help="the boot key, a 32-byte RFC 8032 seed")
    p.add_argument("--load-address", type=_int, required=True,
                   help="where the program is linked, e.g. 0x08040200")
    p.add_argument("--region-size", type=_int, required=True,
                   help="bytes for header, program and signature")
    p.add_argument("--version", type=_int, required=True,
                   help="the image's version, for the version counter")
    p.add_argument("--commit", type=_commit, default=bytes(COMMIT_SIZE),
                   help="the commit hash, 40 hex digits; zeros if left "
                   "out")
    p.add_argument("--dirty", action="store_true",
                   help="built from a tree with uncommitted changes")
    p.add_argument("program", type=Path, help="the program, from objcopy")
    p.add_argument("image", type=Path, help="the signed image to write")
    args = p.parse_args(argv)

    try:
        seed = args.key.read_bytes()
    except FileNotFoundError:
        print(f"{args.key} missing: run `make keys` from the repo root",
              file=sys.stderr)
        return 1

    try:
        image = build_image(args.program.read_bytes(), seed=seed,
                            version=args.version,
                            load_address=args.load_address,
                            region_size=args.region_size,
                            commit=args.commit, dirty=args.dirty)
    except ImageError as e:
        print(f"{args.program}: {e}", file=sys.stderr)
        return 1

    args.image.write_bytes(image)
    version = (f"{args.version >> 24}.{(args.version >> 16) & 0xFF}."
               f"{args.version & 0xFFFF}")
    build = args.commit.hex()[:7] + ("-dirty" if args.dirty else "")
    print(f"{args.image}: {len(image)} bytes, version {version} "
          f"(0x{args.version:08X}), build {build}, program at "
          f"0x{args.load_address:08x}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
