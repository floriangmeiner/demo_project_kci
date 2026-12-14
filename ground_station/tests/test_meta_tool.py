"""tools/boot/meta.py, which writes and reads the update metadata record
through the J-Link. It must make the same record as boot/src/boot_meta.c
and reject what that code rejects.
"""
import importlib.util
import struct
import zlib
from pathlib import Path

import pytest

ROOT = Path(__file__).resolve().parents[2]
SCRIPT = ROOT / "tools" / "boot" / "meta.py"

_spec = importlib.util.spec_from_file_location("meta", SCRIPT)
meta = importlib.util.module_from_spec(_spec)
_spec.loader.exec_module(meta)

A, B, NONE = 0, 1, 0xFF


def test_crc_is_the_one_the_c_code_uses():
    # The check value in tests/unit/test_boot_meta.c
    assert zlib.crc32(b"123456789") == 0xCBF43926


def test_fields_sit_at_the_documented_offsets():
    # The same record as test_fields_sit_at_the_documented_offsets in
    # tests/unit/test_boot_meta.c
    raw = meta.encode(7, A, B, NONE)
    assert raw[:16] == bytes([ord("K"), ord("P"), ord("M"), ord("D"),
                              1, 0, 20, 0, 7, 0, 0, 0, A, B, NONE, 0])
    assert struct.unpack("<I", raw[16:])[0] == zlib.crc32(raw[:16])


@pytest.mark.parametrize("good", [A, B, NONE])
@pytest.mark.parametrize("pending", [A, B, NONE])
@pytest.mark.parametrize("trial", [A, B, NONE])
def test_a_record_reads_back_as_written(good, pending, trial):
    record = meta.decode(meta.encode(0xFFFFFFFE, good, pending, trial))
    assert record == {"sequence": 0xFFFFFFFE, "good": good,
                      "pending": pending, "trial": trial}


def test_erased_flash_is_not_a_record():
    assert meta.decode(b"\xff" * meta.SIZE) is None


