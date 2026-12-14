"""tools/boot/sign_image.py, which turns a linked program into the signed
image the bootloader stages check. It must reproduce boot_image.json, which
the C check also passes, and refuse a program the bootloader would refuse.
"""
import importlib.util
import json
import subprocess
import sys
from pathlib import Path

import pytest
from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives.asymmetric.ed25519 import (
    Ed25519PublicKey,
)

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools" / "boot" / "sign_image.py"
VECTORS = json.loads(
    (ROOT / "tests" / "vectors" / "boot_image.json").read_text())["image"]

_spec = importlib.util.spec_from_file_location("sign_image", SCRIPT)
sign_image = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(sign_image)

V = VECTORS[0]
SEED = bytes.fromhex(V["seed"])
PROGRAM = bytes.fromhex(V["program"])
LOAD = V["load_address"]
REGION = V["region_size"]


def build(program=PROGRAM, **kw):
    args = dict(seed=SEED, version=1, load_address=LOAD, region_size=REGION)
    args.update(kw)
    return sign_image.build_image(program, **args)


@pytest.mark.parametrize("v", VECTORS, ids=[v["source"] for v in VECTORS])
def test_reproduces_the_shared_vectors(v):
    image = sign_image.build_image(
        bytes.fromhex(v["program"]), seed=bytes.fromhex(v["seed"]),
        version=v["version"], load_address=v["load_address"],
        region_size=v["region_size"], commit=bytes.fromhex(v["commit"]),
        dirty=bool(v["dirty"]))
    assert image.hex() == v["image"]


def test_header_layout():
    image = build(version=0x01020304)
    assert image[0:4] == b"KPLR"
    assert int.from_bytes(image[4:6], "little") == 2
    assert int.from_bytes(image[6:8], "little") == 512
    assert int.from_bytes(image[8:12], "little") == len(PROGRAM)
    assert int.from_bytes(image[12:16], "little") == 0x01020304
    assert int.from_bytes(image[16:20], "little") == LOAD
    assert image[20:24] == bytes(4)     # build flags: clean
    assert image[24:44] == bytes(20)    # no commit given
    assert image[44:512] == bytes(468)
    assert image[512:512 + len(PROGRAM)] == PROGRAM
    assert len(image) == 512 + len(PROGRAM) + 64


def test_the_build_id_follows_the_load_address():
    commit = bytes(range(1, 21))
    image = build(commit=commit, dirty=True)
    assert int.from_bytes(image[20:24], "little") == 1   # dirty
    assert image[24:44] == commit
    assert image[44:512] == bytes(468)


def test_the_build_id_is_signed():
    from cryptography.exceptions import InvalidSignature
    from cryptography.hazmat.primitives.asymmetric.ed25519 import (
        Ed25519PrivateKey,
    )
    image = bytearray(build(commit=bytes(range(1, 21))))
    image[20] ^= 1   # the dirty flag
    public = Ed25519PrivateKey.from_private_bytes(SEED).public_key()
    with pytest.raises(InvalidSignature):
        public.verify(bytes(image[-64:]), bytes(image[:-64]))


def test_refuses_a_commit_of_the_wrong_length():
    with pytest.raises(sign_image.ImageError):
        build(commit=bytes(19))


def test_signature_covers_header_and_program():
    image = build()
    key = Ed25519PublicKey.from_public_bytes(bytes.fromhex(V["public_key"]))
    key.verify(image[-64:], image[:-64])
    changed = bytearray(image)
    changed[12] ^= 1   # the version
    with pytest.raises(InvalidSignature):
        key.verify(bytes(changed[-64:]), bytes(changed[:-64]))


def test_a_program_filling_the_region_exactly_is_accepted():
    room = REGION - 512 - 64
    program = PROGRAM + bytes(room - len(PROGRAM))
    assert len(build(program)) == REGION


@pytest.mark.parametrize("program, why", [
    (PROGRAM + bytes(REGION - 576 - len(PROGRAM) + 1), "room for"),
    (PROGRAM[:7], "too small"),
    (bytes(8), "stack pointer"),
    (b"\xff" * 64, "stack pointer"),
    (PROGRAM[:4] + (LOAD + 0x40).to_bytes(4, "little") + PROGRAM[8:],
     "reset handler"),
    (PROGRAM[:4] + (LOAD + 1).to_bytes(4, "little") + PROGRAM[8:],
     "reset handler"),
])
def test_refuses_what_the_bootloader_would(program, why):
    with pytest.raises(sign_image.ImageError, match=why):
        build(program)


def test_refuses_the_wrong_load_address():
    """The boot stage 2 load address for an application: the vector table
    points elsewhere, so this is a build mistake"""
    with pytest.raises(sign_image.ImageError, match="load address"):
        build(load_address=0x08020200)


def test_refuses_a_short_key_and_a_huge_version():
    with pytest.raises(sign_image.ImageError, match="key"):
        build(seed=SEED[:31])
    with pytest.raises(sign_image.ImageError, match="32 bits"):
        build(version=1 << 32)


def run(*args):
    return subprocess.run([sys.executable, str(SCRIPT), *map(str, args)],
                          capture_output=True, text=True)


def test_command_line_writes_the_image(tmp_path):
    (tmp_path / "key.seed").write_bytes(SEED)
    (tmp_path / "program.bin").write_bytes(PROGRAM)
    r = run("--key", tmp_path / "key.seed", "--load-address", hex(LOAD),
            "--region-size", REGION, "--version", V["version"],
            "--commit", V["commit"], "--dirty",
            tmp_path / "program.bin", tmp_path / "image.bin")
    assert r.returncode == 0, r.stderr
    assert V["dirty"] == 1
    assert (tmp_path / "image.bin").read_bytes().hex() == V["image"]
    assert "version 0.0.1 (0x00000001), build 3f2a9c1-dirty" in r.stdout


def test_command_line_refuses_a_short_commit(tmp_path):
    (tmp_path / "key.seed").write_bytes(SEED)
    (tmp_path / "program.bin").write_bytes(PROGRAM)
    r = run("--key", tmp_path / "key.seed", "--load-address", hex(LOAD),
            "--region-size", REGION, "--version", 1, "--commit", "3f2a9c1",
            tmp_path / "program.bin", tmp_path / "image.bin")
    assert r.returncode == 2
    assert "40 hex digits" in r.stderr


def test_command_line_explains_a_missing_key(tmp_path):
    (tmp_path / "program.bin").write_bytes(PROGRAM)
    r = run("--key", tmp_path / "none.seed", "--load-address", hex(LOAD),
            "--region-size", REGION, "--version", 1,
            tmp_path / "program.bin", tmp_path / "image.bin")
    assert r.returncode == 1
    assert "make keys" in r.stderr
    assert not (tmp_path / "image.bin").exists()


def test_command_line_refuses_a_bad_program(tmp_path):
    (tmp_path / "key.seed").write_bytes(SEED)
    (tmp_path / "program.bin").write_bytes(b"\xff" * 64)
    r = run("--key", tmp_path / "key.seed", "--load-address", hex(LOAD),
            "--region-size", REGION, "--version", 1,
            tmp_path / "program.bin", tmp_path / "image.bin")
    assert r.returncode == 1
    assert "stack pointer" in r.stderr
    assert not (tmp_path / "image.bin").exists()
