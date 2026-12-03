"""The UDP socket to the STM32, and the sequence counts of the TCs sent on it.

Only the daemon creates a Link, so only one process ever owns the port.
"""
from __future__ import annotations

import logging
import socket

from . import packets

# Must match app/inc/link.h
STM32_IP = "10.1.1.123"
UDP_PORT = 5005

# Larger than any valid TM, so an oversized datagram arrives whole and fails
# the length check instead of being cut to a valid length
RX_BUF_SIZE = 64

log = logging.getLogger(__name__)


class Link:
    def __init__(self, stm32_ip: str = STM32_IP, port: int = UDP_PORT,
                 local_port: int | None = None):
        """local_port defaults to port: the same port on both ends."""
        self.stm32 = (stm32_ip, port)
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind(("", port if local_port is None else local_port))
        self._seq_set_outputs = packets.SeqCounter()
        self._seq_keepalive = packets.SeqCounter()
        self.discarded = 0

    def close(self) -> None:
        self.sock.close()

    def send_set_outputs(self, mask: int, value: int) -> int:
        """Sends Set outputs and returns its sequence count, to match the
        acknowledgement to."""
        seq = self._seq_set_outputs.take()
        self.sock.sendto(packets.encode_set_outputs(seq, mask, value),
                         self.stm32)
        return seq

    def send_keepalive(self) -> None:
        self.sock.sendto(packets.encode_keepalive(self._seq_keepalive.take()),
                         self.stm32)

    def receive(self, timeout_s: float) -> packets.Status | packets.CmdAck | None:
        """Waits up to timeout_s for one datagram. Returns the TM packet, or
        None on a timeout or a datagram that failed a check."""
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
            return packets.decode_tm(data)
        except packets.Discard as e:
            self._discard(str(e))
            return None

    def _discard(self, reason: str) -> None:
        self.discarded += 1
        log.warning("Discarded TM %d: %s", self.discarded, reason)
