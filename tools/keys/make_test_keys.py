"""Generates the test keys for the link and the boot images into keys/.

    make keys                 # from the repo root
    make keys FORCE=1         # replace keys that exist

Writes three Ed25519 key pairs, each as raw 32-byte files:

    keys/device_test.seed     the STM32's test identity, private: built into
                              debug firmware only (Slice 3, until the ATECC608)
    keys/device_test.pub      its public key, for the ground station
    keys/ground.seed          the ground station's identity, private
    keys/ground.pub           its public key, built into the firmware
    keys/boot_test.seed       the test boot key, private: signs boot stage 2 and
                              the application in every build for now
    keys/boot_test.pub        its public key, built into both stages

A seed is the 32-byte private key of RFC 8032; Monocypher's
crypto_ed25519_key_pair() and cryptography's from_private_bytes() both take
it. keys/ is ignored by git. The private files are readable by their owner
only.

Existing keys are kept unless --force is given, because replacing one means
reflashing the firmware and restarting the ground station together, or for
the boot key, reflashing both stages and the application. See
documentation/link_security.md#keys and documentation/system_boot.md.
"""
from __future__ import annotations

import argparse
import os
import sys
from pathlib import Path

from cryptography.hazmat.primitives.asymmetric.ed25519 import (
    Ed25519PrivateKey,
)
from cryptography.hazmat.primitives.serialization import (
    Encoding,
    NoEncryption,
    PrivateFormat,
    PublicFormat,
)

KEYS = ("device_test", "ground", "boot_test")
DEFAULT_DIR = Path(__file__).resolve().parents[2] / "keys"


def _write(path: Path, data: bytes, mode: int) -> None:
    # Create with the final permissions, so a private key is never readable
    # by others, even briefly
    fd = os.open(path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, mode)
    with os.fdopen(fd, "wb") as f:
        f.write(data)
    os.chmod(path, mode)   # in case the file existed with other permissions


def make_key(directory: Path, name: str) -> None:
    key = Ed25519PrivateKey.generate()
    seed = key.private_bytes(Encoding.Raw, PrivateFormat.Raw, NoEncryption())
    pub = key.public_key().public_bytes(Encoding.Raw, PublicFormat.Raw)
    _write(directory / f"{name}.seed", seed, 0o600)
    _write(directory / f"{name}.pub", pub, 0o644)


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    p.add_argument("--dir", type=Path, default=DEFAULT_DIR,
                   help=f"where to write the keys (default {DEFAULT_DIR})")
    p.add_argument("--force", action="store_true",
                   help="replace keys that already exist")
    args = p.parse_args(argv)

    args.dir.mkdir(mode=0o700, exist_ok=True)
    for name in KEYS:
        if (args.dir / f"{name}.seed").exists() and not args.force:
            print(f"{name}: kept, already in {args.dir}")
            continue
        make_key(args.dir, name)
        print(f"{name}: new key pair written to {args.dir}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
