"""kepler_ground/secure.py against the "secured" vectors in
tests/vectors/link_handshake.json, which the C tests check
app/src/link_secure.c against too.
"""
import json
import struct
from pathlib import Path

import pytest

from kepler_ground import packets, secure

DOC = json.loads(
    (Path(__file__).resolve().parents[2] / "tests" / "vectors" /
     "link_handshake.json").read_text(encoding="utf-8"))
SECURED = DOC["secured"]
KEYS = DOC["handshake"]


def b(v: dict, name: str) -> bytes:
    return bytes.fromhex(v[name])


def ids():
    return [v["source"] for v in SECURED]


def flipped(data: bytes, bit: int) -> bytes:
    out = bytearray(data)
    out[bit // 8] ^= 1 << (bit % 8)
    return bytes(out)


def test_keys_are_the_handshakes():
    assert [v["key"] for v in SECURED] == \
        [KEYS["tm_key"]] * 2 + [KEYS["tc_key"]] * 2


@pytest.mark.parametrize("v", SECURED, ids=ids())
def test_wrap_matches(v):
    s = secure.Sender(b(v, "key"))
    s.next_seq = v["seq"]
    assert s.wrap(b(v, "plain")) == b(v, "wire")
    assert s.next_seq == v["seq"] + 1


@pytest.mark.parametrize("v", SECURED, ids=ids())
def test_unwrap_matches(v):
    r = secure.Receiver(b(v, "key"))
    assert r.unwrap(b(v, "wire")) == b(v, "plain")
    assert r.last_seq == v["seq"]


def test_secured_status_decodes():
    v = SECURED[0]
    plain = secure.Receiver(b(v, "key")).unwrap(b(v, "wire"))
    s = packets.decode_tm(plain)
    assert isinstance(s, packets.Status)
    assert (s.inputs, s.outputs, s.cmds_accepted) == (0x04, 0x02, 3)
    assert (s.bad_tags, s.replays, s.failed_handshakes) == (2, 1, 0)
    assert len(b(v, "wire")) == 46


def test_any_flipped_bit_is_a_bad_tag():
    v = SECURED[0]
    for bit in range(len(b(v, "wire")) * 8):
        r = secure.Receiver(b(v, "key"))
        with pytest.raises(secure.BadTag):
            r.unwrap(flipped(b(v, "wire"), bit))
        assert r.last_seq is None


def test_other_directions_key_is_a_bad_tag():
    with pytest.raises(secure.BadTag):
        secure.Receiver(b(SECURED[2], "key")).unwrap(b(SECURED[0], "wire"))


def test_plain_packet_is_refused():
    v = SECURED[0]
    r = secure.Receiver(b(v, "key"))
    with pytest.raises(secure.TooShort):
        r.unwrap(packets.encode_keepalive(0))
    with pytest.raises(secure.BadTag):
        r.unwrap(b(v, "plain") + bytes(secure.OVERHEAD))


def test_replay_and_reorder_are_refused():
    v = SECURED[0]
    s = secure.Sender(b(v, "key"))
    first, second = s.wrap(b(v, "plain")), s.wrap(b(v, "plain"))
    r = secure.Receiver(b(v, "key"))
    r.unwrap(second)
    with pytest.raises(secure.Replay):
        r.unwrap(second)
    with pytest.raises(secure.Replay):
        r.unwrap(first)


def test_gap_is_accepted():
    v = SECURED[3]                      # number 2^40 + 5
    r = secure.Receiver(b(v, "key"))
    r.last_seq = 3
    r.unwrap(b(v, "wire"))


def test_sequence_numbers_never_repeat():
    v = SECURED[2]
    s = secure.Sender(b(v, "key"))
    wires = [s.wrap(b(v, "plain")) for _ in range(1000)]
    seqs = [struct.unpack_from(">Q", w, 6)[0] for w in wires]
    assert seqs == list(range(1000))
    assert len({w[14:] for w in wires}) == 1000


def test_last_sequence_number_is_never_sent():
    v = SECURED[2]
    s = secure.Sender(b(v, "key"))
    s.next_seq = secure.SEQ_LIMIT - 1
    s.wrap(b(v, "plain"))
    with pytest.raises(secure.SeqExhausted):
        s.wrap(b(v, "plain"))
