"""Asks a local Ollama which models it has loaded."""

import http.client
import json
from typing import Any

OLLAMA_AT = ("127.0.0.1", 11434)


def ollama_models() -> list[dict[str, Any]]:
    # Plain http.client: urllib would set up TLS certificates on every call.
    connection = http.client.HTTPConnection(*OLLAMA_AT, timeout=2)
    try:
        connection.request("GET", "/api/ps")
        reply = connection.getresponse()
        if reply.status != 200:
            raise OSError(f"status {reply.status}")
        return list(json.loads(reply.read(1_000_000))["models"])
    finally:
        connection.close()
