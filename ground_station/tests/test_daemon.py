"""The daemon end to end, against a fake STM32 on localhost.

The fake STM32 answers like the firmware: it answers a Hello and checks the
Finish with handshake.Responder, then secures everything with secure.py.
In a session it sends an acknowledgement for each Set outputs, none for a
valid Keep-alive, and a Status on request. It uses 127.0.0.2, so that a
datagram from 127.0.0.1 counts as another address.

Each test gets new identity keys from the fixture, so nothing here reads
keys/.
"""
import socket
import struct
import threading
import time

import pytest
from cryptography.hazmat.primitives.asymmetric.ed25519 import (
    Ed25519PrivateKey,
)

from kepler_ground import control, handshake, packets, secure
from kepler_ground.daemon import HELLO_RETRY_S, GroundStation
from kepler_ground.link import Link


STM32_IP = "127.0.0.2"


def tm(apid: int, seq: int, user: bytes, uptime: int = 1000) -> bytes:
    """A plain TM packet, built independently of the code under test."""
    body = struct.pack(">I", uptime) + user
    return struct.pack(">HHH", 0x0800 | apid, 0xC000 | seq,
                       len(body) - 1) + body


def apid_of(data: bytes) -> int:
    return struct.unpack(">H", data[:2])[0] & 0x7FF


class FakeStm32:
    def __init__(self, device_key, ground_public):
        self._device_key = device_key
        self._ground_public = ground_public
        self.responder = handshake.Responder(device_key, ground_public)
        self.tx: secure.Sender | None = None
        self.rx: secure.Receiver | None = None
        self.session_up = threading.Event()
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind((STM32_IP, 0))
        self.sock.settimeout(0.1)
        self.port = self.sock.getsockname()[1]
        # Handshake packets as received, secured ones decrypted
        self.received: list[bytes] = []
        self.refused = 0          # secured TCs that failed, or no session
        self.ack_result = 0
        self.answer = True
        self.answer_hello = True
        self.ack_apid = None   # set to acknowledge with the wrong APID
        self.outputs = 0
        self.ground = None
        self.last_wire = b""
        self._seq_ack = 0
        self._seq_reply = 0
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, daemon=True)
        self._thread.start()

    def restart(self):
        """As a reboot: the session and any pending handshake are gone."""
        self.tx = self.rx = None
        self.session_up.clear()
        self.responder = handshake.Responder(self._device_key,
                                             self._ground_public)

    def _run(self):
        while not self._stop.is_set():
            try:
                data, self.ground = self.sock.recvfrom(512)
            except TimeoutError:
                continue
            apid = apid_of(data)
            if apid == packets.APID_HELLO:
                self.received.append(data)
                if self.answer_hello:
                    self.sock.sendto(self.responder.reply(
                        data, self._seq_reply, 1000), self.ground)
                    self._seq_reply += 1
                continue
            if apid == packets.APID_FINISH:
                self.received.append(data)
                try:
                    keys = self.responder.finish(data)
                except handshake.HandshakeError:
                    continue
                self.tx = secure.Sender(keys.tm_key)
                self.rx = secure.Receiver(keys.tc_key)
                self.session_up.set()
                continue
            if self.rx is None:
                self.refused += 1
                continue
            try:
                plain = self.rx.unwrap(data)
            except (secure.BadTag, secure.TooShort, secure.Replay):
                self.refused += 1
                continue
            self.received.append(plain)
            self._command(plain)

    def _command(self, data: bytes):
        apid = apid_of(data)
        seq = struct.unpack(">H", data[2:4])[0] & 0x3FFF
        if apid == packets.APID_SET_OUTPUTS and self.ack_apid:
            self.send_tm(tm(packets.APID_CMD_ACK, self._seq_ack,
                            struct.pack(">HHB", self.ack_apid, seq, 0)))
            self._seq_ack += 1
        elif apid == packets.APID_SET_OUTPUTS and self.answer:
            if self.ack_result == 0:
                mask, value = data[6], data[7]
                self.outputs = (self.outputs & ~mask) | (value & mask)
            self.send_tm(tm(packets.APID_CMD_ACK, self._seq_ack,
                            struct.pack(">HHB", apid, seq, self.ack_result)))
            self._seq_ack += 1

    def send_tm(self, plain: bytes, secured: bool = True):
        self.last_wire = self.tx.wrap(plain) if secured else plain
        self.sock.sendto(self.last_wire, self.ground)

    def send_status(self, seq: int, inputs: int = 0, uptime: int = 1000,
                    secured: bool = True, counters=(0, 0, 0)):
        self.send_tm(tm(packets.APID_STATUS, seq,
                        struct.pack(">BBHHHHH", inputs, self.outputs, 0, 0,
                                    *counters),
                        uptime), secured)

    def count(self, apid: int) -> int:
        return sum(1 for d in self.received if apid_of(d) == apid)

    def wait_for(self, apid: int, timeout_s: float = 2.0) -> bytes:
        deadline = time.monotonic() + timeout_s
        while time.monotonic() < deadline:
            for d in self.received:
                if apid_of(d) == apid:
                    return d
            time.sleep(0.01)
        raise AssertionError(f"no APID 0x{apid:03x} received")

    def close(self):
        self._stop.set()
        self._thread.join()
        self.sock.close()


