"""The ground station daemon.

The one process that owns the link to the STM32. It:
  - runs the handshake: a Hello every HELLO_RETRY_S until a session is up,
    and the Finish when a Hello reply checks out. The session ends when the
    STM32 goes quiet, and a new handshake starts at once;
  - in a session, sends a Keep-alive every KEEPALIVE_S, so the STM32 knows
    it's there;
  - receives Status and Command acknowledgements, keeps the latest Status,
    and logs changes;
  - answers the CLI over the control socket, sending Set outputs for it and
    waiting for the acknowledgement, and streaming each Status to watchers.

Three threads: receive, link (Hellos and Keep-alives), and the control
server's, which starts one more per request. self._lock guards everything
they share. See documentation/link_security.md#session-lifetime.
"""
from __future__ import annotations

import logging
import queue
import signal
import threading
import time
from pathlib import Path
from typing import Iterator

from cryptography.hazmat.primitives.asymmetric.ed25519 import (
    Ed25519PrivateKey,
    Ed25519PublicKey,
)

from . import control, handshake, packets
from .link import Link, NoSession

KEEPALIVE_S = 1.0

# A Hello every this often until a session is up
HELLO_RETRY_S = 2.0

# How often the link thread looks at the clock
LINK_TICK_S = 0.05

# The STM32 sends Status every 500 ms: three missed is lost
STM32_TIMEOUT_S = 1.5

# How long a Set outputs request waits for its acknowledgement
ACK_TIMEOUT_S = 1.0

RX_POLL_S = 0.2

# A watcher with no Status for this long gets an idle event, so it can show
# the link going stale
WATCH_IDLE_S = 0.25

# Events a slow watcher may fall behind by before it misses some
WATCH_QUEUE_LEN = 100

log = logging.getLogger(__name__)


