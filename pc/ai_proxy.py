"""Stands in front of an LLM server and raises flags from the traffic alone.

Programs talk to the listen port instead of the server's own. Requests and answers pass
straight through; nothing in them is read, kept or logged. An answer that has been sent
in full is "ready". It works with Ollama, LM Studio, llama.cpp and other servers that
speak the OpenAI or Anthropic API.
"""

import http.client
import logging
import threading
from collections.abc import Callable, Iterator, Sequence
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from typing import Any
from urllib.parse import urlsplit

from ai_status import AiStatus, local_host
from config import Source

log = logging.getLogger("deskdeck.proxy")

# The ends of the addresses that make a model write. Lists, downloads and embeddings do not count.
WRITING = (
    "/api/generate",
    "/api/chat",
    "/api/v1/chat",
    "/completions",
    "/completion",
    "/responses",
    "/messages",
)
_HOP = {
    "connection", "keep-alive", "proxy-authenticate", "proxy-authorization", "proxy-connection",
    "te", "trailer", "transfer-encoding", "upgrade",
}  # fmt: skip
_CONNECT_WITHIN = 10.0
_CHUNK = 65536


class Flag:
    """One AI's flag. Several answers at once, or one right after another, are one job."""

    def __init__(self, report: Callable[[str], None], settle: float) -> None:
        self._report = report
        self._settle = settle
        self._lock = threading.Lock()
        self._running = 0
        self._timer: threading.Timer | None = None

    def begin(self) -> None:
        with self._lock:
            self._running += 1
            self._drop_timer()
            self._report("working")

    def end(self, state: str) -> None:
        with self._lock:
            self._running -= 1
            if self._running:
                return
            self._drop_timer()
            if not self._settle:
                self._report(state)
                return
            timer = threading.Timer(self._settle, self._settled, (state,))
            timer.daemon = True
            self._timer = timer
            timer.start()

    def _settled(self, state: str) -> None:
        with self._lock:
            # A timer that fired as a new request came in was already replaced by None.
            if self._timer is threading.current_thread():
                self._timer = None
                self._report(state)

    def _drop_timer(self) -> None:
        if self._timer:
            self._timer.cancel()
            self._timer = None


class Proxies:
    """One listener for each source that names a server."""

    def __init__(self, sources: Sequence[Source], status: AiStatus, settle: float = 2.0) -> None:
        self._sources = [source for source in sources if source.server]
        self._status = status
        self._settle = settle
        self._servers: list[_Server] = []

    @property
    def ports(self) -> list[int]:
        return [server.server_port for server in self._servers]

    def start(self) -> None:
        for source in self._sources:
            try:
                server = _Server(("127.0.0.1", source.listen), _Handler)
            except OSError:
                log.error("port %s is taken: one AI server is not watched", source.listen)
                continue
            parts = urlsplit(source.server)
            server.target = (parts.hostname or "", parts.port or 80)
            server.flag = Flag(self._reporter(source.id), self._settle)
            threading.Thread(target=server.serve_forever, name="ai-proxy", daemon=True).start()
            self._servers.append(server)

    def _reporter(self, source_id: str) -> Callable[[str], None]:
        return lambda state: self._status.report(source_id, state)

    def stop(self) -> None:
        for server in self._servers:
            server.shutdown()
            server.server_close()
        self._servers.clear()


class _Server(ThreadingHTTPServer):
    daemon_threads = True
    allow_reuse_address = False
    target: tuple[str, int]
    flag: Flag

    def handle_error(self, request: Any, client_address: Any) -> None:
        log.info("a request broke off")


class _ClientGone(Exception):
    pass