@pytest.fixture
def start(tmp_path):
    """Starts a daemon and a fake STM32. device_key is the key the fake
    signs with; by default the one the daemon expects."""
    made = []

    def _start(device_key=None, answer_hello=True):
        ground = Ed25519PrivateKey.generate()
        expected = Ed25519PrivateKey.generate()
        stm32 = FakeStm32(device_key or expected, ground.public_key())
        stm32.answer_hello = answer_hello   # before the first Hello
        path = tmp_path / "ctl.sock"
        gs = GroundStation(Link(STM32_IP, stm32.port, local_port=0), ground,
                           expected.public_key(), path)
        gs.start()
        made.append((stm32, gs))
        return stm32, path, gs

    yield _start
    for stm32, gs in made:
        gs.stop()
        stm32.close()


@pytest.fixture
def setup(start):
    """A daemon with a session up."""
    stm32, path, gs = start()
    assert stm32.session_up.wait(2.0), "no session"
    return stm32, path, gs


# --- Handshake and session ---------------------------------------------------

def test_hello_is_sent_first(setup):
    stm32, _, _ = setup
    first = stm32.received[0]
    assert apid_of(first) == packets.APID_HELLO
    assert len(first) == packets.HELLO_LEN
    assert apid_of(stm32.received[1]) == packets.APID_FINISH


def test_keepalive_is_secured(setup):
    stm32, _, _ = setup
    # The fake decrypts it, so this is the plain packet
    assert stm32.wait_for(packets.APID_KEEPALIVE) == packets.encode_keepalive(0)
    assert stm32.refused == 0


def test_session_shows_in_status(setup):
    _, path, _ = setup
    reply = control.request({"cmd": "status"}, path)
    assert reply["session"] is True
    assert (reply["failed_handshakes"], reply["bad_tags"],
            reply["replays"]) == (0, 0, 0)


def test_hello_is_sent_again_until_answered(start):
    stm32, path, _ = start(answer_hello=False)
    time.sleep(HELLO_RETRY_S + 0.3)
    assert stm32.count(packets.APID_HELLO) == 2
    assert control.request({"cmd": "status"}, path)["session"] is False
    assert stm32.count(packets.APID_KEEPALIVE) == 0   # none without a session


def test_man_in_the_middle_gets_no_session(start):
    # The fake signs with a key the daemon doesn't know, as an attacker
    # answering the Hello would
    stm32, path, _ = start(device_key=Ed25519PrivateKey.generate())
    stm32.wait_for(packets.APID_HELLO)
    time.sleep(0.3)
    reply = control.request({"cmd": "status"}, path)
    assert reply["session"] is False
    assert reply["failed_handshakes"] == 1
    assert stm32.count(packets.APID_FINISH) == 0
    reply = control.request({"cmd": "set", "mask": 0x01, "value": 0x01}, path)
    assert reply["ok"] is False and "no session" in reply["error"]


