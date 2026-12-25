import json
from typing import Any

import pytest
from fakes import Board, PortInfo

from link import encode, text


def test_only_board_usb_ids_are_opened() -> None:
    board = Board([PortInfo("COM3", 0x1234), PortInfo("COM4", None)])
    board.link.poll()
    assert board.serials == []
    board.ports.append(PortInfo("COM9", 0x303A))
    board.wait(60)
    assert board.serial.port == "COM9"


def test_dtr_and_rts_are_off_before_the_port_opens() -> None:
    board = Board()
    board.link.poll()
    assert board.serial.opened_with == (False, False)
    assert board.serial.baudrate == 115200


def test_says_hi_every_two_seconds_until_hello_and_nothing_else() -> None:
    board = Board()
    board.link.poll()
    assert not board.link.send({"t": "stats"})
    board.wait(1)
    board.wait(1.1)
    assert board.received() == [{"t": "hi", "v": 1}] * 2
    board.says({"t": "hello", "v": 1})
    board.wait(5)
    assert board.received() == []
    assert board.link.send({"t": "stats"})


def test_boot_noise_bad_lines_and_long_lines_are_dropped() -> None:
    board = Board()
    seen: list[dict[str, Any]] = []
    board.link.on_message = seen.append
    board.connect()
    board.serial.incoming = (
        b"ets Jul 29 \xff\xfe\r\n[1]\n"
        + b"x" * 3000
        + b'\n{"t":"btn","k":"mic"}\r\n'
        + b'{"t":"btn","k":"'
        + b"a" * 2100
        + b'"}\n'
        + b"[" * 1000
        + b"\n"
    )
    board.says()
    for _ in range(10):
        board.link.poll()
    assert seen == [{"t": "btn", "k": "mic"}]


def test_messages_before_hello_are_ignored() -> None:
    board = Board()
    seen: list[dict[str, Any]] = []
    board.link.on_message = seen.append
    board.link.poll()
    board.says({"t": "btn", "k": "lock"}, {"t": "hello", "v": 2})
    assert seen == [] and not board.link.ready


def test_hello_triggers_resend_every_time() -> None:
    board = Board()
    calls: list[int] = []
    board.link.on_hello = lambda: calls.append(1)
    board.connect()
    board.says({"t": "hello", "v": 1})
    assert len(calls) == 2


def test_reconnects_with_backoff_after_unplug() -> None:
    board = Board()
    board.connect()
    board.serial.broken = True
    board.link.poll()
    assert board.serial.closed and not board.link.ready
    board.wait(0.5)
    assert len(board.serials) == 1
    board.busy = True
    waits = []
    for _ in range(7):
        count, start = len(board.serials), board.clock.now
        while len(board.serials) == count:
            board.wait(0.5)
        waits.append(board.clock.now - start)
    assert waits[1:] == [2, 4, 8, 16, 30, 30]


def test_silent_port_is_dropped_and_the_next_one_tried() -> None:
    board = Board([PortInfo("COM7", 0x1A86), PortInfo("COM8", 0x10C4)])
    board.link.poll()
    board.wait(10.1)
    assert board.serial.closed
    board.wait(1.1)
    assert board.serial.port == "COM8"


def test_alert_is_retried_three_times_then_given_up() -> None:
    board = Board()
    board.connect()
    board.link.alert("a1", "Chat")
    for _ in range(8):
        board.wait(1.0)
    assert len(board.received("alert")) == 4


def test_alerts_go_one_at_a_time_and_acks_match_by_id() -> None:
    board = Board()
    board.connect()
    board.link.alert("a1", "One")
    board.link.alert("b2", "Two")
    assert [m["id"] for m in board.received("alert")] == ["a1"]
    board.says({"t": "ack", "id": "zz"}, {"t": "ack"})
    assert board.received("alert") == []
    board.says({"t": "ack", "id": "a1"})
    assert [m["id"] for m in board.received("alert")] == ["b2"]
    board.says({"t": "ack", "id": "a1"})
    board.wait(1.1)
    assert [m["id"] for m in board.received("alert")] == ["b2"]
    board.says({"t": "ack", "id": "b2"})
    board.wait(2)
    assert board.received("alert") == []


def test_cleared_alert_is_not_retried_or_sent() -> None:
    board = Board()
    board.connect()
    board.link.alert("a1", "One")
    board.link.alert("b2", "Two")
    board.link.clear("b2")
    board.link.clear("a1")
    board.received()
    board.wait(1.1)
    board.wait(1.1)
    assert board.received("alert") == []


def test_alert_text_is_cleaned_and_cut() -> None:
    board = Board()
    board.connect()
    board.link.alert("a1", "Caf\u00e9\n" + "n" * 40, True)
    (message,) = board.received("alert")
    assert message["name"] == "Caf??" + "n" * 19
    assert message["opens"] is True


