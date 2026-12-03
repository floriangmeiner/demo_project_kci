"""Turns the daemon's watch events into terminal lines.

No I/O: feed() takes one event from the daemon and returns the lines to
print, so it's tested on its own. One line per Status:

    17:10:21.207  seq    42    +500    +762  IN 0 0 1 0 1 0  ...  LATE (network)

with two intervals since the previous Status, in ms:
  - stm32: by the STM32's uptime, so when it sent them;
  - rx:    by when they arrived here.
A late rx with a normal stm32 interval means the network held the packet
up, for example Wi-Fi power saving; a late stm32 interval means the
firmware did. While no Status arrives, a STALE line follows every second.
"""
from __future__ import annotations

import time

from . import packets

# From PLAN.md: the STM32 sends a Status every 500 ms
LATE_MS = 750
STALE_MS = 1500
STALE_REPEAT_MS = 1000

UPTIME_MOD = 1 << 32

HEADER = (f"{'time':<14}{'seq':<11}{'stm32':>6}  {'rx':>6}  "
          "IN 1 2 3 4 5 6  OUT 1 2 3 4 5 6")
LEGEND = ("stm32: ms since the last Status by the STM32's clock; "
          "rx: ms between arrivals here")


def _bits(byte: int) -> str:
    return " ".join("1" if byte & packets.io_bit(n) else "0"
                    for n in range(1, packets.IO_COUNT + 1))


def _changes(old: int, new: int, name: str) -> list[str]:
    return [f"{name} {n} {'on' if new & packets.io_bit(n) else 'off'}"
            for n in range(1, packets.IO_COUNT + 1)
            if (old ^ new) & packets.io_bit(n)]


def _clock(t: float) -> str:
    ms = int(t * 1000) % 1000
    return time.strftime("%H:%M:%S", time.localtime(t)) + f".{ms:03d}"


def _interval(ms: int | None) -> str:
    return "" if ms is None else f"+{ms}"


class WatchView:
    def __init__(self) -> None:
        self._last: dict | None = None
        self._stale_shown_at: int | None = None

    def feed(self, event: dict) -> list[str]:
        if event["type"] == "status":
            return self._status(event)
        if event["type"] == "idle":
            return self._idle(event)
        return []

    def _status(self, e: dict) -> list[str]:
        lines = []
        if self._stale_shown_at is not None:
            lines.append(f"{_clock(e['time'])}  Status again after "
                         f"{e['interval_ms']} ms")
            self._stale_shown_at = None

        old = self._last
        rx = e["interval_ms"]
        stm32 = (None if old is None or e["restarted"] else
                 (e["uptime_ms"] - old["uptime_ms"]) % UPTIME_MOD)
        line = (f"{_clock(e['time'])}  seq {e['seq']:5d}  "
                f"{_interval(stm32):>6}  {_interval(rx):>6}  "
                f"IN {_bits(e['inputs'])}  OUT {_bits(e['outputs'])}")

        notes = []
        if e["restarted"]:
            notes.append(f"STM32 RESTARTED, up {e['uptime_ms']} ms")
        if e["missed"]:
            notes.append(f"{e['missed']} MISSED")
        if stm32 is not None and stm32 > LATE_MS:
            notes.append("LATE (STM32)")
        elif rx is not None and rx > LATE_MS:
            notes.append("LATE" if stm32 is None else "LATE (network)")
        if old is not None and not e["restarted"]:
            notes += _changes(old["inputs"], e["inputs"], "in")
            notes += _changes(old["outputs"], e["outputs"], "out")
        if notes:
            line += "  " + ", ".join(notes)

        self._last = e
        lines.append(line)
        return lines

    def _idle(self, e: dict) -> list[str]:
        age = e["age_ms"]
        if age is None or age < STALE_MS:
            return []
        if (self._stale_shown_at is not None and
                age - self._stale_shown_at < STALE_REPEAT_MS):
            return []
        self._stale_shown_at = age
        return [f"{_clock(e['time'])}  STALE: no Status for {age} ms"]
