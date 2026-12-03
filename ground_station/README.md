# Ground station

The ground station's side of the link to the STM32: a daemon that owns the UDP
link, and a command line that asks it for Status and sends commands. The
packets are defined in
[documentation/link_protocol.md](../documentation/link_protocol.md).

It runs on the laptop for now, and moves to the Pi 5 later. It uses Python's
standard library only, so the machine running it needs Python 3.11 or later
and nothing else. pytest is needed only for the tests.

## Layout

Each module has one job, and only `link.py` touches the network:

| Module | Job |
| ------ | --- |
| `kepler_ground/packets.py` | Encodes TCs and decodes and checks TM. No I/O. The Python twin of `app/src/link_packet.c`. |
| `kepler_ground/link.py` | The UDP socket to the STM32, the sequence counts, and receive check 1 (the sender's address) |
| `kepler_ground/daemon.py` | Sends a Keep-alive every second, keeps the latest Status, notices when the STM32 goes quiet, and answers the CLI |
| `kepler_ground/control.py` | The local control socket between the CLI and the daemon |
| `kepler_ground/cli.py` | The `kepler-ground` command |

```text
kepler-ground status ─┐
kepler-ground on 1  ──┼── control socket ──▶ daemon ── UDP 5005 ──▶ STM32
kepler-ground off 1 ──┘   (Unix, JSON)         │
                                                └── Keep-alive every 1 s
```

Only the daemon opens UDP port 5005, so the CLI can run any number of times
while the daemon keeps the link and its sequence counts. The control socket is
`$XDG_RUNTIME_DIR/kepler-ground.sock`, readable only by your user.

## Setup with uv

[uv](https://docs.astral.sh/uv/) manages the Python environment. It makes an
ordinary virtual environment in `ground_station/.venv` (not committed),
installs this package into it, and installs pytest from the versions pinned in
`uv.lock` (committed).

Install uv once, with its installer or `pipx install uv`, then:

```sh
cd ground_station
uv sync                      # makes .venv and installs everything
uv run kepler-ground daemon  # runs inside .venv, no activate needed
```

`uv run` checks that `.venv` matches `uv.lock` before each run, and fixes it
if not. If you prefer, `source .venv/bin/activate` works as with virtualenv,
and then `kepler-ground` runs directly.

## Use

Start the daemon in one terminal and leave it running:

```sh
uv run kepler-ground daemon
```

It logs the STM32 being found or lost, input and output changes, and every
command acknowledgement. Then, from another terminal:

| Command | Does |
| ------- | ---- |
| `uv run kepler-ground status` | Shows the latest Status: inputs, outputs, command counts, uptime |
| `uv run kepler-ground on 1 3` | Turns outputs 1 and 3 on |
| `uv run kepler-ground off 3` | Turns output 3 off |
| `uv run kepler-ground set 0x05 0x01` | Set outputs with a raw mask and value |

`on`, `off` and `set` wait up to 1 s for the STM32's acknowledgement, and exit
with status 1 if it rejects the command or doesn't answer.

The STM32 logs its side, such as `Link: ground station found` and each
command it carries out, to SystemView's Terminal window while SystemView is
recording. See [Messages the firmware
logs](../documentation/tracing_systemview.md#messages-the-firmware-logs).

The STM32's address and the port default to the values in `app/inc/link.h`.
`daemon --stm32 <address>` overrides the address.

## Tests

```sh
uv run pytest       # from ground_station/
make test           # from the repo root: the C tests, then these
```

- `tests/test_packets.py` checks `packets.py` against
  [tests/vectors/link_protocol.json](../tests/vectors/link_protocol.json),
  the same file the C unit tests read, so both ends agree on the bytes.
- `tests/test_daemon.py` runs the daemon against a fake STM32 on localhost.
  The fake uses 127.0.0.2, so a datagram from 127.0.0.1 tests the address
  check.
