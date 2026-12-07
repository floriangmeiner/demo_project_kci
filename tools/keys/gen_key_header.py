#!/usr/bin/env python3
"""Writes the link's keys from keys/ into a C header for the firmware.

    python3 gen_key_header.py KEYS_DIR OUT.h [--device-test-key]

Run by app/Makefile, which passes --device-test-key when LINK_TEST_KEY=1.
Standard library only, so building the firmware needs no Python packages.
The keys themselves come from `make keys`; see make_test_keys.py.

The header always holds the ground station's public key, which the firmware
pins. With --device-test-key it also holds the STM32's private test seed;
without it, the seed isn't in the header at all, so it can't end up in the
image. The header is written readable by its owner only, like the seed
file, and lives in build/, which git ignores.

See documentation/link_security.md#keys.
"""
from __future__ import annotations

import argparse
import os
import sys
from pathlib import Path

KEY_LEN = 32


def read_key(path: Path) -> bytes:
    try:
        data = path.read_bytes()
    except FileNotFoundError:
        sys.exit(f"{path} missing: run `make keys` from the repo root")
    if len(data) != KEY_LEN:
        sys.exit(f"{path}: {len(data)} bytes, expected {KEY_LEN}")
    return data


def c_array(name: str, data: bytes) -> list[str]:
    lines = [f"static const uint8_t {name}[{len(data)}] = {{"]
    for i in range(0, len(data), 8):
        row = ", ".join(f"0x{b:02x}" for b in data[i:i + 8])
        lines.append(f"  {row},")
    lines.append("};")
    return lines


def main() -> None:
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("keys_dir", type=Path)
    p.add_argument("out", type=Path)
    p.add_argument("--device-test-key", action="store_true",
                   help="include the STM32's private test seed")
    args = p.parse_args()

    out = [
        "/* Generated from keys/ by tools/keys/gen_key_header.py.",
        " * Don't edit or commit: it can hold a private key. */",
        "#ifndef LINK_KEYS_H",
        "#define LINK_KEYS_H",
        "",
        "#include <stdint.h>",
        "",
        "/* The ground station's Ed25519 public key, pinned */",
        *c_array("LINK_GROUND_PUBLIC_KEY",
                 read_key(args.keys_dir / "ground.pub")),
    ]
    if args.device_test_key:
        out += [
            "",
            "/* The STM32's Ed25519 test identity, as an RFC 8032 seed.",
            " * Only in builds with LINK_TEST_KEY=1. */",
            "#define LINK_HAS_DEVICE_TEST_SEED 1",
            *c_array("LINK_DEVICE_TEST_SEED",
                     read_key(args.keys_dir / "device_test.seed")),
        ]
    out += ["", "#endif /* LINK_KEYS_H */", ""]

    args.out.parent.mkdir(parents=True, exist_ok=True)
    fd = os.open(args.out, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, 0o600)
    with os.fdopen(fd, "w", encoding="utf-8") as f:
        f.write("\n".join(out))
    os.chmod(args.out, 0o600)   # in case the file existed with other modes


if __name__ == "__main__":
    main()
