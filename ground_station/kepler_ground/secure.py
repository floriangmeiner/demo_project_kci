"""Secured packets: documentation/link_security.md#secured-packets.

The Python twin of app/src/link_secure.c. No I/O.

    wire:  primary header | sequence number | encrypted data | tag
           6 bytes          8 bytes            (as plain)       16 bytes
           '--- associated data ---------'

Each direction has its own key and its own 64-bit sequence number, which is
also the nonce: 4 zero bytes, then the number, big-endian.
"""
from __future__ import annotations

import struct

from cryptography.exceptions import InvalidTag
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305

from .packets import PRIMARY_LEN

SEQ_LEN = 8
TAG_LEN = 16
OVERHEAD = SEQ_LEN + TAG_LEN
MIN_LEN = PRIMARY_LEN + 1 + OVERHEAD
AAD_LEN = PRIMARY_LEN + SEQ_LEN
SEQ_LIMIT = 2**64 - 1   # never sent: the session ends first


class TooShort(Exception):
    """No room for a security header, data and a tag."""


class BadTag(Exception):
    """Forged, corrupted, or under another key."""


class Replay(Exception):
    """Authentic, but its number isn't above the last one accepted."""


class SeqExhausted(Exception):
    """The sender has used every sequence number: end the session."""


def _with_data_len(header: bytes, total_len: int) -> bytes:
    return header[:4] + struct.pack(">H", total_len - PRIMARY_LEN - 1)


def _nonce(seq_bytes: bytes) -> bytes:
    return bytes(4) + seq_bytes


class Sender:
    def __init__(self, key: bytes) -> None:
        self._aead = ChaCha20Poly1305(key)
        self.next_seq = 0

    def wrap(self, plain: bytes) -> bytes:
        if len(plain) < PRIMARY_LEN + 1:
            raise ValueError("not a packet")
        if self.next_seq >= SEQ_LIMIT:
            raise SeqExhausted()
        seq = struct.pack(">Q", self.next_seq)
        self.next_seq += 1
        aad = _with_data_len(plain[:PRIMARY_LEN],
                             len(plain) + OVERHEAD) + seq
        return aad + self._aead.encrypt(_nonce(seq), plain[PRIMARY_LEN:], aad)


class Receiver:
    def __init__(self, key: bytes) -> None:
        self._aead = ChaCha20Poly1305(key)
        self.last_seq: int | None = None

    def unwrap(self, wire: bytes) -> bytes:
        """The plain packet, from a secured one that has passed checks 1 to
        5. The tag is checked before the sequence number, so only an
        authentic packet can count as a replay."""
        if len(wire) < MIN_LEN:
            raise TooShort()
        aad = wire[:AAD_LEN]
        try:
            body = self._aead.decrypt(_nonce(aad[PRIMARY_LEN:]),
                                      wire[AAD_LEN:], aad)
        except InvalidTag:
            raise BadTag() from None
        (seq,) = struct.unpack(">Q", aad[PRIMARY_LEN:])
        if self.last_seq is not None and seq <= self.last_seq:
            raise Replay()
        self.last_seq = seq
        return _with_data_len(wire[:PRIMARY_LEN], PRIMARY_LEN + len(body)) \
            + body
