"""kepler_ground.packets against the shared test vectors.

tests/vectors/link_protocol.json is the file the C unit tests read too, so
the two ends of the link are checked against the same bytes.
"""
import json
from pathlib import Path

import pytest

from kepler_ground import packets
from kepler_ground.packets import (CmdAck, Discard, Result, Status,
                                   UpdateReport, UpdateState)

VECTORS = json.loads(
    (Path(__file__).resolve().parents[2] / "tests" / "vectors" /
     "link_protocol.json").read_text(encoding="utf-8"))


def by_name(section):
    return {v["name"]: v for v in VECTORS[section]}


TM = by_name("tm")
TC = by_name("tc")


def ids(section):
    return [v["name"] for v in VECTORS[section]]


# --- Shared vectors ----------------------------------------------------------

def test_status_vector_decodes():
    v = TM["status"]
    assert packets.decode_tm(bytes.fromhex(v["bytes"])) == Status(
        seq=v["seq"], uptime_ms=v["uptime_ms"], inputs=v["inputs"],
        outputs=v["outputs"], cmds_accepted=v["cmds_accepted"],
        cmds_rejected=v["cmds_rejected"], bad_tags=v["bad_tags"],
        replays=v["replays"], failed_handshakes=v["failed_handshakes"])


def test_cmd_ack_vector_decodes():
    v = TM["cmd_ack"]
    assert packets.decode_tm(bytes.fromhex(v["bytes"])) == CmdAck(
        seq=v["seq"], uptime_ms=v["uptime_ms"], tc_apid=v["tc_apid"],
        tc_seq=v["tc_seq"], result=Result(v["result"]))


def test_update_report_vector_decodes():
    v = TM["update_report"]
    assert packets.decode_tm(bytes.fromhex(v["bytes"])) == UpdateReport(
        seq=v["seq"], uptime_ms=v["uptime_ms"],
        state=UpdateState(v["state"]), slot=v["slot"],
        bytes_received=v["bytes_received"],
        sha512=bytes.fromhex(v["sha512"]))


def test_update_report_vector_hash_is_sha512_of_abc():
    import hashlib
    assert TM["update_report"]["sha512"] == hashlib.sha512(b"abc").hexdigest()


@pytest.mark.parametrize("name", ["update", "update_whole_slot"])
def test_update_encodes_to_vector(name):
    v = TC[name]
    assert (packets.encode_update(v["seq"], v["length"]) ==
            bytes.fromhex(v["bytes"]))


def test_install_encodes_to_vector():
    v = TC["install"]
    assert (packets.encode_install(v["seq"], v["slot"]) ==
            bytes.fromhex(v["bytes"]))


@pytest.mark.parametrize("length", [0, packets.UPDATE_MAX_BYTES + 1])
def test_update_refuses_length_out_of_range(length):
    with pytest.raises(ValueError):
        packets.encode_update(0, length)


def test_install_refuses_unknown_slot():
    with pytest.raises(ValueError):
        packets.encode_install(0, 2)


def test_slots_report_vector_decodes():
    v = TM["slots_report"]
    r = packets.decode_tm(bytes.fromhex(v["bytes"]))
    assert isinstance(r, packets.SlotsReport)
    assert (r.seq, r.uptime_ms, r.counter) == (v["seq"], v["uptime_ms"],
                                               v["counter"])
    assert (r.running, r.good, r.pending, r.trial) == (
        v["running"], v["good"], v["pending"], v["trial"])
    for img, want in zip((r.internal, r.slot_a, r.slot_b), v["images"]):
        assert img == packets.Image(packets.ImageKind(want["kind"]),
                                    want["dirty"], want["version"],
                                    want["size"],
                                    bytes.fromhex(want["commit"]))


def test_slots_encodes_to_vector():
    v = TC["slots"]
    assert packets.encode_slots(v["seq"]) == bytes.fromhex(v["bytes"])


def test_set_outputs_encodes_to_vector():
    v = TC["set_outputs"]
    assert (packets.encode_set_outputs(v["seq"], v["mask"], v["value"]) ==
            bytes.fromhex(v["bytes"]))


def test_keepalive_encodes_to_vector():
    v = TC["keepalive"]
    assert packets.encode_keepalive(v["seq"]) == bytes.fromhex(v["bytes"])


@pytest.mark.parametrize("v", VECTORS["ground_discard"],
                         ids=ids("ground_discard"))
def test_ground_discards(v):
    with pytest.raises(Discard) as e:
        packets.decode_tm(bytes.fromhex(v["bytes"]))
    assert e.value.check == v["check"]


# --- Edge cases only the ground's code has -----------------------------------

STATUS = bytes.fromhex(TM["status"]["bytes"])
CMD_ACK = bytes.fromhex(TM["cmd_ack"]["bytes"])


def with_byte(data: bytes, index: int, value: int) -> bytes:
    b = bytearray(data)
    b[index] = value
    return bytes(b)


@pytest.mark.parametrize("data, check", [
    (b"", 2),
    (STATUS[:6], 2),
    (with_byte(STATUS, 0, 0x28), 3),        # version 1
    (with_byte(STATUS, 2, 0x40), 3),        # first segment
    (STATUS + b"\x00", 4),                  # trailing byte
    (with_byte(STATUS, 0, 0x00), 5),        # TM without secondary header
    (with_byte(STATUS, 10, 0x41), 8),       # reserved input bit
    (with_byte(STATUS, 11, 0x82), 8),       # reserved output bit
    (with_byte(CMD_ACK, 10, 0x08), 8),      # TC APID above 11 bits
    (with_byte(CMD_ACK, 12, 0x40), 8),      # TC seq above 14 bits
    (with_byte(CMD_ACK, 14, 5), 8),         # unknown Result
])
def test_bad_tm_is_discarded(data, check):
    with pytest.raises(Discard) as e:
        packets.decode_tm(data)
    assert e.value.check == check


def test_rejected_ack_decodes():
    ack = packets.decode_tm(with_byte(CMD_ACK, 14, 3))
    assert ack.result is Result.BAD_VALUE


def test_refused_ack_decodes():
    ack = packets.decode_tm(with_byte(CMD_ACK, 14, 4))
    assert ack.result is Result.REFUSED


def test_sequence_count_uses_low_14_bits():
    v = TC["keepalive"]
    assert (packets.encode_keepalive(0x4000 + v["seq"]) ==
            bytes.fromhex(v["bytes"]))


def test_seq_counter_wraps():
    c = packets.SeqCounter()
    c._next = packets.SEQ_MASK
    assert [c.take(), c.take()] == [0x3FFF, 0]


def test_set_outputs_refuses_reserved_bits():
    with pytest.raises(ValueError):
        packets.encode_set_outputs(0, 0x40, 0)
    with pytest.raises(ValueError):
        packets.encode_set_outputs(0, 0x01, 0x81)


def test_all_six_outputs_encode():
    assert packets.encode_set_outputs(0, 0x3F, 0x2A)[-2:] == b"\x3f\x2a"


@pytest.mark.parametrize("n, bit", [(1, 0x01), (3, 0x04), (6, 0x20)])
def test_io_bit(n, bit):
    assert packets.io_bit(n) == bit


@pytest.mark.parametrize("n", [0, 7])
def test_io_bit_range(n):
    with pytest.raises(ValueError):
        packets.io_bit(n)
