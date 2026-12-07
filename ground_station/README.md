# Ground station

The ground station's side of the link to the STM32: a daemon that owns the UDP
link, and a command line that asks it for Status and sends commands. The
packets are defined in
[documentation/link_protocol.md](../documentation/link_protocol.md).

It runs on the laptop for now, and moves to the Pi 5 later. It needs Python
3.11 or later and one package, `cryptography`, for the link's encryption and
signatures from Slice 3; `uv sync` installs it. pytest is needed only for the
tests.

## Layout

Each module has one job, and only `link.py` touches the network:

| Module | Job |
| ------ | --- |
| `kepler_ground/packets.py` | Encodes TCs and decodes and checks TM. No I/O. The Python twin of `app/src/link_packet.c`. |
| `kepler_ground/handshake.py` | The link handshake's key schedule and both sides of it, the ground station's and, for the tests, the STM32's. No I/O. Not used by the daemon yet. See [link_security.md](../documentation/link_security.md#handshake) |
| `kepler_ground/link.py` | The UDP socket to the STM32, the sequence counts, and receive check 1 (the sender's address) |
| `kepler_ground/daemon.py` | Sends a Keep-alive every second, keeps the latest Status, notices when the STM32 goes quiet, and answers the CLI |
| `kepler_ground/control.py` | The local control socket between the CLI and the daemon |
| `kepler_ground/watch.py` | Turns the daemon's stream of Status events into `watch` lines. No I/O. |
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
| `uv run kepler-ground watch` | Prints one line per Status as it arrives, until Ctrl-C |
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

## Watching the link

`watch` prints a line for each Status, and a STALE line every second while
none arrives. For example, with a button press and a delay on the network:

```text
time          seq        stm32      rx  IN 1 2 3 4 5 6  OUT 1 2 3 4 5 6
17:49:14.530  seq  6164    +385    +385  IN 0 0 1 0 0 1  OUT 0 0 0 0 0 0  in 3 on
17:49:15.030  seq  6165    +500    +500  IN 0 0 1 0 0 1  OUT 0 0 0 0 0 0
17:49:15.850  seq  6166    +500    +820  IN 0 0 1 0 0 1  OUT 0 0 0 0 0 0  LATE (network)
17:49:16.030  seq  6167    +500    +180  IN 0 0 1 0 0 1  OUT 0 0 0 0 0 0
```

Two intervals since the previous Status, in milliseconds, tell where a delay
comes from:

- **stm32:** by the uptime in each Status, so the time between the STM32
  sending them. About 500, or less when an input change sends one early.
- **rx:** the time between their arrival at the daemon.

| Note | Meaning |
| ---- | ------- |
| `LATE (network)` | rx over 750 ms, but stm32 normal: the packet was held up on the way |
| `LATE (STM32)` | stm32 over 750 ms: the firmware sent it late |
| `N MISSED` | N sequence counts skipped: packets lost |
| `STM32 RESTARTED` | The uptime went down: the STM32 rebooted, so no packets were lost |
| `in 3 on`, `out 1 off` | An input or output changed since the previous line |

Over Wi-Fi, expect some `LATE (network)` lines. On Dec 3, on the laptop's
Wi-Fi, every other Status often arrived up to 300 ms late while the STM32
sent them exactly 500 ms apart. Wi-Fi power saving is the likely cause, not
yet confirmed. A wired link, such as the Pi's direct cable, shouldn't show
it.

## Tests

```sh
uv run pytest       # from ground_station/
make test           # from the repo root: the C tests, then these
```

- `tests/test_packets.py` checks `packets.py` against
  [tests/vectors/link_protocol.json](../tests/vectors/link_protocol.json),
  the same file the C unit tests read, so both ends agree on the bytes.
- `tests/test_crypto_primitives.py` and `tests/test_handshake.py` check
  `cryptography` against published vectors and `handshake.py` against
  [tests/vectors/link_handshake.json](../tests/vectors/link_handshake.json),
  the same files as the C tests.
- `tests/test_daemon.py` runs the daemon against a fake STM32 on localhost.
  The fake uses 127.0.0.2, so a datagram from 127.0.0.1 tests the address
  check.
