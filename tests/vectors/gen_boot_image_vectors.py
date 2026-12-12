#!/usr/bin/env python3
"""Writes tests/vectors/boot_image.json: signed images that the C image
check and the Python signing script must both agree on.

    uv run --project ground_station python tests/vectors/gen_boot_image_vectors.py

Run by hand, from the repo root, when the image format changes; the JSON is
committed. The boot key is RFC 8032 section 7.1's TEST 1, a published test
key, so the file holds no secret.

Ed25519 signatures are deterministic, so every byte is fixed. The images
come from tools/boot/sign_image.py, not from a published source: they show
that the signer and boot/src/boot_image.c agree, and catch either one
changing.
"""
import json
import sys
from pathlib import Path

from cryptography.hazmat.primitives.asymmetric.ed25519 import (
    Ed25519PrivateKey,
)
from cryptography.hazmat.primitives.serialization import (
    Encoding,
    PublicFormat,
)

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "tests" / "vectors" / "boot_image.json"
sys.path.insert(0, str(ROOT / "tools" / "boot"))

import sign_image  # noqa: E402

BOOT_SEED = bytes.fromhex(
    "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60")

# The STM32F746's top of RAM, the stack pointer CubeMX's linker script gives
INITIAL_SP = 0x20050000


def program(load_address: int, size: int) -> bytes:
    """A stand-in program: a vector table whose reset handler points into
    it, then a counting pattern"""
    body = bytes((i * 7 + 1) & 0xFF for i in range(size - 8))
    reset = load_address + 0x41   # Thumb bit set
    return (INITIAL_SP.to_bytes(4, "little") +
            reset.to_bytes(4, "little") + body)


def vector(source: str, load_address: int, region_size: int,
           version: int, size: int) -> dict:
    prog = program(load_address, size)
    image = sign_image.build_image(prog, seed=BOOT_SEED, version=version,
                                   load_address=load_address,
                                   region_size=region_size)
    public = Ed25519PrivateKey.from_private_bytes(BOOT_SEED).public_key()
    return {
        "source": source,
        "seed": BOOT_SEED.hex(),
        "public_key": public.public_bytes(Encoding.Raw,
                                          PublicFormat.Raw).hex(),
        "program": prog.hex(),
        "image": image.hex(),
        "load_address": load_address,
        "region_size": region_size,
        "version": version,
    }


def main() -> None:
    doc = {
        "_about": [
            "Signed boot images; see",
            "documentation/system_memory.md#the-signed-images. Generated",
            "by gen_boot_image_vectors.py with RFC 8032 TEST 1's key. Not",
            "a published vector: the C check and the Python signer must",
            "both reproduce it. Hex strings are bytes; the rest are",
            "integers.",
        ],
        "image": [
            vector("application, version 1", 0x08040200, 786432, 1, 256),
            vector("stage 2, version 0x01020304", 0x08020200, 131072,
                   0x01020304, 100),
        ],
    }
    OUT.write_text(json.dumps(doc, indent=2) + "\n", encoding="utf-8")
    print(f"wrote {OUT}")


if __name__ == "__main__":
    main()
