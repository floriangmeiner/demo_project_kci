"""Link packets: the ground station's half of documentation/link_protocol.md.

Encodes the telecommands (TC) the ground station sends, and decodes and checks
the telemetry (TM) it receives. The Python twin of app/src/link_packet.c, with
no I/O, so it can be tested on its own against tests/vectors/.
"""
from __future__ import annotations

import enum
import struct
from dataclasses import dataclass

# APIDs (application process IDs)
APID_STATUS = 0x010       # TM
APID_SET_OUTPUTS = 0x020  # TC
APID_CMD_ACK = 0x021      # TM
APID_KEEPALIVE = 0x022    # TC
APID_UPDATE = 0x023       # TC
APID_UPDATE_REPORT = 0x024  # TM
APID_INSTALL = 0x025      # TC
APID_SLOTS = 0x026        # TC
APID_SLOTS_REPORT = 0x027  # TM
APID_HELLO = 0x030        # TC, handshake
APID_HELLO_REPLY = 0x031  # TM, handshake
APID_FINISH = 0x032       # TC, handshake

# Whole packet sizes, headers included
STATUS_LEN = 22
SET_OUTPUTS_LEN = 8
CMD_ACK_LEN = 15
KEEPALIVE_LEN = 7
UPDATE_LEN = 10
UPDATE_REPORT_LEN = 80
INSTALL_LEN = 7
SLOTS_LEN = 7
SLOTS_REPORT_LEN = 108
HELLO_LEN = 39
HELLO_REPLY_LEN = 139
FINISH_LEN = 102

# Handshake field sizes; see documentation/link_security.md#handshake
KEY_LEN = 32
SIG_LEN = 64
MAC_LEN = 32

# Update: the largest Length, the size of a QSPI slot
UPDATE_MAX_BYTES = 1048576
SHA512_LEN = 64
# Update report and Install
SLOT_A = 0
SLOT_B = 1
SLOT_NAMES = {SLOT_A: "A", SLOT_B: "B"}
# Slots report: no slot
SLOT_NONE = 0xFF
COMMIT_LEN = 20
IMAGE_LEN = 30

# Inputs, Outputs, Mask and Value: the CAN module's I/O 1 to 6, as bits 0x01
# to 0x20
IO_ALL = 0x3F
IO_COUNT = 6

PRIMARY_LEN = 6
SECONDARY_LEN = 4
TYPE_TM = 0
TYPE_TC = 1
SEQ_FLAGS_UNSEG = 3
APID_MASK = 0x07FF
SEQ_MASK = 0x3FFF


def io_bit(n: int) -> int:
    """The bit of input or output n, 1 to 6."""
    if not 1 <= n <= IO_COUNT:
        raise ValueError(f"I/O number {n} is not 1 to {IO_COUNT}")
    return 1 << (n - 1)


class Result(enum.IntEnum):
    """Result field of Command acknowledgement."""
    ACCEPTED = 0
    UNKNOWN_APID = 1
    BAD_LENGTH = 2
    BAD_VALUE = 3
    REFUSED = 4


class UpdateState(enum.IntEnum):
    """State field of Update report."""
    READY = 0
    RECEIVED = 1
    ERASE_FAILED = 2
    WRITE_FAILED = 3
    INCOMPLETE = 4
    TOO_LONG = 5
    TIMED_OUT = 6


@dataclass(frozen=True)
class Status:
    seq: int
    uptime_ms: int
    inputs: int
    outputs: int
    cmds_accepted: int
    cmds_rejected: int
    # Security counters since the STM32 booted, each stopping at 65535
    bad_tags: int
    replays: int
    failed_handshakes: int


@dataclass(frozen=True)
class CmdAck:
    seq: int
    uptime_ms: int
    tc_apid: int
    tc_seq: int
    result: Result


@dataclass(frozen=True)
class UpdateReport:
    seq: int
    uptime_ms: int
    state: UpdateState
    slot: int
    bytes_received: int
    sha512: bytes   # all zeros unless state is RECEIVED


class ImageKind(enum.IntEnum):
    """Kind field of an image in Slots report."""
    NONE = 0       # erased, or not a signed image
    FORMAT_1 = 1   # signed, no build ID
    BUILD_ID = 2   # signed, with a build ID


@dataclass(frozen=True)
class Image:
    kind: ImageKind
    dirty: bool
    version: int        # MAJOR << 24 | MINOR << 16 | PATCH
    program_size: int
    commit: bytes       # all zeros unless kind is BUILD_ID


@dataclass(frozen=True)
class SlotsReport:
    seq: int
    uptime_ms: int
    counter: int
    running: int        # SLOT_A, SLOT_B or SLOT_NONE
    good: int
    pending: int
    trial: int
    internal: Image
    slot_a: Image
    slot_b: Image


