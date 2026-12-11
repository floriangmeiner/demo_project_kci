#!/usr/bin/env python3
"""Writes tests/vectors/link_handshake.json: one complete handshake with
fixed keys, and secured packets under the keys it gives, which the C and
Python tests must both reproduce.

    uv run --project ground_station python tests/vectors/gen_handshake_vectors.py

Run by hand, from the repo root, when the handshake changes; the JSON is
committed. Every key is a published test key, so the file holds no secret:

    device identity    RFC 8032 section 7.1, TEST 1
    ground identity    RFC 8032 section 7.1, TEST 2
    ground ephemeral   RFC 7748 section 6.1, Alice's private key
    device ephemeral   RFC 7748 section 6.1, Bob's private key

Ed25519 signatures are deterministic, so with fixed ephemeral keys every
byte is fixed. These vectors come from the ground station's
kepler_ground/handshake.py, not from a published source: they show that
the C and the Python code agree, and catch either one changing. The
intermediate values (shared, th2, prk and so on) are there to show where
two implementations part ways.
"""
import json
import struct
from pathlib import Path

from cryptography.hazmat.primitives.asymmetric.ed25519 import (
    Ed25519PrivateKey,
)
from cryptography.hazmat.primitives.asymmetric.x25519 import X25519PrivateKey

from kepler_ground import handshake as hs
from kepler_ground import packets
from kepler_ground import secure

ROOT = Path(__file__).resolve().parents[2]
OUT = ROOT / "tests" / "vectors" / "link_handshake.json"

DEVICE_SEED = "9d61b19deffd5a60ba844af492ec2cc44449c5697b326919703bac031cae7f60"
GROUND_SEED = "4ccd089b28ff96da9db6c346ec114e0f5b8a319f35aba624da8cf6ed4fb8a6fb"
GROUND_EPH = "77076d0a7318a57d3c16c17251b26645df4c2f87ebc0992ab177fba51db92c2a"
DEVICE_EPH = "5dab087e624a8a4b79e17f8b83800ee66f3bb1292618b6fd1c2f8b27ff88e0eb"

HELLO_SEQ = 5
REPLY_SEQ = 0
FINISH_SEQ = 6
UPTIME_MS = 12345


def main() -> None:
    device = Ed25519PrivateKey.from_private_bytes(bytes.fromhex(DEVICE_SEED))
    ground = Ed25519PrivateKey.from_private_bytes(bytes.fromhex(GROUND_SEED))
    g_eph = X25519PrivateKey.from_private_bytes(bytes.fromhex(GROUND_EPH))
    d_eph = X25519PrivateKey.from_private_bytes(bytes.fromhex(DEVICE_EPH))

    ini = hs.Initiator(ground, device.public_key(), g_eph)
    resp = hs.Responder(device, ground.public_key())
    hello = ini.hello(HELLO_SEQ)
    reply = resp.reply(hello, REPLY_SEQ, UPTIME_MS, d_eph)
    finish, keys = ini.finish(packets.decode_tm(reply), FINISH_SEQ)
    assert resp.finish(finish) == keys

    # The intermediate values, computed again for the file
    shared = d_eph.exchange(g_eph.public_key())
    early = hs.early_secrets(hello, reply[:hs.REPLY_HEAD_LEN], shared)
    th3 = hs.transcript_hash(hello, reply)

    vector = {
        "source": "kepler_ground/handshake.py, with RFC 8032 and RFC 7748 "
                  "test keys",
        "device_seed": DEVICE_SEED,
        "device_public": hs.raw_public(device).hex(),
        "ground_seed": GROUND_SEED,
        "ground_public": hs.raw_public(ground).hex(),
        "ground_eph_secret": GROUND_EPH,
        "device_eph_secret": DEVICE_EPH,
        "hello": hello.hex(),
        "shared": shared.hex(),
        "th2": early.th2.hex(),
        "prk": early.prk.hex(),
        "dev_fin": early.dev_fin.hex(),
        "gnd_fin": early.gnd_fin.hex(),
        "reply": reply.hex(),
        "th3": th3.hex(),
        "tm_key": keys.tm_key.hex(),
        "tc_key": keys.tc_key.hex(),
        "finish": finish.hex(),
        "hello_seq": HELLO_SEQ,
        "reply_seq": REPLY_SEQ,
        "finish_seq": FINISH_SEQ,
        "uptime_ms": UPTIME_MS,
    }
    # Secured packets, each sent with the given sequence number. Plain ChaCha20
    # is deterministic, so these are fixed bytes too. The last number is
    # above 2^32, so all eight of its bytes count.
    tm, tc = keys.tm_key, keys.tc_key
    secured = []
    for source, key, seq, plain in [
        ("Status, STM32 to ground, tm_key", tm, 0,
         packets.tm_headers(packets.APID_STATUS, 1, packets.STATUS_LEN,
                            12845) + bytes((0x04, 0x02)) +
         struct.pack(">HHHHH", 3, 1, 2, 1, 0)),
        ("Command acknowledgement, STM32 to ground, tm_key", tm, 1,
         packets.tm_headers(packets.APID_CMD_ACK, 0, packets.CMD_ACK_LEN,
                            12900) +
         struct.pack(">HHB", packets.APID_SET_OUTPUTS, 0, 0)),
        ("Set outputs, ground to STM32, tc_key", tc, 0,
         packets.encode_set_outputs(0, 0x05, 0x01)),
        ("Keep-alive, ground to STM32, tc_key", tc, 2**40 + 5,
         packets.encode_keepalive(7)),
    ]:
        sender = secure.Sender(key)
        sender.next_seq = seq
        secured.append({"source": source, "key": key.hex(), "seq": seq,
                        "plain": plain.hex(),
                        "wire": sender.wrap(plain).hex()})

    doc = {
        "_about": [
            "One complete link handshake with fixed keys; see",
            "documentation/link_security.md#handshake. Generated by",
            "gen_handshake_vectors.py, which says where each key comes",
            "from. Not a published vector: the C and Python tests must",
            "both reproduce it. Hex strings are bytes; the rest are",
            "integers. secured: packets under the handshake's keys.",
        ],
        "handshake": vector,
        "secured": secured,
    }
    OUT.write_text(json.dumps(doc, indent=2) + "\n", encoding="utf-8")
    print(f"wrote {OUT.relative_to(ROOT)}")


if __name__ == "__main__":
    main()
