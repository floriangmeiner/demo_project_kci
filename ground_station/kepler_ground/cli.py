"""Command line: kepler-ground <command>.

    kepler-ground daemon          run the ground station (keep it running)
    kepler-ground status          show the latest Status from the STM32
    kepler-ground watch           show each Status as it arrives
    kepler-ground on 1 3          turn outputs 1 and 3 on
    kepler-ground off 3           turn output 3 off
    kepler-ground set 0x03 0x01   Set outputs with a raw mask and value

Every command but daemon asks the running daemon over the control socket.
"""
from __future__ import annotations

import argparse
import json
import logging
import sys

from pathlib import Path

from . import control, link, packets

# keys/ at the repo root, where `make keys` writes them
KEYS_DIR = Path(__file__).resolve().parents[2] / "keys"


def load_keys(directory: Path):
    """The ground station's private key and the STM32's public key, from
    the raw 32-byte files `make keys` writes."""
    from cryptography.hazmat.primitives.asymmetric.ed25519 import (
        Ed25519PrivateKey,
        Ed25519PublicKey,
    )
    ground = Ed25519PrivateKey.from_private_bytes(
        (directory / "ground.seed").read_bytes())
    device = Ed25519PublicKey.from_public_bytes(
        (directory / "device_test.pub").read_bytes())
    return ground, device


def _bits(mask: int) -> str:
    """0x05 -> '1 3': the I/O numbers set in mask."""
    on = [str(n) for n in range(1, packets.IO_COUNT + 1)
          if mask & packets.io_bit(n)]
    return " ".join(on) if on else "none"


def cmd_daemon(args: argparse.Namespace) -> int:
    from .daemon import GroundStation

    logging.basicConfig(
        level=logging.DEBUG if args.verbose else logging.INFO,
        format="%(asctime)s %(levelname)-7s %(message)s",
    )
    try:
        ground_key, device_public = load_keys(args.keys)
    except (OSError, ValueError) as e:
        print(f"Can't read the link keys in {args.keys}: {e}\n"
              "Run `make keys` from the repo root.", file=sys.stderr)
        return 1
    try:
        gs = GroundStation(link.Link(args.stm32, args.port), ground_key,
                           device_public)
    except OSError as e:
        print(f"Can't open UDP port {args.port}: {e}", file=sys.stderr)
        return 1
    try:
        gs.run_forever()
    except RuntimeError as e:   # another daemon is running
        print(e, file=sys.stderr)
        gs.link.close()
        return 1
    return 0


def _security(counts: dict) -> str:
    """One side's security counters, as the status command prints them."""
    return (f"{counts['bad_tags']} bad tags, {counts['replays']} replays, "
            f"{counts['failed_handshakes']} failed handshakes")


def cmd_status(args: argparse.Namespace) -> int:
    reply = control.request({"cmd": "status"})
    if args.json:
        print(json.dumps(reply, indent=2))
        return 0
    s = reply["status"]
    print(f"STM32:     {'present' if reply['stm32_present'] else 'LOST'}")
    print(f"Session:   {'up' if reply['session'] else 'none'}")
    print(f"Security:  ground {_security(reply)}")
    if s is None:
        print("No Status received yet")
        return 0
    print(f"           STM32  {_security(s)}")
    print(f"Inputs:    0x{s['inputs']:02x}  on: {_bits(s['inputs'])}")
    print(f"Outputs:   0x{s['outputs']:02x}  on: {_bits(s['outputs'])}")
    print(f"Commands:  {s['cmds_accepted']} accepted, "
          f"{s['cmds_rejected']} rejected")
    print(f"Uptime:    {s['uptime_ms'] / 1000:.1f} s  "
          f"(Status {s['age_s']:.1f} s old, seq {s['seq']})")
    print(f"Link:      {reply['status_gaps']} Status gaps, "
          f"{reply['discarded']} TM discarded")
    return 0


def cmd_watch(args: argparse.Namespace) -> int:
    from .watch import HEADER, LEGEND, WatchView

    view = WatchView()
    print(LEGEND)
    print(HEADER, flush=True)
    try:
        for event in control.stream({"cmd": "watch"}):
            for line in view.feed(event):
                print(line, flush=True)
    except KeyboardInterrupt:
        pass
    return 0


def _send_set(mask: int, value: int) -> int:
    reply = control.request({"cmd": "set", "mask": mask, "value": value})
    if not reply["ok"]:
        print(f"Failed: {reply['error']}", file=sys.stderr)
        return 1
    print(f"Accepted (seq {reply['seq']})")
    return 0


def cmd_set(args: argparse.Namespace) -> int:
    return _send_set(args.mask, args.value)


def cmd_on_off(args: argparse.Namespace) -> int:
    mask = 0
    for n in args.outputs:
        mask |= packets.io_bit(n)
    return _send_set(mask, mask if args.command == "on" else 0)


def _int(text: str) -> int:
    return int(text, 0)   # accepts 3, 0x03 and 0b11


def _output(text: str) -> int:
    n = int(text)
    packets.io_bit(n)     # raises ValueError if not 1 to 6
    return n


def main(argv: list[str] | None = None) -> int:
    p = argparse.ArgumentParser(prog="kepler-ground",
                                description="Ground station for the STM32 "
                                            "telemetry link.")
    sub = p.add_subparsers(dest="command", required=True)

    d = sub.add_parser("daemon", help="run the ground station")
    d.add_argument("--stm32", default=link.STM32_IP,
                   help=f"the STM32's address (default {link.STM32_IP})")
    d.add_argument("--port", type=int, default=link.UDP_PORT,
                   help=f"UDP port on both ends (default {link.UDP_PORT})")
    d.add_argument("--keys", type=Path, default=KEYS_DIR,
                   help="directory with ground.seed and device_test.pub "
                        f"(default {KEYS_DIR})")
    d.add_argument("-v", "--verbose", action="store_true")
    d.set_defaults(func=cmd_daemon)

    s = sub.add_parser("status", help="show the latest Status")
    s.add_argument("--json", action="store_true", help="print the raw reply")
    s.set_defaults(func=cmd_status)

    w = sub.add_parser("watch", help="show each Status as it arrives, "
                                     "until Ctrl-C")
    w.set_defaults(func=cmd_watch)

    for name in ("on", "off"):
        o = sub.add_parser(name, help=f"turn outputs {name}")
        o.add_argument("outputs", nargs="+", type=_output,
                       metavar="N", help="output number, 1 to 6")
        o.set_defaults(func=cmd_on_off)

    t = sub.add_parser("set", help="Set outputs with a raw mask and value")
    t.add_argument("mask", type=_int)
    t.add_argument("value", type=_int)
    t.set_defaults(func=cmd_set)

    args = p.parse_args(argv)
    try:
        return args.func(args)
    except ConnectionError as e:
        print(e, file=sys.stderr)
        return 1
