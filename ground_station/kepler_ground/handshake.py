"""The link handshake: documentation/link_security.md#handshake.

Initiator is the ground station's side. Responder is the STM32's, the twin
of app/src/link_handshake.c; the ground station never runs it, but the test
vectors and the tests that play the STM32 do. No I/O: the caller sends and
receives the packets.

    ini = Initiator(ground_key, device_public)
    hello = ini.hello(seq)                     -> send
    finish, keys = ini.finish(reply, seq)      -> send, then the session
                                                  starts with keys

The key schedule, with || for concatenation and H for SHA-512:

    TH2     = H(C || Hello || Hello reply up to its ephemeral key)
    TH3     = H(C || Hello || whole Hello reply)
    PRK     = HMAC-SHA-512(key = TH2, message = shared)
    dev_fin = Expand(PRK, "device finished")
    gnd_fin = Expand(PRK, "ground finished")
    tm_key  = Expand(PRK, "tm key" || TH3)
    tc_key  = Expand(PRK, "tc key" || TH3)
"""
from __future__ import annotations

import hashlib
import hmac
from dataclasses import dataclass

from cryptography.exceptions import InvalidSignature
from cryptography.hazmat.primitives import hashes
from cryptography.hazmat.primitives.asymmetric.ed25519 import (
    Ed25519PrivateKey,
    Ed25519PublicKey,
)
from cryptography.hazmat.primitives.asymmetric.x25519 import (
    X25519PrivateKey,
    X25519PublicKey,
)
from cryptography.hazmat.primitives.kdf.hkdf import HKDFExpand
from cryptography.hazmat.primitives.serialization import Encoding, PublicFormat

from . import packets
from .packets import KEY_LEN, MAC_LEN

CONTEXT = b"kepler-link v1"
SUITE_1 = 1
ALG_ED25519 = 1      # Slice 3: the software test key
ALG_P256 = 2         # Slice 8: the ATECC608B

# The Hello reply up to and including its ephemeral key: what TH2 covers
REPLY_HEAD_LEN = packets.PRIMARY_LEN + packets.SECONDARY_LEN + 1 + KEY_LEN


class HandshakeError(Exception):
    """The other side's handshake packet failed a check."""


@dataclass(frozen=True)
class SessionKeys:
    tm_key: bytes   # STM32 to ground
    tc_key: bytes   # ground to STM32


@dataclass(frozen=True)
class EarlySecrets:
    """What the key schedule gives before the Hello reply is complete."""
    th2: bytes
    prk: bytes
    dev_fin: bytes
    gnd_fin: bytes


# --- The key schedule, shared by both sides ----------------------------------

def transcript_hash(hello: bytes, reply_part: bytes) -> bytes:
    return hashlib.sha512(CONTEXT + hello + reply_part).digest()


def _expand(prk: bytes, info: bytes) -> bytes:
    return HKDFExpand(hashes.SHA512(), KEY_LEN, info).derive(prk)


def early_secrets(hello: bytes, reply_head: bytes,
                  shared: bytes) -> EarlySecrets:
    th2 = transcript_hash(hello, reply_head)
    prk = hmac.new(th2, shared, hashlib.sha512).digest()
    return EarlySecrets(th2, prk, _expand(prk, b"device finished"),
                        _expand(prk, b"ground finished"))


def traffic_keys(prk: bytes, th3: bytes) -> SessionKeys:
    return SessionKeys(_expand(prk, b"tm key" + th3),
                       _expand(prk, b"tc key" + th3))


def finished_mac(key: bytes, th: bytes) -> bytes:
    return hmac.new(key, th, hashlib.sha512).digest()[:MAC_LEN]


def raw_public(key: X25519PrivateKey | Ed25519PrivateKey) -> bytes:
    return key.public_key().public_bytes(Encoding.Raw, PublicFormat.Raw)


def _exchange(secret: X25519PrivateKey, public: bytes) -> bytes:
    try:
        return secret.exchange(X25519PublicKey.from_public_bytes(public))
    except ValueError:
        # cryptography refuses an all-zero result: a low-order public key
        # (RFC 7748, section 6.1)
        raise HandshakeError("low-order ephemeral key") from None


# --- Ground station ----------------------------------------------------------

