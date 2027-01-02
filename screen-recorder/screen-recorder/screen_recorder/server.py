from __future__ import annotations

import json
import os
import secrets
import threading
from http.server import BaseHTTPRequestHandler, ThreadingHTTPServer
from pathlib import Path
from typing import Optional
from urllib.parse import urlparse


_MAX_CHUNK_BYTES = 16 * 1024 * 1024
_STATES = {"selecting", "recording", "paused", "stopping", "error", "finished", "cancelled"}


class CaptureServer:
    """Localhost-only receiver for browser MediaRecorder chunks."""

    def __init__(self, output_path: Path):
        self.output_path = Path(output_path).expanduser().resolve()
        self.part_path = self.output_path.with_name(self.output_path.name + ".part")
        self.token = secrets.token_urlsafe(24)
        self.state = "selecting"
        self.detail = "Waiting for a capture source."
        self.stop_requested = threading.Event()
        self.finished = threading.Event()
        self._lock = threading.Lock()
        self._writer = None
        self._bytes_written = 0
        self._server = self._make_server()
        self._thread: Optional[threading.Thread] = None

    @property
    def url(self) -> str:
        host, port = self._server.server_address
        return f"http://{host}:{port}/capture/{self.token}"

    @property
    def address(self) -> tuple[str, int]:
        host, port = self._server.server_address
        return host, port

    @property
    def bytes_written(self) -> int:
        with self._lock:
            return self._bytes_written

    def start(self) -> None:
        self.output_path.parent.mkdir(parents=True, exist_ok=True)
        self._thread = threading.Thread(target=self._server.serve_forever, daemon=True)
        self._thread.start()

    def request_stop(self) -> None:
        self.stop_requested.set()
        with self._lock:
            if self.state not in {"finished", "cancelled", "error"}:
                self.state = "stopping"
                self.detail = "Stop requested; waiting for the browser to finalize the recording."

    def close(self) -> None:
        self._close_writer()
        self._server.shutdown()
        self._server.server_close()
        if self._thread is not None:
            self._thread.join(timeout=3)

    def _make_server(self) -> ThreadingHTTPServer:
        session = self

        class Handler(BaseHTTPRequestHandler):
            server_version = "CGamesScreenRecorder/1"

            def do_GET(self) -> None:
                path = urlparse(self.path).path
                if path == f"/capture/{session.token}":
                    self._serve_capture_page()
                    return
                if path == f"/api/{session.token}/status":
                    self._send_json(
                        {
                            "state": session.state,
                            "detail": session.detail,
                            "stop_requested": session.stop_requested.is_set(),
                        }
                    )
                    return
                self.send_error(404)

            def do_POST(self) -> None:
                path = urlparse(self.path).path
                if path == f"/api/{session.token}/chunk":
                    self._receive_chunk()
                elif path == f"/api/{session.token}/state":
                    self._receive_state()
                elif path == f"/api/{session.token}/finish":
                    self._finish()
                else:
                    self.send_error(404)

            def log_message(self, _format: str, *args: object) -> None:
                return

            def _serve_capture_page(self) -> None:
                page = Path(__file__).parent / "web" / "capture.html"
                try:
                    body = page.read_bytes()
                except OSError as exc:
                    self.send_error(500, f"Could not read capture page: {exc}")
                    return
                self.send_response(200)
                self.send_header("Content-Type", "text/html; charset=utf-8")
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(body)

            def _receive_chunk(self) -> None:
                try:
                    length = int(self.headers.get("Content-Length", "0"))
                except ValueError:
                    self.send_error(400, "Invalid Content-Length")
                    return
                if length <= 0 or length > _MAX_CHUNK_BYTES:
                    self.send_error(413, "Chunk must be between 1 byte and 16 MiB")
                    return
                try:
                    chunk = self.rfile.read(length)
                    if len(chunk) != length:
                        raise OSError("Incomplete upload chunk")
                    with session._lock:
                        if session.finished.is_set() or session.state in {"error", "cancelled"}:
                            self.send_error(409, "Recording is no longer accepting data")
                            return
                        if session._writer is None:
                            session._writer = open(session.part_path, "wb")
                        session._writer.write(chunk)
                        session._bytes_written += len(chunk)
                except OSError as exc:
                    session._set_error(f"Could not save recording data: {exc}")
                    self.send_error(500, "Could not save recording data")
                    return
                self.send_response(204)
                self.end_headers()

            def _receive_state(self) -> None:
                try:
                    length = int(self.headers.get("Content-Length", "0"))
                    if length <= 0 or length > 4096:
                        raise ValueError("Invalid status payload size")
                    payload = json.loads(self.rfile.read(length))
                    if not isinstance(payload, dict):
                        raise ValueError("Status payload must be an object")
                    state = payload.get("state")
                    detail = payload.get("detail", "")
                    if (
                        not isinstance(state, str)
                        or state not in _STATES
                        or not isinstance(detail, str)
                    ):
                        raise ValueError("Invalid state update")
                except (ValueError, json.JSONDecodeError) as exc:
                    self.send_error(400, str(exc))
                    return
                with session._lock:
                    if not session.finished.is_set() and session.state != "error":
                        session.state = state
                        session.detail = detail[:300]
                self.send_response(204)
                self.end_headers()

            def _finish(self) -> None:
                try:
                    session._close_writer()
                except OSError as exc:
                    session._set_error(f"Could not flush recording data: {exc}")
                    self.send_error(500, "Could not flush recording data")
                    return
                with session._lock:
                    if session.finished.is_set():
                        self.send_response(204)
                        self.end_headers()
                        return
                    if session._bytes_written:
                        try:
                            os.replace(session.part_path, session.output_path)
                        except OSError as exc:
                            session.state = "error"
                            session.detail = f"Could not finalize recording: {exc}"
                            session.finished.set()
                            self.send_error(500, "Could not finalize recording")
                            return
                        if session.state == "error":
                            session.detail = (
                                f"{session.detail} Partial recording saved to {session.output_path}."
                            )
                        else:
                            session.state = "finished"
                            session.detail = f"Saved {session.output_path.name}"
                    elif session.state != "error":
                        session.state = "cancelled"
                        session.detail = "Capture ended before any recording data was received."
                    session.finished.set()
                self.send_response(204)
                self.end_headers()

            def _send_json(self, payload: dict) -> None:
                body = json.dumps(payload).encode("utf-8")
                self.send_response(200)
                self.send_header("Content-Type", "application/json")
                self.send_header("Content-Length", str(len(body)))
                self.send_header("Cache-Control", "no-store")
                self.end_headers()
                self.wfile.write(body)

        return ThreadingHTTPServer(("127.0.0.1", 0), Handler)

    def _close_writer(self) -> None:
        with self._lock:
            if self._writer is not None:
                self._writer.flush()
                os.fsync(self._writer.fileno())
                self._writer.close()
                self._writer = None

    def _set_error(self, message: str) -> None:
        with self._lock:
            self.state = "error"
            self.detail = message[:300]
            self.finished.set()