def test_stm32_restart_gets_a_new_session(setup):
    stm32, path, _ = setup
    stm32.send_status(seq=0)
    stm32.restart()
    # No Status for 1.5 s ends the session; the next Hello goes at once
    assert stm32.session_up.wait(3.0), "no new session"
    assert stm32.count(packets.APID_HELLO) == 2
    assert stm32.refused >= 1          # Keep-alives under the old keys
    assert control.request({"cmd": "status"}, path)["session"] is True


# --- Attacks on the TM -------------------------------------------------------

def test_plain_status_is_refused(setup):
    stm32, path, _ = setup
    stm32.send_status(seq=0, inputs=0x01, secured=False)
    time.sleep(0.3)
    reply = control.request({"cmd": "status"}, path)
    assert reply["status"] is None
    assert reply["bad_tags"] == 1


def test_replayed_status_is_refused(setup):
    stm32, path, gs = setup
    stm32.send_status(seq=0, inputs=0x01)
    stm32.sock.sendto(stm32.last_wire, stm32.ground)
    time.sleep(0.3)
    reply = control.request({"cmd": "status"}, path)
    assert reply["status"]["seq"] == 0
    assert reply["replays"] == 1


def test_flipped_status_is_refused(setup):
    stm32, path, _ = setup
    wire = bytearray(tm(packets.APID_STATUS, 0, bytes(12)))
    wire = bytearray(stm32.tx.wrap(bytes(wire)))
    wire[18] ^= 0x01                   # a bit of the encrypted Inputs
    stm32.sock.sendto(bytes(wire), stm32.ground)
    time.sleep(0.3)
    reply = control.request({"cmd": "status"}, path)
    assert reply["status"] is None
    assert reply["bad_tags"] == 1


# --- Commands ----------------------------------------------------------------

def test_set_outputs_is_acknowledged(setup):
    stm32, path, _ = setup
    reply = control.request({"cmd": "set", "mask": 0x05, "value": 0x01}, path)
    assert reply == {"ok": True, "seq": 0, "result": "ACCEPTED"}
    assert stm32.wait_for(packets.APID_SET_OUTPUTS) == \
        packets.encode_set_outputs(0, 0x05, 0x01)


def test_rejection_is_reported(setup):
    stm32, path, _ = setup
    stm32.ack_result = 3
    reply = control.request({"cmd": "set", "mask": 0x01, "value": 0x01}, path)
    assert reply["ok"] is False
    assert reply["result"] == "BAD_VALUE"


def test_missing_ack_times_out(setup):
    stm32, path, _ = setup
    stm32.answer = False
    reply = control.request({"cmd": "set", "mask": 0x01, "value": 0x01}, path)
    assert reply["ok"] is False
    assert "no acknowledgement" in reply["error"]


def test_status_is_kept(setup):
    stm32, path, _ = setup
    assert control.request({"cmd": "status"}, path)["stm32_present"] is False

    stm32.outputs = 0x02
    stm32.send_status(seq=0, inputs=0x20)
    stm32.send_status(seq=2)                 # seq 1 lost
    time.sleep(0.3)
    reply = control.request({"cmd": "status"}, path)
    assert reply["stm32_present"] is True
    assert reply["status"]["inputs"] == 0
    assert reply["status"]["outputs"] == 0x02
    assert reply["status_gaps"] == 1


def test_bad_requests_are_refused(setup):
    _, path, _ = setup
    assert control.request({"cmd": "fly"}, path)["ok"] is False
    reply = control.request({"cmd": "set", "mask": 0x40, "value": 0}, path)
    assert reply == {"ok": False,
                     "error": reply["error"]} and "outside" in reply["error"]


def test_second_daemon_is_refused(setup):
    _, path, _ = setup
    with pytest.raises(RuntimeError, match="already running"):
        control.Server(lambda r: r, path)


