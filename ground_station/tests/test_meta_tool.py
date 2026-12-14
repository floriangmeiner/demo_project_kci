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


def test_write_needs_the_fields_or_clear(tmp_path, capsys):
    out = tmp_path / "meta.bin"
    with pytest.raises(SystemExit) as stop:
        meta.main(["write", str(out)])
    assert stop.value.code == 2
    assert "--clear" in capsys.readouterr().err
    assert not out.exists()


def test_clear_writes_every_field_as_none(tmp_path):
    out = tmp_path / "meta.bin"
    assert meta.main(["write", "--clear", str(out)]) == 0
    record = meta.decode(out.read_bytes()[:meta.SIZE])
    assert (record["good"], record["pending"], record["trial"]) == (
        NONE, NONE, NONE)


def test_clear_goes_on_its_own(tmp_path, capsys):
    out = tmp_path / "meta.bin"
    with pytest.raises(SystemExit):
        meta.main(["write", "--clear", "--good", "A", str(out)])
    assert "on its own" in capsys.readouterr().err
    assert not out.exists()


def test_every_field_must_be_named(tmp_path, capsys):
    # --pending B alone would otherwise clear the good slot unnoticed
    out = tmp_path / "meta.bin"
    with pytest.raises(SystemExit):
        meta.main(["write", "--pending", "B", str(out)])
    assert "missing --good, --trial" in capsys.readouterr().err
    assert not out.exists()
    assert meta.main(["write", "--good", "none", "--pending", "B",
                      "--trial", "none", str(out)]) == 0
    record = meta.decode(out.read_bytes()[:meta.SIZE])
    assert (record["good"], record["pending"], record["trial"]) == (
        NONE, B, NONE)


def test_write_then_state(tmp_path, capsys):
    """The record write makes, read back as slots.sh show reads it"""
    out = tmp_path / "meta.bin"
    assert meta.main(["write", "--pending", "b", "--good", "A",
                      "--trial", "none", str(out)]) == 0
    image = out.read_bytes()
    copy1 = tmp_path / "copy1.bin"
    copy2 = tmp_path / "copy2.bin"
    copy1.write_bytes(image[:meta.SIZE])
    copy2.write_bytes(image[meta.COPY_DISTANCE:])
    head = tmp_path / "head.bin"
    head.write_bytes(b"\xff" * 20)
    missing = tmp_path / "missing.bin"
    capsys.readouterr()
    assert meta.main(["state", "--meta", str(copy1), str(copy2),
                      "--internal", str(head), str(missing),
                      "--slot-a", str(head), str(missing),
                      "--slot-b", str(head), str(missing)]) == 0
    lines = capsys.readouterr().out.splitlines()
    assert lines[-5:] == [
        "Metadata records (raw)",
        "  Record at   Sequence  Good  Pending  Trial",
        "  ---------   --------  ----  -------  -----",
        "  0x90200000  1         A     B        none   <- current",
        "  0x90210000  not valid",
    ]


COMMIT = bytes.fromhex("3f2a9c1e0102030405060708090a0b0c0d0e0f10")


def header(version=3, program_size=133904 - 576, magic=b"KPLR", fmt=2,
           size=512, load=0x08040200, dirty=False, commit=COMMIT):
    """The header's first HEADER_READ_SIZE bytes, as sign_image.py writes
    them; format 1 has zeros where format 2 has the build ID"""
    fields = struct.pack("<4sHHIII", magic, fmt, size, program_size,
                         version, load)
    if fmt == 1:
        return fields + bytes(24)
    return fields + struct.pack("<I20s", int(dirty), commit)


def test_a_slot_header_matches_the_signing_script():
    # The same fields, in the same order, as tools/boot/sign_image.py
    sign_image = (ROOT / "tools" / "boot" / "sign_image.py").read_text()
    assert 'struct.pack("<4sHHIIII20s"' in sign_image
    assert meta.HEADER_FIELDS + meta.BUILD_FIELDS[1:] == "<4sHHIIII20s"
    assert meta.HEADER_FIELDS_SIZE == 20
    assert meta.HEADER_READ_SIZE == 44


def test_a_slot_header_gives_the_version_size_and_build():
    assert meta.decode_header(header(dirty=True)) == {
        "version": 3, "image_size": 133904, "load_address": 0x08040200,
        "format": 2, "build": {"commit": COMMIT.hex(), "dirty": True}}


def test_a_format_1_header_has_no_build():
    decoded = meta.decode_header(header(fmt=1))
    assert decoded["version"] == 3
    assert decoded["build"] is None
    assert meta.build_text(decoded) == "none"


def test_the_build_is_a_short_hash():
    assert meta.build_text(meta.decode_header(header())) == "3f2a9c1"
    assert (meta.build_text(meta.decode_header(header(dirty=True)))
            == "3f2a9c1-dirty")


@pytest.mark.parametrize("version,text", [
    (1, "0.0.1"), (0x01020003, "1.2.3"), (0xFFFFFFFF, "255.255.65535"),
])
def test_versions_show_as_major_minor_patch(version, text):
    # As tools/boot/git_version.py packs them
    assert meta.version_text(version) == text