class Initiator:
    """One handshake attempt by the ground station. Make a new one for each
    Hello, so each gets a new ephemeral key."""

    def __init__(self, ground_key: Ed25519PrivateKey,
                 device_public: Ed25519PublicKey,
                 ephemeral: X25519PrivateKey | None = None) -> None:
        self._ground_key = ground_key
        self._device_public = device_public
        self._eph = ephemeral or X25519PrivateKey.generate()
        self._hello: bytes | None = None

    def hello(self, seq: int) -> bytes:
        self._hello = packets.encode_hello(seq, SUITE_1,
                                           raw_public(self._eph))
        return self._hello

    def finish(self, reply: packets.HelloReply,
               seq: int) -> tuple[bytes, SessionKeys]:
        """Checks the Hello reply and returns the Finish to send and the
        session keys. Raises HandshakeError if a check fails."""
        if self._hello is None:
            raise HandshakeError("no Hello sent")
        if reply.alg != ALG_ED25519:
            raise HandshakeError(f"signature algorithm {reply.alg}")
        shared = _exchange(self._eph, reply.ephemeral_key)
        early = early_secrets(self._hello, reply.raw[:REPLY_HEAD_LEN], shared)

        # The MAC covers the Hello too, so a reply to another Hello fails
        if not hmac.compare_digest(finished_mac(early.dev_fin, early.th2),
                                   reply.mac):
            raise HandshakeError("device Finished MAC")
        try:
            self._device_public.verify(reply.signature,
                                       b"device signature" + early.th2)
        except InvalidSignature:
            raise HandshakeError("device signature") from None

        th3 = transcript_hash(self._hello, reply.raw)
        sig = self._ground_key.sign(b"ground signature" + th3)
        finish = packets.encode_finish(seq, sig,
                                       finished_mac(early.gnd_fin, th3))
        return finish, traffic_keys(early.prk, th3)


# --- STM32, for the test vectors and tests -----------------------------------

class Responder:
    """The STM32's side, as app/src/link_handshake.c does it."""

    def __init__(self, device_key: Ed25519PrivateKey,
                 ground_public: Ed25519PublicKey) -> None:
        self._device_key = device_key
        self._ground_public = ground_public
        self._pending: tuple[bytes, bytes, SessionKeys] | None = None

    def reply(self, hello: bytes, seq: int, uptime_ms: int,
              ephemeral: X25519PrivateKey | None = None) -> bytes:
        # The whole primary header: TC, APID, unsegmented, Data length
        if (len(hello) != packets.HELLO_LEN or
                hello[:2] != bytes((0x10, packets.APID_HELLO)) or
                hello[2] & 0xC0 != 0xC0 or
                hello[4:6] != bytes((0, packets.HELLO_LEN - 7)) or
                hello[packets.PRIMARY_LEN] != SUITE_1):
            raise HandshakeError("not a suite 1 Hello")
        eph = ephemeral or X25519PrivateKey.generate()
        shared = _exchange(eph, hello[packets.PRIMARY_LEN + 1:])

        head = packets.tm_headers(packets.APID_HELLO_REPLY, seq,
                                  packets.HELLO_REPLY_LEN, uptime_ms)
        head += bytes((ALG_ED25519,)) + raw_public(eph)
        early = early_secrets(hello, head, shared)
        sig = self._device_key.sign(b"device signature" + early.th2)
        reply = head + sig + finished_mac(early.dev_fin, early.th2)

        th3 = transcript_hash(hello, reply)
        self._pending = (th3, early.gnd_fin, traffic_keys(early.prk, th3))
        return reply

    def finish(self, finish: bytes) -> SessionKeys:
        if self._pending is None:
            raise HandshakeError("no Hello reply waiting")
        th3, gnd_fin, keys = self._pending
        self._pending = None
        if len(finish) != packets.FINISH_LEN:
            raise HandshakeError("not a Finish")
        sig_end = packets.PRIMARY_LEN + packets.SIG_LEN
        if not hmac.compare_digest(finished_mac(gnd_fin, th3),
                                   finish[sig_end:]):
            raise HandshakeError("ground Finished MAC")
        try:
            self._ground_public.verify(finish[packets.PRIMARY_LEN:sig_end],
                                       b"ground signature" + th3)
        except InvalidSignature:
            raise HandshakeError("ground signature") from None
        return keys
