"""kepler_ground.watch: the lines printed for each watch event."""
from kepler_ground.watch import HEADER, LATE_MS, STALE_MS, WatchView

T0 = 1_700_000_000.0


def status(**kw):
    e = dict(type="status", time=T0, interval_ms=500, missed=0,
             restarted=False, seq=1, uptime_ms=5000, inputs=0x10,
             outputs=0, cmds_accepted=0, cmds_rejected=0,
             bad_tags=0, replays=0, failed_handshakes=0,
             ground=dict(bad_tags=0, replays=0, failed_handshakes=0))
    e.update(kw)
    return e


def idle(age_ms):
    return dict(type="idle", time=T0, age_ms=age_ms)


def body(line: str) -> str:
    """The line without its timestamp, which depends on the time zone."""
    return line[14:]


def test_first_status_has_no_intervals_or_changes():
    [line] = WatchView().feed(status(interval_ms=None, seq=42))
    assert body(line) == ("seq    42                  IN 0 0 0 0 1 0  "
                          "OUT 0 0 0 0 0 0  SEC 0/0/0")


def test_both_intervals_are_shown():
    v = WatchView()
    v.feed(status(uptime_ms=5000))
    [line] = v.feed(status(seq=2, uptime_ms=5500, interval_ms=762))
    assert body(line).startswith("seq     2    +500    +762  IN ")


def test_columns_line_up_with_header():
    v = WatchView()
    v.feed(status(uptime_ms=5000))
    [line] = v.feed(status(seq=2, uptime_ms=5500, interval_ms=762))
    assert line.index("IN ") == HEADER.index("IN ")
    assert line.index("OUT ") == HEADER.index("OUT ")
    assert line.index("SEC ") == HEADER.index("SEC ")
    assert line.index("+500") + 4 == HEADER.index("stm32") + 5
    assert line.index("+762") + 4 == HEADER.index("rx") + 2


def test_stm32_interval_survives_uptime_wrap():
    v = WatchView()
    v.feed(status(uptime_ms=(1 << 32) - 200))
    [line] = v.feed(status(seq=2, uptime_ms=300, interval_ms=777))
    assert body(line).startswith("seq     2    +500    +777  IN ")


def test_changes_are_named():
    v = WatchView()
    v.feed(status())
    [line] = v.feed(status(seq=2, inputs=0x14, outputs=0x01))
    assert line.endswith("in 3 on, out 1 on")
    [line] = v.feed(status(seq=3, inputs=0x10, outputs=0x01))
    assert line.endswith("in 3 off")


def test_unchanged_status_has_no_notes():
    v = WatchView()
    v.feed(status())
    [line] = v.feed(status(seq=2))
    assert line.endswith("OUT 0 0 0 0 0 0  SEC 0/0/0")


def test_late_only_past_the_limit():
    v = WatchView()
    v.feed(status(uptime_ms=0))
    assert "LATE" not in v.feed(status(uptime_ms=500,
                                       interval_ms=LATE_MS))[0]
    assert "LATE" in v.feed(status(uptime_ms=1000,
                                   interval_ms=LATE_MS + 1))[0]


def test_stm32_late_only_past_the_limit():
    v = WatchView()
    v.feed(status(uptime_ms=0))
    assert "LATE" not in v.feed(status(uptime_ms=LATE_MS))[0]


def test_late_on_arrival_only_is_the_network():
    v = WatchView()
    v.feed(status(uptime_ms=0))
    [line] = v.feed(status(uptime_ms=500, interval_ms=800))
    assert line.endswith("LATE (network)")


def test_late_by_the_stm32_clock_is_the_stm32():
    v = WatchView()
    v.feed(status(uptime_ms=0))
    [line] = v.feed(status(uptime_ms=LATE_MS + 1, interval_ms=500))
    assert line.endswith("LATE (STM32)")


def test_late_without_stm32_interval_is_unattributed():
    # The first Status after a restart has no STM32 interval to compare
    v = WatchView()
    v.feed(status(uptime_ms=9000))
    [line] = v.feed(status(uptime_ms=100, restarted=True, interval_ms=900))
    assert line.endswith("STM32 RESTARTED, up 100 ms, LATE")


def test_missed_packets_are_shown():
    [line] = WatchView().feed(status(missed=2))
    assert line.endswith("2 MISSED")


def test_restart_is_shown_without_changes():
    v = WatchView()
    v.feed(status(inputs=0x14))
    [line] = v.feed(status(seq=0, uptime_ms=300, restarted=True,
                           inputs=0x10))
    assert line.endswith("STM32 RESTARTED, up 300 ms")


def test_stale_shown_once_a_second_then_cleared():
    v = WatchView()
    v.feed(status())
    assert v.feed(idle(STALE_MS - 1)) == []
    [line] = v.feed(idle(STALE_MS))
    assert body(line) == f"STALE: no Status for {STALE_MS} ms"
    assert v.feed(idle(STALE_MS + 999)) == []
    assert len(v.feed(idle(STALE_MS + 1000))) == 1

    again, line = v.feed(status(uptime_ms=9000, interval_ms=4000))
    assert body(again) == "Status again after 4000 ms"
    assert line.endswith("LATE (STM32)")
    assert v.feed(idle(100)) == []


def test_idle_before_any_status_prints_nothing():
    assert WatchView().feed(idle(None)) == []


# --- Security counters --------------------------------------------------------

def test_stm32_counters_are_shown():
    [line] = WatchView().feed(status(bad_tags=3, replays=2,
                                     failed_handshakes=1))
    assert line.endswith("SEC 3/2/1")   # the first line marks nothing


def test_stm32_counter_going_up_is_marked():
    v = WatchView()
    v.feed(status(bad_tags=3))
    [line] = v.feed(status(seq=2, uptime_ms=5500, bad_tags=5, replays=1))
    assert line.endswith("STM32 BAD TAGS +2, STM32 REPLAYS +1")


def test_unchanged_counters_mark_nothing():
    v = WatchView()
    v.feed(status(bad_tags=3))
    [line] = v.feed(status(seq=2, uptime_ms=5500, bad_tags=3))
    assert line.endswith("SEC 3/0/0")


def test_stm32_restart_is_not_a_drop_or_a_rise():
    v = WatchView()
    v.feed(status(bad_tags=3, uptime_ms=90_000))
    [line] = v.feed(status(seq=0, uptime_ms=600, restarted=True,
                           failed_handshakes=1))
    assert "FAILED HANDSHAKES" not in line
    assert "SEC 0/0/1" in line


def test_ground_counter_going_up_is_marked():
    v = WatchView()
    v.feed(status())
    ground = dict(bad_tags=0, replays=0, failed_handshakes=1)
    [line] = v.feed(status(seq=2, uptime_ms=5500, ground=ground))
    assert line.endswith("GROUND FAILED HANDSHAKES +1")


def test_ground_counter_is_marked_across_a_restart():
    v = WatchView()
    v.feed(status(uptime_ms=90_000))
    ground = dict(bad_tags=1, replays=0, failed_handshakes=0)
    [line] = v.feed(status(seq=0, uptime_ms=600, restarted=True,
                           ground=ground))
    assert "GROUND BAD TAGS +1" in line