def test_an_erased_slot_says_so():
    assert meta.decode_header(b"\xff" * 20) == "erased"


@pytest.mark.parametrize("raw", [
    header(magic=b"KPMD"), header(fmt=3), header(size=256), b"\x00" * 44,
    header()[:19],
])
def test_anything_else_is_no_image(raw):
    assert meta.decode_header(raw) == "no image"


def test_the_current_record_is_marked_and_the_other_is_previous():
    older = meta.decode(meta.encode(2, A, NONE, B))
    newer = meta.decode(meta.encode(3, B, NONE, NONE))
    assert meta.table([newer, older]) == [
        "Record at   Sequence  Good  Pending  Trial",
        "---------   --------  ----  -------  -----",
        "0x90200000  3         B     none     none   <- current",
        "0x90210000  2         A     none     B      (previous)",
    ]
    assert meta.table([None, None])[2:] == [
        "0x90200000  not valid",
        "0x90210000  not valid",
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


def test_state_with_images_checks_every_signature(tmp_path, capsys, keys):
    key_dir = tmp_path / "keys"
    key_dir.mkdir()
    (key_dir / "boot.pub").write_bytes(raw_public(keys["boot.pub"]))
    good = signed_image(keys["boot.pub"], version=3)
    bad = bytearray(signed_image(keys["boot.pub"], version=4))
    bad[600] ^= 1
    erased = tmp_path / "erased.bin"
    erased.write_bytes(b"\xff" * meta.SIZE)
    args = ["state", "--keys", str(key_dir),
            "--meta", str(erased), str(erased)]
    images = []
    for name, data in [("internal", good), ("slot-a", good),
                       ("slot-b", bytes(bad))]:
        head, sig, image = (tmp_path / f"{name}_{part}.bin"
                            for part in ("head", "sig", "image"))
        head.write_bytes(data[:20])
        sig.write_bytes(data[-meta.SIGNATURE_SIZE:])
        image.write_bytes(data + b"\xff" * 100)  # a whole slot, trimmed
        args += [f"--{name}", str(head), str(sig)]
        images.append(str(image))
    assert meta.main(args + ["--images", *images]) == 0
    lines = capsys.readouterr().out.splitlines()
    start = lines.index("Images (signatures checked against keys/)")
    rows = lines[start + 3:start + 6]
    assert "valid: boot.pub" in rows[0]
    assert rows[0].endswith("running, copy of QSPI Slot A")
    assert "valid: boot.pub" in rows[1]
    assert rows[1].endswith("in internal flash")
    assert rows[2].endswith("not valid with any key in keys/")


# --- The board state summary ----------------------------------------------

SIG_A = bytes(range(64))
SIG_B = bytes(range(64, 128))


def state(record, internal, slots, running=None):
    """board_state() for a record, the internal (header, signature) and the
    slots' (header, signature)"""
    if running is None:
        running = meta.running_slot(internal, slots)
    return meta.board_state(record, internal[0], running,
                            [head for head, _ in slots])


def test_the_running_image_is_matched_by_header_and_signature():
    a, b = (header(version=3), SIG_A), (header(version=4), SIG_B)
    assert meta.running_slot(b, [a, b]) == B
    assert meta.running_slot(a, [a, b]) == A
    assert meta.running_slot((header(version=4), SIG_A), [a, b]) == NONE
    assert meta.running_slot((header(version=4), b""), [a, b]) == NONE


@pytest.mark.parametrize("good,pending,trial,expected", [
    (NONE, NONE, NONE, ("none", NONE)),
    (A, NONE, NONE, ("none", NONE)),
    (A, B, NONE, ("install", B)),
    (A, B, B, ("install", B)),
    (A, NONE, B, ("rollback", A)),
    (NONE, NONE, B, ("none", NONE)),
    (B, NONE, B, ("none", NONE)),
])
def test_the_first_step_follows_boot_update_first(good, pending, trial,
                                                  expected):
    # The same cases as tests/unit/test_boot_update.c
    record = meta.decode(meta.encode(1, good, pending, trial))
    assert meta.first_step(record) == expected


def test_no_record_means_no_step():
    assert meta.first_step(None) == ("none", NONE)


def test_a_settled_board_says_what_runs_and_what_would_be_restored():
    a, b = (header(version=3), SIG_A), (header(version=4), SIG_B)
    record = meta.decode(meta.encode(3, B, NONE, NONE))
    assert state(record, b, [a, b]) == [
        "Board state",
        "  Running:           version 0.0.4, the image in slot B",
        "  Good slot:         B (version 0.0.4), the fallback for a rollback "
        "or restore",
        "  Pending:           nothing",
        "  On trial:          nothing",
        "  Boot stage 2 now:  checks and runs the image in internal flash "
        "as it is",
        "  If it's refused:   restores slot B (version 0.0.4)",
    ]


def test_an_unconfirmed_trial_says_it_rolls_back():
    a, b = (header(version=3), SIG_A), (header(version=4), SIG_B)
    record = meta.decode(meta.encode(2, A, NONE, B))
    lines = state(record, b, [a, b])
    assert lines[4] == ("  On trial:          B (version 0.0.4), waiting for "
                        "the application to confirm it")
    assert lines[5] == ("  Boot stage 2 now:  rolls back: installs slot A "
                        "(version 0.0.3) over the unconfirmed slot B")
    assert len(lines) == 6


def test_a_pending_slot_says_it_installs():
    a, b = (header(version=3), SIG_A), (header(version=4), SIG_B)
    record = meta.decode(meta.encode(1, A, B, NONE))
    lines = state(record, a, [a, b])
    assert lines[3] == "  Pending:           B (version 0.0.4), to be installed"
    assert lines[5] == ("  Boot stage 2 now:  installs slot B (version 0.0.4) "
                        "and puts it on trial")


def test_a_build_flashed_directly_is_not_from_a_slot():
    a, b = (header(version=3), SIG_A), (header(version=4), SIG_B)
    lines = state(None, (header(version=5), bytes(64)), [a, b])
    assert lines[1] == ("  Running:           version 0.0.5, not from a "
                        "slot (flashed straight to internal flash)")
    assert lines[2] == ("  Metadata:          no valid record, so no slot "
                        "is in use")
    assert lines[-1] == ("  If it's refused:   stops with the LEDs "
                         "alternating: there is no good slot")


def test_erased_internal_flash_has_no_image():
    lines = state(None, (b"\xff" * 20, b""), [(b"\xff" * 20, b"")] * 2)
    assert lines[1] == "  Running:           no valid image in internal flash"


def test_the_images_show_internal_flash_and_each_slots_role():
    a, b = header(version=3), header(version=4)
    record = meta.decode(meta.encode(2, A, NONE, B))
    assert meta.state_images(
        b, [a, b], (meta.INTERNAL_ADDRESS, *meta.SLOT_ADDRESSES), record,
        B) == [
        "Images",
        "  Image           At          Version   Build          Image size   "
        "Role",
        "  -----           --          -------   -----          ----------   "
        "----",
        "  Internal flash  0x08040000  0.0.4     3f2a9c1        133,904 B    "
        "running, copy of QSPI Slot B",
        "  QSPI Slot A     0x90000000  0.0.3     3f2a9c1        133,904 B    "
        "good",
        "  QSPI Slot B     0x90100000  0.0.4     3f2a9c1        133,904 B    "
        "on trial, in internal flash",
    ]


def test_an_image_not_from_a_slot_says_so():
    lines = meta.state_images(
        header(version=5), [b"\xff" * 44, header(version=4, fmt=1)],
        (meta.INTERNAL_ADDRESS, *meta.SLOT_ADDRESSES), None, NONE)
    assert lines[3].endswith("running, not from a slot")
    assert lines[4] == "  QSPI Slot A     0x90000000  erased"
    assert lines[5] == ("  QSPI Slot B     0x90100000  0.0.4     none    "
                        "       133,904 B")


def test_the_images_with_signatures_checked():
    a, b = header(version=3), header(version=4)
    lines = meta.state_images(
        b, [a, b], (meta.INTERNAL_ADDRESS, *meta.SLOT_ADDRESSES), None, B,
        [["boot_test.pub"], [], ["boot_test.pub"]])
    assert lines[0] == "Images (signatures checked against keys/)"
    assert lines[3] == ("  Internal flash  0x08040000  0.0.4     3f2a9c1   "
                        "     133,904 B    valid: boot_test.pub            "
                        " running, copy of QSPI Slot B")
    assert "not valid with any key in keys/" in lines[4]


def counter_sector(*versions):
    words = [~version & 0xFFFFFFFF for version in versions]
    words += [0xFFFFFFFF] * (8 - len(words))
    return struct.pack(f"<{len(words)}I", *words)


def test_the_counter_is_the_highest_version_written():
    # As tests/unit/test_boot_counter.c: inverted records, erased reads 0
    assert meta.counter_value(counter_sector()) == 0
    assert meta.counter_value(counter_sector(1, 2, 3, 4)) == 4
    assert meta.counter_value(counter_sector(2, 7, 5)) == 7


def test_the_board_state_gives_the_counter():
    a, b = (header(version=3), SIG_A), (header(version=4), SIG_B)
    record = meta.decode(meta.encode(3, B, NONE, NONE))
    lines = meta.board_state(record, b[0], B, [a[0], b[0]], counter=4)
    assert lines[2] == ("  Version counter:   0.0.4, the lowest version "
                        "boot stage 2 accepts")


def test_sig_offset_prints_where_the_signature_is(tmp_path, capsys):
    path = tmp_path / "head.bin"
    path.write_bytes(header(program_size=1000))
    assert meta.main(["sig-offset", str(path)]) == 0
    assert capsys.readouterr().out == f"{512 + 1000:X}\n"
    path.write_bytes(b"\xff" * 20)
    assert meta.main(["sig-offset", str(path)]) == 0
    assert capsys.readouterr().out == ""
