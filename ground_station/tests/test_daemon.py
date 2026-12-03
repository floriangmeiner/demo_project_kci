"""The daemon end to end, against a fake STM32 on localhost.

The fake STM32 answers like the firmware: an acknowledgement for each Set
outputs, none for a valid Keep-alive, and a Status on request. It uses
127.0.0.2, so that a datagram from 127.0.0.1 counts as another address.
"""
import socket
import struct
import threading
import time

import pytest

from kepler_ground import control, packets
from kepler_ground.daemon import GroundStation
from kepler_ground.link import Link


STM32_IP = "127.0.0.2"


def tm(apid: int, seq: int, user: bytes, uptime: int = 1000) -> bytes:
    """A TM packet, built independently of the code under test."""
    body = struct.pack(">I", uptime) + user
    return struct.pack(">HHH", 0x0800 | apid, 0xC000 | seq,
                       len(body) - 1) + body


class FakeStm32:
    def __init__(self):
        self.sock = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.sock.bind((STM32_IP, 0))
        self.sock.settimeout(0.1)
        self.port = self.sock.getsockname()[1]
        self.received: list[bytes] = []
        self.ack_result = 0
        self.answer = True
        self.ack_apid = None   # set to acknowledge with the wrong APID
        self.outputs = 0
        self.ground = None
        self._seq_ack = 0
        self._stop = threading.Event()
        self._thread = threading.Thread(target=self._run, daemon=True)
        self._thread.start()

    def _run(self):
        while not self._stop.is_set():
            try:
                data, self.ground = self.sock.recvfrom(64)
            except TimeoutError:
                continue
            self.received.append(data)
            apid = struct.unpack(">H", data[:2])[0] & 0x7FF
            seq = struct.unpack(">H", data[2:4])[0] & 0x3FFF
            if apid == packets.APID_SET_OUTPUTS and self.ack_apid:
                self.sock.sendto(
                    tm(packets.APID_CMD_ACK, self._seq_ack,
                       struct.pack(">HHB", self.ack_apid, seq, 0)),
                    self.ground)
                self._seq_ack += 1
            elif apid == packets.APID_SET_OUTPUTS and self.answer:
                if self.ack_result == 0:
                    mask, value = data[6], data[7]
                    self.outputs = (self.outputs & ~mask) | (value & mask)
                self.sock.sendto(
                    tm(packets.APID_CMD_ACK, self._seq_ack,
                       struct.pack(">HHB", apid, seq, self.ack_result)),
                    self.ground)
                self._seq_ack += 1

    def send_status(self, seq: int, inputs: int = 0, uptime: int = 1000):
        self.sock.sendto(
            tm(packets.APID_STATUS, seq,
               struct.pack(">BBHH", inputs, self.outputs, 0, 0), uptime),
            self.ground)

    def wait_for(self, apid: int, timeout_s: float = 2.0) -> bytes:
        deadline = time.monotonic() + timeout_s
        while time.monotonic() < deadline:
            for d in self.received:
                if struct.unpack(">H", d[:2])[0] & 0x7FF == apid:
                    return d
            time.sleep(0.01)
        raise AssertionError(f"no APID 0x{apid:03x} received")

    def close(self):
        self._stop.set()
        self._thread.join()
        self.sock.close()


@pytest.fixture
def setup(tmp_path):
    stm32 = FakeStm32()
    path = tmp_path / "ctl.sock"
    gs = GroundStation(Link(STM32_IP, stm32.port, local_port=0), path)
    gs.start()
    yield stm32, path, gs
    gs.stop()
    stm32.close()


def test_keepalive_is_sent_first(setup):
    stm32, _, _ = setup
    assert stm32.wait_for(packets.APID_KEEPALIVE) == packets.encode_keepalive(0)


def test_set_outputs_is_acknowledged(setup):
    stm32, path, _ = setup
    stm32.wait_for(packets.APID_KEEPALIVE)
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
    stm32.wait_for(packets.APID_KEEPALIVE)   # so it knows where to send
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
        other.sendto(tm(packets.APID_STATUS, 0, bytes(6)),
                     ("127.0.0.1", gs.link.sock.getsockname()[1]))
        time.sleep(0.3)
    reply = control.request({"cmd": "status"}, path)
    assert reply["status"] is None
    assert reply["discarded"] == 1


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


def start_watch(stm32, path):
    stm32.wait_for(packets.APID_KEEPALIVE)   # so it knows where to send
    events = control.stream({"cmd": "watch"}, path)
    first = next(events)                     # the stream is running
    assert first["type"] == "idle"           # nothing received yet
    assert first["age_ms"] is None
    return events


def test_watch_streams_status_and_idle(setup):
    stm32, path, _ = setup
    events = start_watch(stm32, path)
    stm32.send_status(seq=7, inputs=0x04)
    stm32.send_status(seq=9, inputs=0x00)
    got = next_statuses(events, 2)
    assert [(e["seq"], e["inputs"], e["missed"]) for e in got] == \
        [(7, 0x04, 0), (9, 0x00, 1)]
    assert got[0]["interval_ms"] is None
    events.close()


def test_watch_reports_restart(setup):
    stm32, path, _ = setup
    events = start_watch(stm32, path)
    stm32.send_status(seq=50, uptime=9000)
    stm32.send_status(seq=0, uptime=100)      # rebooted: not a gap
    got = next_statuses(events, 2)
    assert got[1]["restarted"] is True
    assert got[1]["missed"] == 0
    assert control.request({"cmd": "status"}, path)["status_gaps"] == 0
    events.close()


def test_watch_without_daemon_fails_at_once(tmp_path):
    with pytest.raises(ConnectionError, match="no daemon"):
        control.stream({"cmd": "watch"}, tmp_path / "none.sock")