def test_encode_is_one_utf8_line_within_the_limit() -> None:
    assert encode({"t": "x", "d": "\u00b0"}) == '{"t":"x","d":"\u00b0"}\n'.encode()
    assert json.loads(encode({"t": "x"})) == {"t": "x"}
    with pytest.raises(ValueError):
        encode({"t": "x" * 2100})
    assert text("ok~", 8) == "ok~"


def test_notes_wait_until_no_alert_is_queued() -> None:
    board = Board()
    board.link.note("early", "dropped")
    board.connect()
    board.link.alert("a1", "One")
    board.link.alert("b2", "Two")
    board.link.note("site", "n" * 60)
    board.link.send_notes()
    assert [m["t"] for m in board.received()][-1] == "alert"
    board.says({"t": "ack", "id": "a1"})
    board.link.send_notes()
    assert [m["t"] for m in board.received()] == ["alert", "note"]
    board.says({"t": "ack", "id": "b2"})
    board.wait(6)
    board.link.note("site", "n" * 60)
    board.link.send_notes()
    (note,) = board.received("note")
    assert note == {"t": "note", "name": "site", "line": "n" * 40}


def test_a_write_failure_mid_read_stops_the_rest_of_that_read() -> None:
    board = Board()
    board.link.poll()

    def fail() -> None:
        board.serial.broken = True
        board.link.send({"t": "audio"})

    board.link.on_hello = fail
    board.serial.incoming = b'{"t":"hello","v":1}\n' * 2
    board.serial.read = lambda size: board.serial.incoming  # type: ignore[method-assign]
    board.serial.broken = False
    board.link.poll()
    assert not board.link.connected and not board.link.ready


def test_backoff_survives_a_very_long_unplug() -> None:
    board = Board([])
    for _ in range(1100):
        board.wait(31)
    board.ports.append(PortInfo("COM7", 0x1A86))
    board.wait(31)
    assert board.link.connected


def test_a_board_plugged_back_in_is_found_within_seconds() -> None:
    board = Board([])
    for _ in range(600):
        board.wait(1)
    board.ports.append(PortInfo("COM7", 0x1A86))
    board.wait(2.1)
    assert board.link.connected


def test_dismissed_alert_is_neither_retried_nor_sent_later() -> None:
    board = Board()
    board.connect()
    board.link.alert("a1", "One")
    board.link.alert("b2", "Two")
    board.received()
    board.link.dismiss("b2")
    board.link.dismiss("a1")
    board.wait(1.1)
    board.wait(1.1)
    assert board.received() == []


def test_a_board_silent_for_15_seconds_is_reconnected() -> None:
    board = Board()
    board.connect()
    for _ in range(4):
        board.wait(5)
        board.says({"t": "up"})
    board.wait(14.9)
    assert board.link.ready
    board.wait(0.2)
    assert board.serial.closed and not board.link.connected
    board.wait(1.1)
    assert len(board.serials) == 2 and board.link.connected


def sent_notes(board: Board, seconds: float) -> list[tuple[float, str]]:
    start, found = board.clock.now, []
    for _ in range(int(seconds * 2) + 1):
        board.link.send_notes()
        found += [(board.clock.now - start, m["name"]) for m in board.received("note")]
        board.wait(0.5)
        board.says({"t": "up"})
    return found


def test_notes_are_spaced_six_seconds_or_twelve_after_a_hot_one() -> None:
    board = Board()
    board.connect()
    board.link.note("one", "x")
    board.link.note("two", "x", True)
    board.link.note("three", "x")
    assert sent_notes(board, 30) == [(0, "one"), (6, "two"), (18, "three")]


def test_hot_is_sent_only_when_hot() -> None:
    board = Board()
    board.connect()
    board.link.note("one", "x", True)
    board.link.send_notes()
    board.wait(12)
    board.link.note("two", "x")
    board.link.send_notes()
    first, second = board.received("note")
    assert first["hot"] is True and "hot" not in second


def test_waiting_notes_keep_five_with_the_newest_hot_ones_first_to_stay() -> None:
    board = Board()
    board.connect()
    for n in range(1, 4):
        board.link.note(f"hot{n}", "x", True)
    for n in range(1, 8):
        board.link.note(f"plain{n}", "x")
    names = [name for _, name in sent_notes(board, 60)]
    assert names == ["hot1", "hot2", "hot3", "plain6", "plain7"]
    board.wait(12)
    for n in range(1, 8):
        board.link.note(f"hot{n}", "x", True)
    board.link.note("late", "x")
    names = [name for _, name in sent_notes(board, 70)]
    assert names == ["hot3", "hot4", "hot5", "hot6", "hot7"]
