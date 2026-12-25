"""A made-up LLM server behind the real proxy, on ports of this PC."""

import http.client
import socket
import threading
import time
from collections.abc import Iterator
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer

import pytest

from ai_proxy import Flag, Proxies
from ai_status import AiStatus
from config import Source


class Model(BaseHTTPRequestHandler):
    protocol_version = "HTTP/1.1"
    go = threading.Event()
    got: list[tuple[str, bytes, str | None]] = []

    def do_GET(self) -> None:
        self.plain(200, b'{"models":[]}')

    def do_POST(self) -> None:
        if self.headers.get("Transfer-Encoding"):
            body = b""
            while size := int(self.rfile.readline(), 16):
                body += self.rfile.read(size)
                self.rfile.readline()
            self.rfile.readline()
        else:
            body = self.rfile.read(int(self.headers["Content-Length"]))
        self.got.append((self.path, body, self.headers.get("Authorization")))
        if body == b"bad":
            self.plain(500, b"no")
            return
        self.send_response(200)
        self.send_header("Content-Type", "text/event-stream")
        self.send_header("Transfer-Encoding", "chunked")
        self.end_headers()
        self.wfile.write(b"5\r\nfirst\r\n")
        self.go.wait(5)
        if body == b"cut":
            self.close_connection = True
            return
        for _ in range(200 if body == b"long" else 1):
            self.wfile.write(b"6\r\nsecond\r\n")
        self.wfile.write(b"0\r\n\r\n")

    def plain(self, status: int, body: bytes) -> None:
        self.send_response(status)
        self.send_header("Content-Length", str(len(body)))
        self.end_headers()
        self.wfile.write(body)

    def log_message(self, format: str, *args: object) -> None:
        return None


class Setup:
    def __init__(self, target: int) -> None:
        source = Source("chat", "Chat", server=f"http://127.0.0.1:{target}")
        self.ai = AiStatus((source,))
        self.proxies = Proxies((source,), self.ai, settle=0)
        self.proxies.start()
        self.port = self.proxies.ports[0]

    def state(self) -> str:
        return self.ai.sessions()[0].state

    def becomes(self, state: str) -> bool:
        deadline = time.monotonic() + 5
        while self.state() != state and time.monotonic() < deadline:
            time.sleep(0.01)
        return self.state() == state

    def ask(
        self, body: object = b"hi", path: str = "/v1/chat/completions", method: str = "POST"
    ) -> tuple[http.client.HTTPConnection, http.client.HTTPResponse]:
        connection = http.client.HTTPConnection("127.0.0.1", self.port, timeout=5)
        connection.request(method, path, body, {"Authorization": "Bearer k"})  # type: ignore[arg-type]
        return connection, connection.getresponse()


@pytest.fixture
def setup() -> Iterator[Setup]:
    Model.go.clear()
    Model.got.clear()
    server = ThreadingHTTPServer(("127.0.0.1", 0), Model)
    server.daemon_threads = True
    server.handle_error = lambda *_: None  # type: ignore[method-assign]
    threading.Thread(target=server.serve_forever, daemon=True).start()
    setup = Setup(server.server_port)
    yield setup
    Model.go.set()
    setup.proxies.stop()
    server.shutdown()
    server.server_close()


def test_a_stream_passes_through_as_it_comes_and_raises_the_flags(setup: Setup) -> None:
    connection, answer = setup.ask()
    assert answer.read1(100) == b"first"  # before the model has finished
    assert setup.state() == "work"
    Model.go.set()
    assert answer.read() == b"second"
    assert answer.headers["Content-Type"] == "text/event-stream"
    assert setup.becomes("done")
    assert Model.got == [("/v1/chat/completions", b"hi", "Bearer k")]
    connection.close()


def test_a_chunked_request_arrives_whole(setup: Setup) -> None:
    Model.go.set()
    connection, answer = setup.ask(iter([b"one", b"two"]), "/api/chat?x=1")
    assert answer.read() == b"firstsecond"
    assert Model.got[0][:2] == ("/api/chat?x=1", b"onetwo")
    connection.close()


def test_other_requests_raise_nothing(setup: Setup) -> None:
    connection, answer = setup.ask(None, "/api/tags", "GET")
    assert answer.read() == b'{"models":[]}'
    connection.close()
    Model.go.set()
    setup.ask(b"hi", "/v1/embeddings")[1].read()
    time.sleep(0.05)
    assert setup.state() == "idle"


def test_errors_and_broken_answers_are_stopped(setup: Setup) -> None:
    assert setup.ask(b"bad")[1].status == 500
    assert setup.becomes("fail")
    Model.go.set()
    connection, answer = setup.ask(b"cut")
    with pytest.raises(http.client.IncompleteRead):
        answer.read()
    assert setup.becomes("fail")
    connection.close()


def test_a_program_that_hangs_up_leaves_no_flag(setup: Setup) -> None:
    connection, answer = setup.ask(b"long")
    assert answer.read1(100) == b"first"
    assert connection.sock is None or connection.close() is None
    answer.close()
    Model.go.set()
    assert setup.becomes("idle")


def test_no_server_behind_it_is_stopped() -> None:
    with socket.socket() as unused:
        unused.bind(("127.0.0.1", 0))
        setup = Setup(unused.getsockname()[1])
        assert setup.ask()[1].status == 502
        assert setup.becomes("fail")
        setup.proxies.stop()


def test_a_web_page_under_another_name_is_refused(setup: Setup) -> None:
    connection = http.client.HTTPConnection("127.0.0.1", setup.port, timeout=5)
    connection.request("POST", "/api/chat", b"hi", {"Host": "example.com"})
    assert connection.getresponse().status == 403 and not Model.got
    connection.close()


def test_answers_close_together_are_one_job() -> None:
    said: list[str] = []
    flag = Flag(said.append, 0.15)
    flag.begin()
    flag.begin()
    flag.end("ready")
    flag.end("ready")
    flag.begin()  # the next step of the same job
    time.sleep(0.25)
    assert said == ["working"] * 3
    flag.end("ready")
    time.sleep(0.35)
    assert said == ["working"] * 3 + ["ready"]
