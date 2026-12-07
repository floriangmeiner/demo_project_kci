"""kepler_ground/handshake.py against tests/vectors/link_handshake.json, the
handshake the C tests check app/src/link_handshake.c against too.

The vector is made by this same code (see gen_handshake_vectors.py), so
these tests catch it changing; the C tests catch the two disagreeing. The
negative tests are the link attacks: a flipped bit, a reply to another
Hello, and a man in the middle with their own keys.
"""
import json
from pathlib import Path

import pytest
from cryptography.hazmat.primitives.asymmetric.ed25519 import (
    Ed25519PrivateKey,
)
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey

from kepler_ground import handshake as hs
from kepler_ground import packets

V = json.loads(
    (Path(__file__).resolve().parents[2] / "tests" / "vectors" /
     "link_handshake.json").read_text(encoding="utf-8"))["handshake"]


def b(name: str) -> bytes:
    return bytes.fromhex(V[name])


def ed(name: str) -> Ed25519PrivateKey:
    return Ed25519PrivateKey.from_private_bytes(b(name))


def x(name: str) -> X25519PrivateKey:
    return X25519PrivateKey.from_private_bytes(b(name))


def initiator() -> hs.Initiator:
    ini = hs.Initiator(ed("ground_seed"), ed("device_seed").public_key(),
                       x("ground_eph_secret"))
    ini.hello(V["hello_seq"])
    return ini


def responder() -> hs.Responder:
    r = hs.Responder(ed("device_seed"), ed("ground_seed").public_key())
    r.reply(b("hello"), V["reply_seq"], V["uptime_ms"],
            x("device_eph_secret"))
    return r


