"""tools/keys/gen_key_header.py, which carries the link's keys into the
firmware. The main thing it must get right: no device seed in the header
unless asked for, so a LINK_TEST_KEY=0 build can't contain it.
"""
import stat
import subprocess
import sys
from pathlib import Path

import pytest

SCRIPT = (Path(__file__).resolve().parents[2] / "tools" / "keys" /
          "gen_key_header.py")

SEED = bytes(range(32))
GROUND_PUB = bytes(range(0x80, 0xa0))


def c_bytes(data: bytes) -> list[str]:
    return [f"0x{b:02x}" for b in data]


def run(keys: Path, out: Path, *args: str) -> subprocess.CompletedProcess:
    return subprocess.run(
        [sys.executable, str(SCRIPT), str(keys), str(out), *args],
        capture_output=True, text=True)


@pytest.fixture
def keys(tmp_path):
    d = tmp_path / "keys"
    d.mkdir()
    (d / "device_test.seed").write_bytes(SEED)
    (d / "ground.pub").write_bytes(GROUND_PUB)
    return d


def test_with_test_key_holds_both_keys(keys, tmp_path):
    out = tmp_path / "gen" / "link_keys.h"
    assert run(keys, out, "--device-test-key").returncode == 0
    text = out.read_text()
    assert "LINK_HAS_DEVICE_TEST_SEED" in text
    assert ", ".join(c_bytes(SEED[:8])) in text
    assert ", ".join(c_bytes(GROUND_PUB[:8])) in text


def test_without_test_key_holds_no_seed(keys, tmp_path):
    out = tmp_path / "link_keys.h"
    assert run(keys, out).returncode == 0
    text = out.read_text()
    assert "SEED" not in text
    assert ", ".join(c_bytes(SEED[:8])) not in text
    assert ", ".join(c_bytes(GROUND_PUB[:8])) in text


def test_header_is_readable_by_owner_only(keys, tmp_path):
    out = tmp_path / "link_keys.h"
    out.write_text("old")
    out.chmod(0o644)
    assert run(keys, out, "--device-test-key").returncode == 0
    assert stat.S_IMODE(out.stat().st_mode) == 0o600


@pytest.mark.parametrize("name", ["ground.pub", "device_test.seed"])
def test_missing_or_short_key_stops_it(keys, tmp_path, name):
    out = tmp_path / "link_keys.h"
    (keys / name).unlink()
    r = run(keys, out, "--device-test-key")
    assert r.returncode != 0
    assert "make keys" in r.stderr
    (keys / name).write_bytes(bytes(31))
    r = run(keys, out, "--device-test-key")
    assert r.returncode != 0
    assert "expected 32" in r.stderr
