"""The local control socket between the CLI and the daemon.

A Unix stream socket, one request per connection: the client sends one line
of JSON, the daemon answers with one line of JSON and closes. Every request
has a "cmd" key, and every reply an "ok" key, plus "error" when "ok" is
false.

A streaming request, such as "watch", gets one line of JSON per event
instead, until the client closes the connection.

Only processes of the same user can connect: the socket is created in the
user's runtime directory, and with mode 0600.
"""
from __future__ import annotations

import json
import os
import socket
import socketserver
from pathlib import Path
from typing import Callable, Iterator

# Returns one reply, or an iterator of events for a streaming request
Handler = Callable[[dict], "dict | Iterator[dict]"]

# Long enough for the daemon to wait for a Command acknowledgement
CLIENT_TIMEOUT_S = 5.0


def default_path() -> Path:
    runtime = os.environ.get("XDG_RUNTIME_DIR") or f"/tmp/kepler-ground-{os.getuid()}"
    return Path(runtime) / "kepler-ground.sock"


def _connect(msg: dict, path: Path | None) -> socket.socket:
    path = path or default_path()
    s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM)
    s.settimeout(CLIENT_TIMEOUT_S)
    try:
        s.connect(str(path))
    except (FileNotFoundError, ConnectionRefusedError):
        s.close()
        raise ConnectionError(
            f"no daemon at {path}; start it with: kepler-ground daemon"
        ) from None
    s.sendall(json.dumps(msg).encode() + b"\n")
    return s


def request(msg: dict, path: Path | None = None) -> dict:
    """Sends one request to the daemon and returns its reply."""
    with _connect(msg, path) as s, s.makefile("rb") as f:
        line = f.readline()
    if not line:
        raise ConnectionError("the daemon closed the connection")
    return json.loads(line)


def stream(msg: dict, path: Path | None = None) -> Iterator[dict]:
    """Sends a streaming request and returns an iterator of its events,
    which ends with ConnectionError when the daemon stops.

    Connects at once, so a missing daemon raises here. The daemon only
    starts collecting events once it has read the request, so the first
    event is the reliable sign that the stream is running."""
    return _events(_connect(msg, path))


def _events(s: socket.socket) -> Iterator[dict]:
    # Events come at least every few hundred ms while the daemon runs, so
    # CLIENT_TIMEOUT_S without one means it has hung
    with s, s.makefile("rb") as f:
        for line in f:
            yield json.loads(line)
    raise ConnectionError("the daemon stopped")


class _RequestHandler(socketserver.StreamRequestHandler):
    def handle(self) -> None:
        try:
            msg = json.loads(self.rfile.readline())
            if not isinstance(msg, dict):
                raise ValueError("request is not a JSON object")
            reply = self.server.handler(msg)
        except ValueError as e:
            reply = {"ok": False, "error": str(e)}
        if isinstance(reply, dict):
            self.wfile.write(json.dumps(reply).encode() + b"\n")
            return
        try:
            for event in reply:
                self.wfile.write(json.dumps(event).encode() + b"\n")
                self.wfile.flush()
        except (BrokenPipeError, ConnectionResetError):
            pass   # the watcher went away
        finally:
            reply.close()


class Server(socketserver.ThreadingUnixStreamServer):
    """Answers each connection in its own thread, with handler(request)."""

    daemon_threads = True

    def __init__(self, handler: Handler, path: Path | None = None):
        self.path = path or default_path()
        self.path.parent.mkdir(mode=0o700, parents=True, exist_ok=True)
        self._remove_stale_socket()
        self.handler = handler
        old_umask = os.umask(0o177)
        try:
            super().__init__(str(self.path), _RequestHandler)
        finally:
            os.umask(old_umask)

    def _remove_stale_socket(self) -> None:
        if not self.path.exists():
            return
        try:
            request({"cmd": "ping"}, self.path)
        except (ConnectionError, OSError):
            self.path.unlink()   # left by a daemon that didn't stop cleanly
        else:
            raise RuntimeError(f"a daemon is already running at {self.path}")

    def server_close(self) -> None:
        super().server_close()
        self.path.unlink(missing_ok=True)