def flipped(data: bytes, bit: int) -> bytes:
    out = bytearray(data)
    out[bit // 8] ^= 1 << (bit % 8)
    return bytes(out)


# --- The vector --------------------------------------------------------------

def test_public_keys_match_the_seeds():
    assert hs.raw_public(ed("device_seed")) == b("device_public")
    assert hs.raw_public(ed("ground_seed")) == b("ground_public")


def test_sizes():
    assert len(b("hello")) == packets.HELLO_LEN
    assert len(b("reply")) == packets.HELLO_REPLY_LEN
    assert len(b("finish")) == packets.FINISH_LEN


def test_hello_matches():
    ini = hs.Initiator(ed("ground_seed"), ed("device_seed").public_key(),
                       x("ground_eph_secret"))
    assert ini.hello(V["hello_seq"]) == b("hello")


def test_shared_secret_is_rfc7748s():
    # The ephemeral keys are RFC 7748 section 6.1's, so this one value is
    # published, not just generated
    assert b("shared") == bytes.fromhex(
        "4a5d9d5ba4ce2de1728e3bf480350f25e07e21c947d19e3376f09b3c1e161742")


def test_key_schedule_matches():
    early = hs.early_secrets(b("hello"), b("reply")[:hs.REPLY_HEAD_LEN],
                             b("shared"))
    assert early.th2 == b("th2")
    assert early.prk == b("prk")
    assert early.dev_fin == b("dev_fin")
    assert early.gnd_fin == b("gnd_fin")
    assert hs.transcript_hash(b("hello"), b("reply")) == b("th3")
    keys = hs.traffic_keys(b("prk"), b("th3"))
    assert (keys.tm_key, keys.tc_key) == (b("tm_key"), b("tc_key"))


def test_reply_matches():
    r = hs.Responder(ed("device_seed"), ed("ground_seed").public_key())
    assert r.reply(b("hello"), V["reply_seq"], V["uptime_ms"],
                   x("device_eph_secret")) == b("reply")


def test_reply_decodes():
    reply = packets.decode_tm(b("reply"))
    assert isinstance(reply, packets.HelloReply)
    assert (reply.seq, reply.uptime_ms, reply.alg) == \
        (V["reply_seq"], V["uptime_ms"], hs.ALG_ED25519)
    assert reply.raw == b("reply")


def test_finish_and_keys_match():
    finish, keys = initiator().finish(packets.decode_tm(b("reply")),
                                      V["finish_seq"])
    assert finish == b("finish")
    assert (keys.tm_key, keys.tc_key) == (b("tm_key"), b("tc_key"))


def test_responder_accepts_the_finish():
    keys = responder().finish(b("finish"))
    assert (keys.tm_key, keys.tc_key) == (b("tm_key"), b("tc_key"))


def test_fresh_handshakes_agree_and_differ():
    device, ground = Ed25519PrivateKey.generate(), Ed25519PrivateKey.generate()
    results = []
    for _ in range(2):
        ini = hs.Initiator(ground, device.public_key())
        r = hs.Responder(device, ground.public_key())
        reply = r.reply(ini.hello(0), 0, 0)
        finish, keys = ini.finish(packets.decode_tm(reply), 1)
        assert r.finish(finish) == keys
        results.append(keys)
    assert results[0] != results[1]      # new ephemeral keys, new session keys
    assert results[0].tm_key != results[0].tc_key


# --- Attacks on the Hello reply ----------------------------------------------

def test_ground_rejects_any_flipped_bit_in_the_reply():
    ini = initiator()
    for bit in range(packets.HELLO_REPLY_LEN * 8):
        bad = flipped(b("reply"), bit)
        with pytest.raises((hs.HandshakeError, packets.Discard)):
            ini.finish(packets.decode_tm(bad), V["finish_seq"])


def test_ground_rejects_another_signature_algorithm():
    # Checked before the MAC, which would fail too, so the reason says
    # which: in Slice 8 an ECDSA reply to an Ed25519-only daemon
    reply = bytearray(b("reply"))
    reply[10] = hs.ALG_P256
    with pytest.raises(hs.HandshakeError, match="algorithm"):
        initiator().finish(packets.decode_tm(bytes(reply)), 1)


def test_ground_rejects_a_reply_to_another_hello():
    # Another Hello, with another ephemeral key, gets the recorded reply
    ini = hs.Initiator(ed("ground_seed"), ed("device_seed").public_key())
    ini.hello(V["hello_seq"])
    with pytest.raises(hs.HandshakeError, match="MAC"):
        ini.finish(packets.decode_tm(b("reply")), V["finish_seq"])


def test_ground_rejects_a_man_in_the_middle():
    # The attacker answers the Hello with their own identity key: the MAC
    # is right, because they did the key exchange, but the signature isn't
    # the STM32's
    mitm = hs.Responder(Ed25519PrivateKey.generate(),
                        ed("ground_seed").public_key())
    ini = hs.Initiator(ed("ground_seed"), ed("device_seed").public_key())
    reply = mitm.reply(ini.hello(0), 0, 0)
    with pytest.raises(hs.HandshakeError, match="device signature"):
        ini.finish(packets.decode_tm(reply), 1)


def test_ground_rejects_a_low_order_key():
    reply = bytearray(b("reply"))
    reply[11:43] = bytes(32)
    with pytest.raises(hs.HandshakeError, match="low-order"):
        initiator().finish(packets.decode_tm(bytes(reply)), 1)


def test_ground_rejects_a_reply_before_its_hello():
    ini = hs.Initiator(ed("ground_seed"), ed("device_seed").public_key())
    with pytest.raises(hs.HandshakeError):
        ini.finish(packets.decode_tm(b("reply")), 1)


# --- Attacks on the Finish ---------------------------------------------------

def test_stm32_rejects_any_flipped_bit_in_the_finish():
    for bit in range(packets.PRIMARY_LEN * 8, packets.FINISH_LEN * 8):
        with pytest.raises(hs.HandshakeError):
            responder().finish(flipped(b("finish"), bit))


def test_stm32_rejects_a_replayed_finish():
    r = responder()
    r.finish(b("finish"))
    with pytest.raises(hs.HandshakeError, match="no Hello reply"):
        r.finish(b("finish"))


def test_stm32_rejects_a_finish_signed_by_another_key():
    r = hs.Responder(ed("device_seed"), ed("ground_seed").public_key())
    ini = hs.Initiator(Ed25519PrivateKey.generate(),
                       ed("device_seed").public_key())
    reply = r.reply(ini.hello(0), 0, 0)
    finish, _ = ini.finish(packets.decode_tm(reply), 1)
    with pytest.raises(hs.HandshakeError, match="ground signature"):
        r.finish(finish)
