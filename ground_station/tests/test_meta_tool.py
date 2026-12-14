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