class _Handler(BaseHTTPRequestHandler):
    server: _Server
    protocol_version = "HTTP/1.1"
    timeout = 60  # for the request itself; a slow answer may take as long as it likes

    def _pass_on(self) -> None:
        self.close_connection = True
        if not local_host(self.headers.get("Host")):
            self._refuse(403)
            return
        path = self.path.split("?", 1)[0].rstrip("/")
        if self.command != "POST" or not path.endswith(WRITING):
            self._exchange()
            return
        self.server.flag.begin()
        state = "stopped"
        try:
            state = self._exchange()
        finally:
            self.server.flag.end(state)

    do_GET = do_POST = do_PUT = do_PATCH = do_DELETE = do_HEAD = do_OPTIONS = _pass_on

    def _exchange(self) -> str:
        """Send the request on and the answer back. Returns how it ended, as a flag."""
        connection = http.client.HTTPConnection(*self.server.target, timeout=_CONNECT_WITHIN)
        try:
            try:
                connection.connect()
                connection.sock.settimeout(None)
                self._send_request(connection)
                answer = connection.getresponse()
            except _ClientGone:
                return "idle"
            except (OSError, http.client.HTTPException):
                self._refuse(502)
                return "stopped"
            return self._send_answer(answer)
        finally:
            connection.close()

    def _send_request(self, connection: http.client.HTTPConnection) -> None:
        connection.putrequest(self.command, self.path, skip_host=True, skip_accept_encoding=True)
        for name, value in self.headers.items():
            if name.lower() not in _HOP | {"expect"}:
                connection.putheader(name, value)
        chunked = "chunked" in self.headers.get("Transfer-Encoding", "").lower()
        if chunked:
            connection.putheader("Transfer-Encoding", "chunked")
        connection.putheader("Connection", "close")
        connection.endheaders()
        for piece in self._chunks() if chunked else self._body():
            connection.send(b"%x\r\n%b\r\n" % (len(piece), piece) if chunked else piece)
        if chunked:
            connection.send(b"0\r\n\r\n")

    def _body(self) -> Iterator[bytes]:
        left = int(self.headers.get("Content-Length") or 0)
        while left > 0:
            yield (piece := self._read(min(left, _CHUNK)))
            left -= len(piece)

    def _chunks(self) -> Iterator[bytes]:
        while True:
            try:
                size = int(self.rfile.readline(100).split(b";")[0], 16)
            except (OSError, ValueError):
                raise _ClientGone from None
            if size == 0:
                while self.rfile.readline(_CHUNK) not in (b"\r\n", b"\n", b""):
                    pass
                return
            yield self._read(size)
            self.rfile.readline(3)

    def _read(self, size: int) -> bytes:
        try:
            data = self.rfile.read(size)
        except OSError:
            data = b""
        if len(data) < size:
            raise _ClientGone
        return data

    def _send_answer(self, answer: http.client.HTTPResponse) -> str:
        chunked = answer.chunked and self.request_version == "HTTP/1.1"
        try:
            self.send_response_only(answer.status, answer.reason)
            for name, value in answer.getheaders():
                if name.lower() not in _HOP:
                    self.send_header(name, value)
            if chunked:
                self.send_header("Transfer-Encoding", "chunked")
            self.send_header("Connection", "close")
            self.end_headers()
            while True:
                try:
                    piece = answer.read1(_CHUNK)
                except (OSError, http.client.HTTPException):
                    return "stopped"  # without the last chunk, so the program can tell as well
                if not piece:
                    break
                self.wfile.write(b"%x\r\n%b\r\n" % (len(piece), piece) if chunked else piece)
            if chunked:
                self.wfile.write(b"0\r\n\r\n")
        except OSError:
            return "idle"  # the program hung up, such as a stop button
        cut_short = bool(answer.length) and self.command != "HEAD"
        return "ready" if answer.status < 400 and not cut_short else "stopped"

    def _refuse(self, status: int) -> None:
        try:
            self.send_response_only(status)
            self.send_header("Content-Length", "0")
            self.send_header("Connection", "close")
            self.end_headers()
        except OSError:
            pass

    def log_message(self, format: str, *args: object) -> None:
        return None