class GroundStation:
    def __init__(self, link: Link, ground_key: Ed25519PrivateKey,
                 device_public: Ed25519PublicKey,
                 control_path: Path | None = None):
        self.link = link
        self.control_path = control_path
        self._ground_key = ground_key
        self._device_public = device_public
        self._lock = threading.Lock()
        self._ack_arrived = threading.Condition(self._lock)
        self._stop = threading.Event()

        self._status: packets.Status | None = None
        self._status_time = 0.0
        self._stm32_present = False
        self._status_gaps = 0
        # Acknowledgements of Set outputs, by TC sequence count
        self._acks: dict[int, packets.CmdAck] = {}
        # One queue of events per watch request
        self._watchers: set[queue.Queue] = set()
        self._server: control.Server | None = None
        self._threads: list[threading.Thread] = []

        # The handshake waiting for its Hello reply, when the last Hello
        # went, and when the session started
        self._initiator: handshake.Initiator | None = None
        self._last_hello = float("-inf")
        self._session_start = 0.0
        self.failed_handshakes = 0

    # --- Running -----------------------------------------------------------

    def start(self) -> None:
        """Starts the link threads and the control socket, and returns."""
        self._server = control.Server(self.handle_request, self.control_path)
        for target in (self._receive_loop, self._link_loop,
                       self._server.serve_forever):
            t = threading.Thread(target=target, name=target.__name__,
                                 daemon=True)
            t.start()
            self._threads.append(t)
        log.info("Link to %s:%d, control socket %s", *self.link.stm32,
                 self._server.path)

    def stop(self) -> None:
        self._stop.set()
        if self._server:
            self._server.shutdown()
            self._server.server_close()
        for t in self._threads:
            t.join(timeout=2.0)
        self.link.close()

    def run_forever(self) -> None:
        """start(), then wait for Ctrl-C or SIGTERM, then stop()."""
        signal.signal(signal.SIGTERM, lambda *_: self._stop.set())
        self.start()
        try:
            self._stop.wait()
        except KeyboardInterrupt:
            pass
        log.info("Stopping")
        self.stop()

    # --- Link threads ------------------------------------------------------

    def _link_loop(self) -> None:
        next_keepalive = 0.0
        while not self._stop.is_set():
            with self._lock:
                now = time.monotonic()
                if self.link.has_session:
                    if now >= next_keepalive:
                        self._send(self.link.send_keepalive)
                        next_keepalive = now + KEEPALIVE_S
                elif now - self._last_hello >= HELLO_RETRY_S:
                    self._send_hello(now)
            self._stop.wait(LINK_TICK_S)

    def _send(self, send, *args):
        try:
            return send(*args)
        except NoSession as e:
            log.warning("Not sent: %s", e)
            return None

    def _send_hello(self, now: float) -> None:
        # A new ephemeral key for each Hello; a reply to an older one
        # fails its MAC
        self._initiator = handshake.Initiator(self._ground_key,
                                              self._device_public)
        self.link.send_hello(self._initiator)
        self._last_hello = now
        log.debug("Hello sent")

    def _on_hello_reply(self, r: packets.HelloReply) -> None:
        if self._initiator is None:
            log.warning("Hello reply with no Hello waiting: ignored")
            return
        ini, self._initiator = self._initiator, None
        try:
            keys = self.link.send_finish(ini, r)
        except handshake.HandshakeError as e:
            # The next Hello goes at HELLO_RETRY_S, as usual
            self.failed_handshakes += 1
            log.warning("Handshake failed: %s; %d so far", e,
                        self.failed_handshakes)
            return
        self.link.start_session(keys)
        self._session_start = time.monotonic()
        log.info("Session started, STM32 uptime %d ms", r.uptime_ms)

    def _receive_loop(self) -> None:
        while not self._stop.is_set():
            pkt = self.link.receive(RX_POLL_S)
            with self._lock:
                if isinstance(pkt, packets.Status):
                    self._on_status(pkt)
                elif isinstance(pkt, packets.CmdAck):
                    self._on_ack(pkt)
                elif isinstance(pkt, packets.HelloReply):
                    self._on_hello_reply(pkt)
                self._check_stm32_timeout()

    def _on_status(self, s: packets.Status) -> None:
        old = self._status
        now = time.monotonic()
        missed = 0
        restarted = old is not None and s.uptime_ms < old.uptime_ms
        if restarted:
            log.warning("STM32 restarted: uptime %d ms", s.uptime_ms)
        elif old is not None and s.seq != (old.seq + 1) & packets.SEQ_MASK:
            missed = (s.seq - old.seq - 1) & packets.SEQ_MASK
            self._status_gaps += 1
            log.warning("Status sequence %d after %d: lost or reordered",
                        s.seq, old.seq)
        if old is None or (s.inputs, s.outputs) != (old.inputs, old.outputs):
            log.info("Inputs 0x%02x, outputs 0x%02x", s.inputs, s.outputs)
        self._publish({
            "type": "status",
            "time": time.time(),
            "interval_ms": (None if old is None else
                            round((now - self._status_time) * 1000)),
            "missed": missed,
            "restarted": restarted,
            "seq": s.seq,
            "uptime_ms": s.uptime_ms,
            "inputs": s.inputs,
            "outputs": s.outputs,
            "cmds_accepted": s.cmds_accepted,
            "cmds_rejected": s.cmds_rejected,
            "bad_tags": s.bad_tags,
            "replays": s.replays,
            "failed_handshakes": s.failed_handshakes,
            "ground": self._security_counts(),
        })
        self._status = s
        self._status_time = now
        if not self._stm32_present:
            self._stm32_present = True
            log.info("STM32 found, uptime %d ms", s.uptime_ms)

    def _on_ack(self, a: packets.CmdAck) -> None:
        log.info("Ack APID 0x%03x seq %d: %s", a.tc_apid, a.tc_seq,
                 a.result.name)
        if a.tc_apid == packets.APID_SET_OUTPUTS:
            self._acks[a.tc_seq] = a
            self._ack_arrived.notify_all()

    def _check_stm32_timeout(self) -> None:
        now = time.monotonic()
        if (self._stm32_present and
                now - self._status_time > STM32_TIMEOUT_S):
            self._stm32_present = False
            log.warning("STM32 lost: no Status for %.1f s", STM32_TIMEOUT_S)
        # The session ends too, counted from its start if no Status has
        # come in it yet, and a new handshake starts at once
        if (self.link.has_session and
                now - max(self._status_time, self._session_start) >
                STM32_TIMEOUT_S):
            self.link.end_session()
            self._last_hello = float("-inf")
            log.warning("Session ended: no Status for %.1f s",
                        STM32_TIMEOUT_S)

    def _security_counts(self) -> dict:
        """What the ground station has refused: the same three counters as
        the STM32's in Status, for the packets it receives."""
        return {"bad_tags": self.link.bad_tags,
                "replays": self.link.replays,
                "failed_handshakes": self.failed_handshakes}

    def _publish(self, event: dict) -> None:
        for q in self._watchers:
            try:
                q.put_nowait(event)
            except queue.Full:
                pass   # that watcher is too slow; it misses this one

    # --- Control requests --------------------------------------------------

    def handle_request(self, req: dict) -> dict | Iterator[dict]:
        cmd = req.get("cmd")
        if cmd == "ping":
            return {"ok": True}
        if cmd == "status":
            return self._status_reply()
        if cmd == "set":
            return self._set_outputs(req.get("mask"), req.get("value"))
        if cmd == "watch":
            return self._watch()
        return {"ok": False, "error": f"unknown cmd {cmd!r}"}

    def _status_reply(self) -> dict:
        with self._lock:
            s = self._status
            return {
                "ok": True,
                "stm32_present": self._stm32_present,
                "status": None if s is None else {
                    "seq": s.seq,
                    "uptime_ms": s.uptime_ms,
                    "inputs": s.inputs,
                    "outputs": s.outputs,
                    "cmds_accepted": s.cmds_accepted,
                    "cmds_rejected": s.cmds_rejected,
                    "bad_tags": s.bad_tags,
                    "replays": s.replays,
                    "failed_handshakes": s.failed_handshakes,
                    "age_s": round(time.monotonic() - self._status_time, 3),
                },
                "status_gaps": self._status_gaps,
                "discarded": self.link.discarded,
                "session": self.link.has_session,
                **self._security_counts(),
            }

    def _set_outputs(self, mask: object, value: object) -> dict:
        if not isinstance(mask, int) or not isinstance(value, int):
            return {"ok": False, "error": "mask and value must be integers"}
        with self._lock:
            try:
                seq = self.link.send_set_outputs(mask, value)
            except (ValueError, NoSession) as e:
                return {"ok": False, "error": str(e)}
            self._acks.pop(seq, None)   # left from 16384 commands ago
            got = self._ack_arrived.wait_for(lambda: seq in self._acks,
                                             ACK_TIMEOUT_S)
            if not got:
                return {"ok": False, "seq": seq,
                        "error": f"no acknowledgement within {ACK_TIMEOUT_S} s"}
            ack = self._acks.pop(seq)
        reply = {"ok": ack.result == packets.Result.ACCEPTED, "seq": seq,
                 "result": ack.result.name}
        if not reply["ok"]:
            reply["error"] = f"STM32 rejected it: {ack.result.name}"
        return reply

    def _watch(self) -> Iterator[dict]:
        """Every Status as it arrives, and an idle event after each
        WATCH_IDLE_S without one. Runs until the watcher disconnects or the
        daemon stops."""
        q: queue.Queue = queue.Queue(maxsize=WATCH_QUEUE_LEN)
        with self._lock:
            self._watchers.add(q)
        try:
            while not self._stop.is_set():
                try:
                    event = q.get(timeout=WATCH_IDLE_S)
                except queue.Empty:
                    with self._lock:
                        event = {
                            "type": "idle",
                            "time": time.time(),
                            "age_ms": (None if self._status is None else
                                       round((time.monotonic() -
                                              self._status_time) * 1000)),
                        }
                yield event
        finally:
            with self._lock:
                self._watchers.discard(q)
