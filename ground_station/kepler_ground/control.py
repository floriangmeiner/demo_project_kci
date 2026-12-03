"""The local control socket between the CLI and the daemon.

A Unix stream socket, one request per connection: the client sends one line
of JSON, the daemon answers with one line of JSON and closes. Every request
has a "cmd" key, and every reply an "ok" key, plus "error" when "ok" is
false.

Only processes of the same user can connect: the socket is created in the
user's runtime directory, and with mode 0600.
"""
from __future__ import annotations

import json
import os
import socket
import socketserver
from pathlib import Path
from typing import Callable

Handler = Callable[[dict], dict]

# Long enough for the daemon to wait for a Command acknowledgement
CLIENT_TIMEOUT_S = 5.0


def default_path() -> Path:
    runtime = os.environ.get("XDG_RUNTIME_DIR") or f"/tmp/kepler-ground-{os.getuid()}"
    return Path(runtime) / "kepler-ground.sock"


def request(msg: dict, path: Path | None = None) -> dict:
    """Sends one request to the daemon and returns its reply."""
    path = path or default_path()
    with socket.socket(socket.AF_UNIX, socket.SOCK_STREAM) as s:
        s.settimeout(CLIENT_TIMEOUT_S)
        try:
            s.connect(str(path))
        except (FileNotFoundError, ConnectionRefusedError):
            raise ConnectionError(
                f"no daemon at {path}; start it with: kepler-ground daemon"
            ) from None
        s.sendall(json.dumps(msg).encode() + b"\n")
        with s.makefile("rb") as f:
            line = f.readline()
    if not line:
        raise ConnectionError("the daemon closed the connection")
    return json.loads(line)


class _RequestHandler(socketserver.StreamRequestHandler):
    def handle(self) -> None:
        try:
            msg = json.loads(self.rfile.readline())
            if not isinstance(msg, dict):
                raise ValueError("request is not a JSON object")
            reply = self.server.handler(msg)
        except ValueError as e:
            reply = {"ok": False, "error": str(e)}
        self.wfile.write(json.dumps(reply).encode() + b"\n")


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