@dataclass(frozen=True)
class HelloReply:
    """The STM32's answer to a Hello. raw is the whole packet, which goes
    into the handshake transcript."""
    seq: int
    uptime_ms: int
    alg: int
    ephemeral_key: bytes
    signature: bytes
    mac: bytes
    raw: bytes


class Discard(Exception):
    """A received datagram failed a check and must be dropped.

    check is the number of the failed check in the spec's "Receiving a
    packet" section."""

    def __init__(self, check: int, reason: str):
        super().__init__(f"check {check}: {reason}")
        self.check = check


# --- Encoding TCs ------------------------------------------------------------

def _tc(apid: int, seq: int, data: bytes) -> bytes:
    header = struct.pack(
        ">HHH",
        (TYPE_TC << 12) | (apid & APID_MASK),
        (SEQ_FLAGS_UNSEG << 14) | (seq & SEQ_MASK),
        len(data) - 1,
    )
    return header + data


def encode_set_outputs(seq: int, mask: int, value: int) -> bytes:
    """Set outputs. Only the low 14 bits of seq are used."""
    if (mask | value) & ~IO_ALL:
        raise ValueError(f"mask 0x{mask:02x} or value 0x{value:02x} has "
                         "bits outside the six outputs")
    return _tc(APID_SET_OUTPUTS, seq, bytes((mask, value)))


def encode_keepalive(seq: int) -> bytes:
    """Keep-alive. Only the low 14 bits of seq are used."""
    return _tc(APID_KEEPALIVE, seq, b"\x00")


def encode_update(seq: int, length: int) -> bytes:
    """Update: starts a firmware update of an image of length bytes."""
    if not 1 <= length <= UPDATE_MAX_BYTES:
        raise ValueError(f"image length {length} is not 1 to "
                         f"{UPDATE_MAX_BYTES}")
    return _tc(APID_UPDATE, seq, struct.pack(">I", length))


def encode_install(seq: int, slot: int) -> bytes:
    """Install: installs the image received into slot, SLOT_A or SLOT_B."""
    if slot not in SLOT_NAMES:
        raise ValueError(f"slot {slot} is not A (0) or B (1)")
    return _tc(APID_INSTALL, seq, bytes((slot,)))


def encode_slots(seq: int) -> bytes:
    """Slots: asks for a Slots report."""
    return _tc(APID_SLOTS, seq, b"\x00")


def encode_hello(seq: int, suite: int, ephemeral_key: bytes) -> bytes:
    """Hello: the Suite and the ground's ephemeral X25519 public key."""
    if len(ephemeral_key) != KEY_LEN:
        raise ValueError(f"ephemeral key is {len(ephemeral_key)} bytes")
    return _tc(APID_HELLO, seq, bytes((suite,)) + ephemeral_key)


def encode_finish(seq: int, signature: bytes, mac: bytes) -> bytes:
    """Finish: the ground's signature and Finished MAC."""
    if len(signature) != SIG_LEN or len(mac) != MAC_LEN:
        raise ValueError("signature or MAC has the wrong length")
    return _tc(APID_FINISH, seq, signature + mac)


def tm_headers(apid: int, seq: int, total_len: int, uptime_ms: int) -> bytes:
    """A TM packet's primary and secondary headers, as the STM32 writes
    them. For tests and test vectors that play the STM32."""
    return struct.pack(
        ">HHHI",
        (TYPE_TM << 12) | (1 << 11) | (apid & APID_MASK),
        (SEQ_FLAGS_UNSEG << 14) | (seq & SEQ_MASK),
        total_len - PRIMARY_LEN - 1,
        uptime_ms,
    )


# --- Decoding TM -------------------------------------------------------------

_TM_LEN = {APID_STATUS: STATUS_LEN, APID_CMD_ACK: CMD_ACK_LEN,
           APID_UPDATE_REPORT: UPDATE_REPORT_LEN,
           APID_SLOTS_REPORT: SLOTS_REPORT_LEN,
           APID_HELLO_REPLY: HELLO_REPLY_LEN}


# Any TM the ground station decodes
TM = Status | CmdAck | UpdateReport | SlotsReport | HelloReply


def _decode_image(field: bytes) -> Image:
    kind, flags, version, size = struct.unpack_from(">BBII", field)
    commit = bytes(field[10:])
    try:
        kind = ImageKind(kind)
    except ValueError:
        raise Discard(8, f"unknown image Kind {kind}") from None
    if flags & ~0x01:
        raise Discard(8, f"reserved bit set in image Flags 0x{flags:02x}")
    if kind == ImageKind.NONE and (flags or version or size or any(commit)):
        raise Discard(8, "image of Kind 0 has fields set")
    if kind == ImageKind.FORMAT_1 and (flags or any(commit)):
        raise Discard(8, "image of Kind 1 has Flags or Commit set")
    return Image(kind, bool(flags & 0x01), version, size, commit)


