"""The UDP socket to the STM32, the sequence counts of the TCs sent on it,
and the session that secures them.

Only the daemon creates a Link, so only one process ever owns the port.
The handshake packets go in the clear; in a session, every other packet is
secured with secure.py. Without a session, nothing but Hello and Finish
can be sent, and only Hello replies are accepted. See
documentation/link_security.md.
"""
from __future__ import annotations

import logging
import socket

from . import handshake, packets, secure

# Must match app/inc/link.h
STM32_IP = "10.1.1.123"
UDP_PORT = 5005

# Larger than any valid TM, so an oversized datagram arrives whole and fails
# the length check instead of being cut to a valid length. The Hello reply,
# at 139 bytes, is the largest.
RX_BUF_SIZE = 256

log = logging.getLogger(__name__)


class NoSession(Exception):
    """A secured packet can't be sent before a handshake completes."""


class Link:
    def __init__(self, stm32_ip: str = STM32_IP, port: int = UDP_PORT,
                 local_port: int | None = None):
        """local_port defaults to port: the same port on both ends."""
        self.stm32 = (stm32_ip, port)
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("", port if local_port is None else local_port))
        self._seq_set_outputs = packets.SeqCounter()
        self._seq_keepalive = packets.SeqCounter()
        self._seq_hello = packets.SeqCounter()
        self._seq_finish = packets.SeqCounter()
        self._tx: secure.Sender | None = None     # tc_key
        self._rx: secure.Receiver | None = None   # tm_key
        self.discarded = 0
        self.bad_tags = 0
        self.replays = 0

    def close(self) -> None:
        self.sock.close()

    # --- Session -----------------------------------------------------------

    @property
    def has_session(self) -> bool:
        return self._tx is not None

    def start_session(self, keys: handshake.SessionKeys) -> None:
        """Replaces any current session. Each direction's sequence numbers
        start again at 0, under its new key."""
        self._tx = secure.Sender(keys.tc_key)
        self._rx = secure.Receiver(keys.tm_key)

    def end_session(self) -> None:
        self._tx = None
        self._rx = None

    # --- Sending -----------------------------------------------------------

    def send_hello(self, initiator: handshake.Initiator) -> None:
        self.sock.sendto(initiator.hello(self._seq_hello.take()), self.stm32)

    def send_finish(self, initiator: handshake.Initiator,
                    reply: packets.HelloReply) -> handshake.SessionKeys:
        """Checks the Hello reply, sends the Finish and returns the session
        keys. Raises HandshakeError, and sends nothing, if a check fails."""
        finish, keys = initiator.finish(reply, self._seq_finish.take())
        self.sock.sendto(finish, self.stm32)
        return keys

    def _send_secured(self, plain: bytes) -> None:
        if self._tx is None:
            raise NoSession("no session with the STM32")
        try:
            wire = self._tx.wrap(plain)
        except secure.SeqExhausted:
            self.end_session()
            raise NoSession("session ended: sequence numbers used up") \
                from None
        self.sock.sendto(wire, self.stm32)

    def send_set_outputs(self, mask: int, value: int) -> int:
        """Sends Set outputs and returns its sequence count, to match the
        acknowledgement to. Raises NoSession without a session."""
        if self._tx is None:
            raise NoSession("no session with the STM32")
        seq = self._seq_set_outputs.take()
        self._send_secured(packets.encode_set_outputs(seq, mask, value))
        return seq

    def send_keepalive(self) -> None:
        self._send_secured(
            packets.encode_keepalive(self._seq_keepalive.take()))

    # --- Receiving ---------------------------------------------------------

    def receive(self, timeout_s: float) -> packets.TM | None:
        """Waits up to timeout_s for one datagram. Returns the TM packet,
        decrypted if secured, or None on a timeout or a datagram that failed
        a check."""
        self.sock.settimeout(timeout_s)
        try:
            data, (ip, _) = self.sock.recvfrom(RX_BUF_SIZE)
        except TimeoutError:
            return None
        # Check 1: only the STM32's address
        if ip != self.stm32[0]:
            self._discard(f"datagram from {ip}")
            return None
        try:
            apid, _ = packets.check_tm_frame(data)
            if apid == packets.APID_HELLO_REPLY:
                return packets.decode_tm(data)
            if self._rx is None:
                self._discard(f"APID 0x{apid:03x} with no session")
                return None
            return packets.decode_tm(self._rx.unwrap(data))
        except packets.Discard as e:
            self._discard(str(e))
        except (secure.BadTag, secure.TooShort):
            # A plain packet in a session lands here too: not secured, so
            # not authentic
            self.bad_tags += 1
            log.warning("TM APID 0x%03x failed its tag: %d so far", apid,
                        self.bad_tags)
        except secure.Replay:
            self.replays += 1
            log.warning("Replayed TM APID 0x%03x refused: %d so far", apid,
                        self.replays)
        return None

    def _discard(self, reason: str) -> None:
        self.discarded += 1
        log.warning("Discarded TM %d: %s", self.discarded, reason)