def test_ack_of_another_apid_is_not_matched(setup):
    # Such as a rejected Keep-alive with the same sequence count
    stm32, path, _ = setup
    stm32.ack_apid = packets.APID_KEEPALIVE
    reply = control.request({"cmd": "set", "mask": 0x01, "value": 0x01}, path)
    assert "no acknowledgement" in reply["error"]


def test_stale_ack_is_not_matched(setup):
    # An ack left from the last time the sequence count was 0
    stm32, path, gs = setup
    stm32.answer = False
    gs._acks[0] = packets.CmdAck(0, 0, packets.APID_SET_OUTPUTS, 0,
                                 packets.Result.ACCEPTED)
    reply = control.request({"cmd": "set", "mask": 0x01, "value": 0x01}, path)
    assert "no acknowledgement" in reply["error"]


def test_other_address_is_discarded(setup):
    stm32, path, gs = setup
    with socket.socket(socket.AF_INET, socket.SOCK_DGRAM) as other:
        other.bind(("127.0.0.1", 0))
        other.sendto(tm(packets.APID_STATUS, 0, bytes(12)),
                     ("127.0.0.1", gs.link.sock.getsockname()[1]))
        time.sleep(0.3)
    reply = control.request({"cmd": "status"}, path)
    assert reply["status"] is None
    assert reply["discarded"] == 1


# --- watch -------------------------------------------------------------------

def next_statuses(events, n: int, timeout_s: float = 3.0) -> list[dict]:
    """The next n status events, skipping idle ones."""
    deadline = time.monotonic() + timeout_s
    got = []
    while len(got) < n:
        assert time.monotonic() < deadline, f"only {len(got)} of {n} Status"
        e = next(events)
        if e["type"] == "status":
            got.append(e)
    return got


def start_watch(path):
    events = control.stream({"cmd": "watch"}, path)
    first = next(events)                     # the stream is running
    assert first["type"] == "idle"           # nothing received yet
    assert first["age_ms"] is None
    return events


def test_watch_streams_status_and_idle(setup):
    stm32, path, _ = setup
    events = start_watch(path)
    stm32.send_status(seq=7, inputs=0x04)
    stm32.send_status(seq=9, inputs=0x00)
    got = next_statuses(events, 2)
    assert [(e["seq"], e["inputs"], e["missed"]) for e in got] == \
        [(7, 0x04, 0), (9, 0x00, 1)]
    assert got[0]["interval_ms"] is None
    events.close()


def test_watch_reports_restart(setup):
    stm32, path, _ = setup
    events = start_watch(path)
    stm32.send_status(seq=50, uptime=9000)
    stm32.send_status(seq=0, uptime=100)      # rebooted: not a gap
    got = next_statuses(events, 2)
    assert got[1]["restarted"] is True
    assert got[1]["missed"] == 0
    assert control.request({"cmd": "status"}, path)["status_gaps"] == 0
    events.close()


def test_watch_and_status_show_both_sides_counters(setup):
    stm32, path, _ = setup
    events = start_watch(path)
    stm32.send_status(seq=0, counters=(3, 2, 1))
    stm32.sock.sendto(stm32.last_wire, stm32.ground)   # a replay
    stm32.send_status(seq=1, counters=(3, 2, 1))
    got = next_statuses(events, 2)
    assert [(e["bad_tags"], e["replays"], e["failed_handshakes"])
            for e in got] == [(3, 2, 1)] * 2
    assert got[0]["ground"]["replays"] == 0
    assert got[1]["ground"]["replays"] == 1
    reply = control.request({"cmd": "status"}, path)
    s = reply["status"]
    assert (s["bad_tags"], s["replays"], s["failed_handshakes"]) == (3, 2, 1)
    assert (reply["bad_tags"], reply["replays"],
            reply["failed_handshakes"]) == (0, 1, 0)
    events.close()


def test_watch_without_daemon_fails_at_once(tmp_path):
    with pytest.raises(ConnectionError, match="no daemon"):
        control.stream({"cmd": "watch"}, tmp_path / "none.sock")