def check_tm_frame(data: bytes) -> tuple[int, int]:
    """Checks 2 to 5 on a datagram received by the ground station: a single,
    unsegmented version 0 TM. Returns its APID and sequence count, or raises
    Discard. For a secured packet, run on the packet as received."""
    if len(data) < PRIMARY_LEN + 1:
        raise Discard(2, f"{len(data)} bytes is too short")
    ident, seq_ctl, data_len = struct.unpack_from(">HHH", data)
    if ident >> 13 != 0 or seq_ctl >> 14 != SEQ_FLAGS_UNSEG:
        raise Discard(3, "not version 0, or segmented")
    if len(data) != PRIMARY_LEN + data_len + 1:
        raise Discard(4, f"{len(data)} bytes, but Data length says "
                         f"{PRIMARY_LEN + data_len + 1}")
    if (ident >> 12) & 1 != TYPE_TM or (ident >> 11) & 1 != 1:
        raise Discard(5, "not TM with a secondary header")
    return ident & APID_MASK, seq_ctl & SEQ_MASK


def decode_tm(data: bytes) -> TM:
    """Checks a plain TM packet received by the ground station, in the
    spec's order (checks 2 to 8; the caller does check 1, the sender's
    address). A secured packet is unwrapped first; see secure.py.

    Returns the packet, or raises Discard."""
    apid, seq = check_tm_frame(data)
    if apid not in _TM_LEN:
        raise Discard(6, f"unknown TM APID 0x{apid:03x}")
    if len(data) != _TM_LEN[apid]:
        raise Discard(7, f"{len(data)} bytes is wrong for APID 0x{apid:03x}")

    (uptime_ms,) = struct.unpack_from(">I", data, PRIMARY_LEN)
    user = data[PRIMARY_LEN + SECONDARY_LEN:]

    if apid == APID_HELLO_REPLY:
        # The handshake checks the contents: see handshake.py
        alg = user[0]
        eph = user[1:1 + KEY_LEN]
        sig = user[1 + KEY_LEN:1 + KEY_LEN + SIG_LEN]
        mac = user[1 + KEY_LEN + SIG_LEN:]
        return HelloReply(seq, uptime_ms, alg, eph, sig, mac, bytes(data))

    if apid == APID_STATUS:
        inputs, outputs, *counts = struct.unpack(">BBHHHHH", user)
        if (inputs | outputs) & ~IO_ALL:
            raise Discard(8, "reserved bit set in Inputs or Outputs")
        return Status(seq, uptime_ms, inputs, outputs, *counts)

    if apid == APID_UPDATE_REPORT:
        state, slot, received = struct.unpack_from(">BBI", user)
        sha512 = bytes(user[6:])
        try:
            state = UpdateState(state)
        except ValueError:
            raise Discard(8, f"unknown update State {state}") from None
        if slot not in SLOT_NAMES:
            raise Discard(8, f"Slot {slot} is not A or B")
        if state != UpdateState.RECEIVED and any(sha512):
            raise Discard(8, f"SHA-512 sent with State {state.name}")
        return UpdateReport(seq, uptime_ms, state, slot, received, sha512)

    if apid == APID_SLOTS_REPORT:
        counter, *slots = struct.unpack_from(">IBBBB", user)
        for s in slots:
            if s not in SLOT_NAMES and s != SLOT_NONE:
                raise Discard(8, f"slot {s} is not A, B or none")
        images = [_decode_image(user[8 + i * IMAGE_LEN:
                                     8 + (i + 1) * IMAGE_LEN])
                  for i in range(3)]
        return SlotsReport(seq, uptime_ms, counter, *slots, *images)

    tc_apid, tc_seq, result = struct.unpack(">HHB", user)
    if tc_apid & ~APID_MASK or tc_seq & ~SEQ_MASK:
        raise Discard(8, "reserved bit set in TC APID or TC sequence count")
    try:
        result = Result(result)
    except ValueError:
        raise Discard(8, f"unknown Result {result}") from None
    return CmdAck(seq, uptime_ms, tc_apid, tc_seq, result)


class SeqCounter:
    """One 14-bit sequence count for one APID."""

    def __init__(self) -> None:
        self._next = 0

    def take(self) -> int:
        seq = self._next
        self._next = (self._next + 1) & SEQ_MASK
        return seq
