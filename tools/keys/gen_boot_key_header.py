#!/usr/bin/env python3
"""Writes the boot public key into a C header for the bootloader stages.

    python3 gen_boot_key_header.py keys/boot_test.pub OUT.h

Run by mk/stage.mk for boot stages 1 and 2, which check the signed images
against this key. Standard library only, like gen_key_header.py. The key
comes from `make keys`; see make_test_keys.py. It's a public key, so the
header isn't secret, but it lives in build/, which git ignores, because it
changes with keys/.

See documentation/build_system.md#signing.
"""
from __future__ import annotations

import argparse
from pathlib import Path

from gen_key_header import c_array, read_key


def main() -> None:
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("public_key", type=Path)
    p.add_argument("out", type=Path)
    args = p.parse_args()

    out = [
        "/* Generated from keys/ by tools/keys/gen_boot_key_header.py.",
        " * Don't edit or commit. */",
        "#ifndef BOOT_KEY_H",
        "#define BOOT_KEY_H",
        "",
        "#include <stdint.h>",
        "",
        f"/* The boot Ed25519 public key, from {args.public_key.name}:",
        " * boot stage 2 and the application must be signed with its private",
        " * half */",
        *c_array("BOOT_PUBLIC_KEY", read_key(args.public_key)),
        "",
        "#endif /* BOOT_KEY_H */",
        "",
    ]
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_text("\n".join(out), encoding="utf-8")


if __name__ == "__main__":
    main()