def test_every_flipped_bit_is_caught():
    raw = meta.encode(3, A, NONE, B)
    for bit in range(meta.SIZE * 8):
        damaged = bytearray(raw)
        damaged[bit // 8] ^= 1 << (bit % 8)
        assert meta.decode(bytes(damaged)) is None, bit


def test_an_unknown_slot_is_rejected_even_with_a_good_crc():
    body = bytearray(meta.encode(1, A, NONE, NONE)[:16])
    body[12] = 2
    raw = bytes(body) + struct.pack("<I", zlib.crc32(body))
    assert meta.decode(raw) is None


def test_the_newer_valid_copy_wins_and_copy_1_wins_a_tie():
    four = meta.decode(meta.encode(4, A, NONE, NONE))
    five = meta.decode(meta.encode(5, B, NONE, NONE))
    assert meta.newest([four, five]) == 1
    assert meta.newest([five, four]) == 0
    assert meta.newest([four, four]) == 0
    assert meta.newest([None, four]) == 1
    assert meta.newest([None, None]) == -1


def test_the_load_file_leaves_copy_2_erased():
    record = meta.encode(1, NONE, B, NONE)
    image = meta.load_image(record)
    assert image[:meta.SIZE] == record
    assert len(image) == meta.COPY_DISTANCE + meta.SIZE
    assert set(image[meta.SIZE:]) == {0xFF}


def test_write_then_show(tmp_path, capsys):
    out = tmp_path / "meta.bin"
    assert meta.main(["write", "--pending", "b", "--good", "A",
                      str(out)]) == 0
    image = out.read_bytes()
    copy1 = tmp_path / "copy1.bin"
    copy2 = tmp_path / "copy2.bin"
    copy1.write_bytes(image[:meta.SIZE])
    copy2.write_bytes(image[meta.COPY_DISTANCE:])
    capsys.readouterr()
    assert meta.main(["show", str(copy1), str(copy2)]) == 0
    printed = capsys.readouterr().out
    assert printed.splitlines() == [
        "Update metadata in QSPI flash",
        "Record at  Sequence  Good  Pending  Trial",
        "---------  --------  ----  -------  -----",
        "0x200000   1         A     B        none",
        "0x210000   not valid",
        "Boot stage 2 uses: the record at 0x200000",
    ]


def header(version=3, program_size=133904 - 576, magic=b"KPLR", fmt=1,
           size=512, load=0x08040200):
    return struct.pack("<4sHHIII", magic, fmt, size, program_size, version,
                       load)


def test_a_slot_header_matches_the_signing_script():
    # The same fields, in the same order, as tools/boot/sign_image.py
    sign_image = (ROOT / "tools" / "boot" / "sign_image.py").read_text()
    assert 'struct.pack("<4sHHIII"' in sign_image
    assert meta.HEADER_FIELDS == "<4sHHIII"
    assert meta.HEADER_FIELDS_SIZE == 20


def test_a_slot_header_gives_the_version_and_image_size():
    assert meta.decode_header(header()) == {
        "version": 3, "image_size": 133904, "load_address": 0x08040200}


def test_an_erased_slot_says_so():
    assert meta.decode_header(b"\xff" * 20) == "erased"


@pytest.mark.parametrize("raw", [
    header(magic=b"KPMD"), header(fmt=2), header(size=256), b"\x00" * 20,
    header()[:19],
])
def test_anything_else_is_no_image(raw):
    assert meta.decode_header(raw) == "no image"


def test_slots_prints_a_table(tmp_path, capsys):
    a = tmp_path / "a.bin"
    b = tmp_path / "b.bin"
    a.write_bytes(header(version=3))
    b.write_bytes(b"\xff" * 20)
    assert meta.main(["slots", str(a), str(b)]) == 0
    assert capsys.readouterr().out.splitlines() == [
        "Slot images in QSPI flash (headers only, signatures not checked)",
        "Slot  At        Version  Image size   Load address",
        "----  --        -------  ----------   ------------",
        "A     0x000000  3        133,904 B    0x08040200",
        "B     0x100000  erased",
    ]


def signed_image(key, version=3, program=b"\x11" * 300):
    from cryptography.hazmat.primitives.asymmetric.ed25519 import (
        Ed25519PrivateKey,
    )
    assert isinstance(key, Ed25519PrivateKey)
    head = header(version=version, program_size=len(program)).ljust(
        512, b"\x00")
    return head + program + key.sign(head + program)


def raw_public(key):
    from cryptography.hazmat.primitives import serialization
    return key.public_key().public_bytes(serialization.Encoding.Raw,
                                         serialization.PublicFormat.Raw)


@pytest.fixture
def keys():
    from cryptography.hazmat.primitives.asymmetric.ed25519 import (
        Ed25519PrivateKey,
    )
    return {"boot.pub": Ed25519PrivateKey.generate(),
            "other.pub": Ed25519PrivateKey.generate()}


def test_a_signature_names_the_key_it_is_valid_with(keys):
    public = {name: raw_public(key) for name, key in keys.items()}
    image = signed_image(keys["boot.pub"])
    # A whole-slot dump: the image, then erased flash
    assert meta.signed_by(image + b"\xff" * 1000, public) == ["boot.pub"]


def test_a_changed_byte_is_valid_with_no_key(keys):
    public = {name: raw_public(key) for name, key in keys.items()}
    image = bytearray(signed_image(keys["boot.pub"]))
    image[600] ^= 1
    assert meta.signed_by(bytes(image), public) == []


def test_a_cut_short_image_is_valid_with_no_key(keys):
    public = {name: raw_public(key) for name, key in keys.items()}
    image = signed_image(keys["boot.pub"])
    assert meta.signed_by(image[:-1], public) == []


def test_only_32_byte_pub_files_are_keys(tmp_path, keys):
    (tmp_path / "boot.pub").write_bytes(raw_public(keys["boot.pub"]))
    (tmp_path / "boot.seed").write_bytes(b"\x00" * 32)
    (tmp_path / "short.pub").write_bytes(b"\x00" * 31)
    assert list(meta.load_keys(tmp_path)) == ["boot.pub"]


def test_slots_with_images_adds_the_signature_column(tmp_path, capsys,
                                                     keys):
    key_dir = tmp_path / "keys"
    key_dir.mkdir()
    (key_dir / "boot.pub").write_bytes(raw_public(keys["boot.pub"]))
    good = signed_image(keys["boot.pub"], version=3)
    bad = bytearray(signed_image(keys["boot.pub"], version=4))
    bad[600] ^= 1
    paths = {}
    for name, data in [("a", good), ("b", bytes(bad))]:
        paths[name] = tmp_path / f"{name}.bin"
        paths[name].write_bytes(data + b"\xff" * 100)
        paths[name + "_head"] = tmp_path / f"{name}_head.bin"
        paths[name + "_head"].write_bytes(data[:20])
    assert meta.main(["slots", "--keys", str(key_dir), "--images",
                      str(paths["a"]), str(paths["b"]),
                      str(paths["a_head"]), str(paths["b_head"])]) == 0
    lines = capsys.readouterr().out.splitlines()
    assert lines[0] == ("Slot images in QSPI flash "
                        "(signatures checked against keys/)")
    assert lines[1].endswith("Load address  Signature")
    assert lines[3].endswith("0x08040200    valid: boot.pub")
    assert lines[4].endswith("0x08040200    not valid with any key in keys/")
