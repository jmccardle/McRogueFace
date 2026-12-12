"""HTTP server for the McRogueFace Game API.

Runs in a background daemon thread and provides REST endpoints for
scene introspection, affordance analysis, and input injection.

The server lets its clients read the whole scene and drive the game, so it
only answers a client that proves it was given access (#724):

* it listens on the IPv4 loopback address only, and there is no argument to
  change that;
* every request must name the server in ``Host`` as ``localhost:<port>``,
  ``127.0.0.1:<port>`` or ``[::1]:<port>`` (a page that reaches the port under
  another name, by DNS rebinding, is refused);
* a request that carries an ``Origin`` header (every cross-origin request a
  browser makes with ``fetch``, and every POST) is refused unless that origin
  was passed to ``start_server(allowed_origins=[...])``; no CORS header is sent
  to anyone else, and never a wildcard;
* every endpoint requires ``Authorization: Bearer <token>``;
* a POST body must be ``Content-Type: application/json`` and at most
  ``MAX_BODY_BYTES`` long.

The checks run in that order, before any endpoint code.

Connections are served on their own threads (at most ``MAX_CONNECTIONS``; more are
closed unanswered), and a client has ``REQUEST_DEADLINE_SECONDS`` in total to send its
request line, headers and body: a client that trickles bytes is cut off, and cannot
delay anyone else. A waiting request never holds up ``stop()``: see ``GameAPIServer.stop``.
"""

import base64
import hmac
import json
import math
import os
import queue
import re
import secrets
import socket
import sys
import threading
import time
import traceback
import zlib
from contextlib import contextmanager
from http import HTTPStatus
from http.server import HTTPServer, BaseHTTPRequestHandler
from socketserver import ThreadingMixIn
from typing import Any, Dict, Iterable, Optional
from urllib.parse import urlsplit, parse_qs

import mcrfpy

from .introspection import serialize_scene, get_scene_hash
from .affordances import extract_affordances, extract_keyboard_hints
from .input_handler import plan_action, run_plan
from .metadata import get_game_metadata, set_game_metadata


# The only address the server binds. There is deliberately no argument for it.
BIND_ADDRESS = "127.0.0.1"

# Names a client may use for the server in its Host header (the port is appended).
LOOPBACK_HOSTS = ("localhost", "127.0.0.1", "[::1]")

# Largest POST body accepted; a longer one is answered 413 without being parsed.
MAX_BODY_BYTES = 64 * 1024

# A refused request's body is dropped only as far as it has ALREADY arrived (a read that
# never waits), up to this size, so that a client that sent it all reads our answer
# instead of a connection reset. A body still being trickled is not waited for: the
# connection is closed.
_DRAIN_LIMIT_BYTES = 1024 * 1024

# Seconds a client may go without sending a byte; seconds it has IN TOTAL to deliver the
# request line and headers (REQUEST_HEADER_DEADLINE_SECONDS: short, because a legitimate
# client sends them in one packet and an idle connection holds a slot), and then to
# deliver the body (REQUEST_DEADLINE_SECONDS, counted from the end of the headers). A
# per-read timeout alone would let a client that sends a byte every few seconds hold a
# connection for ever.
REQUEST_TIMEOUT_SECONDS = 5.0
REQUEST_HEADER_DEADLINE_SECONDS = 1.0
REQUEST_DEADLINE_SECONDS = 5.0

# Connections served at once, each on its own thread. When they are all in use the
# OLDEST one that has not yet sent its headers is dropped to make room for the new one;
# if every one has, the new one is closed at once.
MAX_CONNECTIONS = 16

# Longest long-poll /wait will hold its connection.
MAX_WAIT_SECONDS = 60.0

# A caller-supplied token: RFC 6750 "b68token" characters, long enough not to be guessed.
MIN_TOKEN_LENGTH = 16
MAX_TOKEN_LENGTH = 256
_TOKEN_RE = re.compile(r"[A-Za-z0-9._~+/-]+=*")

# scheme://host[:port], as a browser serializes an origin: no path, no wildcard.
_ORIGIN_RE = re.compile(r"[a-z][a-z0-9+.-]*://[a-z0-9.-]+(:[0-9]{1,5})?|[a-z][a-z0-9+.-]*://\[[0-9a-f:.]+\](:[0-9]{1,5})?")

# (method, path) -> GameAPIHandler method name. THE list of endpoints: the request
# checks run before this table is consulted, so an endpoint added here is covered.
ROUTES = {
    ("GET", "/"): "handle_health",
    ("GET", "/health"): "handle_health",
    ("GET", "/scene"): "handle_scene",
    ("GET", "/affordances"): "handle_affordances",
    ("GET", "/screenshot"): "handle_screenshot",
    ("GET", "/metadata"): "handle_metadata",
    ("GET", "/wait"): "handle_wait",
    ("POST", "/input"): "handle_input",
    ("POST", "/metadata"): "handle_set_metadata",
}


class ScreenshotUnavailable(Exception):
    """The engine could not render a screenshot (no display, or a frame is being drawn)."""


class EngineUnavailable(Exception):
    """mcrfpy.lock() refused: the engine is not running or is shutting down."""


class _Rejected(Exception):
    """A request refused with a status and a fixed message (never client text)."""

    def __init__(self, status: int, message: str):
        super().__init__(message)
        self.status = status
        self.message = message


@contextmanager
def engine_lock(api: "GameAPIServer", *, stopping_ok: bool = False):
    """mcrfpy.lock(), or EngineUnavailable. The world is never touched without it.

    A request that was waiting for the lock when the server was stopped gets it only
    once the frame finishes (a lock wait cannot be interrupted); it then leaves at once,
    without touching anything, unless ``stopping_ok`` (releasing keys it still holds).
    """
    if not (api.is_running or stopping_ok):
        raise EngineUnavailable("the API server is stopping")
    try:
        context = mcrfpy.lock()
        context.__enter__()
    except RuntimeError as exc:
        raise EngineUnavailable(str(exc)) from exc
    try:
        if not (api.is_running or stopping_ok):
            raise EngineUnavailable("the API server is stopping")
        yield
    finally:
        context.__exit__(None, None, None)


def encode_png(rgba: bytes, width: int, height: int) -> bytes:
    """An 8-bit RGBA PNG of raw pixel rows. Pure computation: call it OUTSIDE the lock."""
    if len(rgba) != width * height * 4:
        raise RuntimeError(f"screenshot is {len(rgba)} bytes, expected {width}x{height}x4")
    stride = width * 4
    rows = b"".join(b"\x00" + rgba[y * stride:(y + 1) * stride] for y in range(height))

    def chunk(kind: bytes, data: bytes) -> bytes:
        body = kind + data
        return (len(data).to_bytes(4, "big") + body
                + (zlib.crc32(body) & 0xFFFFFFFF).to_bytes(4, "big"))

    return (b"\x89PNG\r\n\x1a\n"
            + chunk(b"IHDR", width.to_bytes(4, "big") + height.to_bytes(4, "big")
                    + bytes((8, 6, 0, 0, 0)))
            + chunk(b"IDAT", zlib.compress(rows, 1))
            + chunk(b"IEND", b""))


def _printable(text: str) -> str:
    """Client-supplied text made safe to print on the game's terminal."""
    return "".join(ch if ch.isprintable() else f"\\x{ord(ch):02x}" for ch in text)


def _validate_port(port: Any) -> int:
    if isinstance(port, bool) or not isinstance(port, int):
        raise TypeError(f"port must be an int, not {type(port).__name__}")
    if not 0 <= port <= 65535:
        raise ValueError(f"port must be in 0-65535 (0 picks a free port), got {port}")
    return port


def _validate_token(token: Any) -> str:
    if not isinstance(token, str):
        raise TypeError(f"token must be a str or None, not {type(token).__name__}")
    if not MIN_TOKEN_LENGTH <= len(token) <= MAX_TOKEN_LENGTH:
        raise ValueError(
            f"token must be {MIN_TOKEN_LENGTH}-{MAX_TOKEN_LENGTH} characters "
            f"(got {len(token)}); pass token=None to have one generated")
    if not _TOKEN_RE.fullmatch(token):
        raise ValueError("token may only contain A-Z a-z 0-9 . _ ~ + / - and trailing '='")
    return token


def _validate_origins(origins: Optional[Iterable[str]]) -> frozenset:
    if origins is None:
        return frozenset()
    if isinstance(origins, (str, bytes)):
        raise TypeError("allowed_origins must be a list of origins, not a single string")
    result = set()
    for origin in origins:
        if not isinstance(origin, str):
            raise TypeError(f"an allowed origin must be a str, not {type(origin).__name__}")
        if not _ORIGIN_RE.fullmatch(origin):
            raise ValueError(
                f"not an origin: {origin!r}. Expected exactly what the browser sends, "
                "such as 'http://localhost:3000': lower case, scheme://host[:port], "
                "no path, no trailing slash, no wildcard, not 'null'")
        result.add(origin)
    return frozenset(result)


class _ScreenCapture:
    """Takes screenshots on ONE thread, for the life of the process.

    The renderer's GL context becomes current on the thread that first captures with it
    and cannot be made current on another while that one lives (GLX BadAccess, then an
    abort, when each connection's own thread tried; a server started again after
    stop_server() would do the same). Every capture therefore runs on this thread, which
    holds the frame lock only for the render itself.
    """

    def __init__(self):
        self._jobs: "queue.Queue" = queue.Queue()
        threading.Thread(target=self._run, daemon=True, name="GameAPI-capture").start()

    def _run(self) -> None:
        while True:
            api, done, box = self._jobs.get()
            try:
                if api.is_running:
                    with engine_lock(api):
                        window = mcrfpy.Window.get()
                        box["size"] = tuple(int(n) for n in window.resolution)
                        box["pixels"] = window.screenshot()
                else:
                    box["error"] = EngineUnavailable("the API server is stopping")
            except RuntimeError as exc:
                box["error"] = ScreenshotUnavailable(str(exc).splitlines()[0] if str(exc) else "render failed")
            except BaseException as exc:  # noqa: BLE001 - handed to the requesting thread
                box["error"] = exc
            finally:
                done.set()

    def capture(self, api: "GameAPIServer"):
        """(width, height, RGBA bytes). Raises EngineUnavailable if the server stops."""
        done, box = threading.Event(), {}
        self._jobs.put((api, done, box))
        while not done.wait(0.1):
            if not api.is_running:
                raise EngineUnavailable("the API server is stopping")
        if "error" in box:
            raise box["error"]
        return box["size"][0], box["size"][1], box["pixels"]


_capture = None
_capture_guard = threading.Lock()


def capture_screen(api: "GameAPIServer"):
    """(width, height, RGBA bytes) of the screen, via the one capture thread."""
    global _capture
    with _capture_guard:
        if _capture is None:
            _capture = _ScreenCapture()
    return _capture.capture(api)


class _NoSigpipeWriter:
    """wfile that cannot kill the game: a write to a connection the peer (or our deadline)
    has closed raises BrokenPipeError instead of delivering SIGPIPE, whose default action
    ends the process, and which the embedded interpreter does not ignore."""

    _FLAGS = getattr(socket, "MSG_NOSIGNAL", 0)

    def __init__(self, sock: socket.socket):
        self._sock = sock
        if hasattr(socket, "SO_NOSIGPIPE"):     # macOS/BSD: no MSG_NOSIGNAL there
            sock.setsockopt(socket.SOL_SOCKET, socket.SO_NOSIGPIPE, 1)

    def write(self, data) -> int:
        self._sock.sendall(data, self._FLAGS)
        return len(data)

    def flush(self) -> None:
        pass

    def close(self) -> None:
        pass

    closed = False


class _LoopbackHTTPServer(ThreadingMixIn, HTTPServer):
    """IPv4 loopback; each connection on its own daemon thread, at most MAX_CONNECTIONS.

    Threads, so that a slow or stuck client (or a request waiting for the frame lock)
    holds up no one else; the cap, so that this cannot be turned into unbounded threads.
    Nothing joins them: stopping never waits for a request.
    """

    address_family = socket.AF_INET
    daemon_threads = True
    block_on_close = False
    request_queue_size = 32
    # POSIX: lets a restarted game rebind a port in TIME_WAIT; a port that is in use
    # still fails. Windows: SO_REUSEADDR would let two processes share the port, so it
    # is off there and the port is claimed exclusively instead.
    allow_reuse_address = os.name != "nt"
    allow_reuse_port = False

    def __init__(self, *args, **kwargs):
        # request socket -> {"headers": bool, "evicted": bool}, oldest first
        self._connections: dict = {}
        self._connections_lock = threading.Lock()
        super().__init__(*args, **kwargs)

    def server_bind(self):
        if os.name == "nt":
            self.socket.setsockopt(socket.SOL_SOCKET, socket.SO_EXCLUSIVEADDRUSE, 1)
        super().server_bind()

    def process_request(self, request, client_address):
        with self._connections_lock:
            if len(self._connections) >= MAX_CONNECTIONS:
                victim = next((sock for sock, state in self._connections.items()
                               if not state["headers"]), None)
                if victim is None:
                    refuse = True
                else:
                    refuse = False
                    self._connections.pop(victim)["evicted"] = True
                    try:
                        victim.shutdown(socket.SHUT_RDWR)
                    except OSError:
                        pass
            else:
                refuse = False
            if not refuse:
                self._connections[request] = {"headers": False, "evicted": False}
        if refuse:
            self.shutdown_request(request)
            return
        try:
            super().process_request(request, client_address)
        except BaseException:
            self._forget(request)
            raise

    def process_request_thread(self, request, client_address):
        try:
            super().process_request_thread(request, client_address)
        finally:
            self._forget(request)

    def _forget(self, request) -> None:
        with self._connections_lock:
            self._connections.pop(request, None)

    def headers_received(self, request) -> None:
        with self._connections_lock:
            state = self._connections.get(request)
            if state is not None:
                state["headers"] = True

    def was_evicted(self, request) -> bool:
        with self._connections_lock:
            state = self._connections.get(request)
            return state is None   # popped by an eviction (or already finished)


class GameAPIHandler(BaseHTTPRequestHandler):
    """HTTP request handler for the game API."""

    server_version = "McRogueFaceAPI"
    sys_version = ""
    timeout = REQUEST_TIMEOUT_SECONDS
    _deadline = None
    _expired = False

    # ---------------------------------------------------- whole-request deadline
    def setup(self):
        super().setup()
        self.wfile = _NoSigpipeWriter(self.connection)
        # socket timeouts bound each read; this bounds the request. When it fires the
        # connection is shut down, which ends whatever read is waiting.
        connection = self.connection

        def expire():
            self._expired = True
            try:
                connection.shutdown(socket.SHUT_RDWR)
            except OSError:
                pass

        self._expire = expire
        self._arm(REQUEST_HEADER_DEADLINE_SECONDS)

    def _arm(self, seconds: float) -> None:
        if self._deadline is not None:
            self._deadline.cancel()
        self._deadline = threading.Timer(seconds, self._expire)
        self._deadline.daemon = True
        self._deadline.start()

    def _request_received(self) -> None:
        """The request has been read in full: stop the clock (an endpoint may take long)."""
        if self._deadline is not None:
            self._deadline.cancel()

    def finish(self):
        self._request_received()
        super().finish()

    # ------------------------------------------------------------ bad requests
    def parse_request(self):
        if not super().parse_request():
            return False
        # The headers are in: the connection no longer counts as idle, and the body (if
        # any) has the longer deadline, counted from here.
        self.server.headers_received(self.request)
        self._arm(REQUEST_DEADLINE_SECONDS)
        if self.request_version == "HTTP/0.9" or not hasattr(self, "headers"):
            self.close_connection = True
            self.send_error_json("HTTP/1.x requests only", 400)
            return False
        return True

    def send_error(self, code, message=None, explain=None):
        """Every protocol-level refusal (bad request line, too long, unknown method) is
        the same minimal JSON as the others, not the library's HTML page."""
        self.close_connection = True
        try:
            self.send_error_json(HTTPStatus(code).phrase, int(code))
        except OSError:
            pass

    # ------------------------------------------------------------------ logging
    def log_message(self, format, *args):
        print(f"[API] {_printable(format % args)}", flush=True)

    def log_error(self, format, *args):
        print(f"[API ERROR] {_printable(format % args)}", flush=True)

    # ---------------------------------------------------------------- responses
    def locked(self, **kwargs):
        """The frame lock, for ONE mutation or read of the world (never a wait)."""
        return engine_lock(self.api, **kwargs)

    @property
    def api(self) -> "GameAPIServer":
        return self.server.api

    def _allowed_origin(self) -> Optional[str]:
        """The request's Origin if it is on the allow-list, else None."""
        values = self.headers.get_all("Origin") or []
        if len(values) == 1 and values[0] in self.api.allowed_origins:
            return values[0]
        return None

    def _send(self, status: int, body: bytes, content_type: str, headers=()) -> None:
        self.send_response(status)
        self.send_header("Content-Type", content_type)
        self.send_header("Content-Length", str(len(body)))
        self.send_header("X-Content-Type-Options", "nosniff")
        self.send_header("Cache-Control", "no-store")
        self.send_header("Cross-Origin-Resource-Policy", "same-origin")
        # CORS: only ever the exact origin the game opted in, never a wildcard.
        # (not to a request whose Host was refused: it was not addressed to this server)
        if self.api.allowed_origins and getattr(self, "_host_ok", False):
            self.send_header("Vary", "Origin")
            origin = self._allowed_origin()
            if origin is not None:
                self.send_header("Access-Control-Allow-Origin", origin)
        for name, value in headers:
            self.send_header(name, value)
        self.end_headers()
        self.wfile.write(body)

    def send_json(self, data: Dict[str, Any], status: int = 200, headers=()) -> None:
        """Send a JSON response."""
        text = json.dumps(data, indent=2)
        # Client text can appear inside JSON strings; keep it inert even if something
        # were to render the body as HTML.
        text = text.replace("<", "\\u003c").replace(">", "\\u003e").replace("&", "\\u0026")
        self._send(status, text.encode("utf-8"), "application/json", headers)

    def send_error_json(self, message: str, status: int = 400, headers=()) -> None:
        """Send a JSON error response."""
        self.send_json({"error": message}, status, headers)

    # ------------------------------------------------------------------- checks
    def _single_header(self, name: str) -> Optional[str]:
        """The header's value; None if absent. Sent twice is a refusal."""
        values = self.headers.get_all(name) or []
        if len(values) > 1:
            raise _Rejected(400, f"More than one {name} header")
        return values[0] if values else None

    def _check_host(self) -> None:
        host = (self._single_header("Host") or "").strip().lower()
        port = self.server.server_address[1]
        if host not in {f"{name}:{port}" for name in LOOPBACK_HOSTS}:
            raise _Rejected(403, "Host not allowed: address this server as "
                                 f"localhost:{port} or 127.0.0.1:{port}")

    def _check_origin(self) -> None:
        origin = self._single_header("Origin")
        if origin is not None and origin not in self.api.allowed_origins:
            raise _Rejected(403, "Origin not allowed")

    def _check_token(self) -> None:
        presented = None
        value = self._single_header("Authorization")
        if value is not None:
            scheme, _, rest = value.strip().partition(" ")
            if scheme.lower() == "bearer":
                presented = rest.strip()
        if presented is None or not hmac.compare_digest(
                presented.encode("latin-1", "replace"), self.api.token.encode("ascii")):
            raise _Rejected(401, "Missing or wrong access token: send "
                                 "'Authorization: Bearer <token>'")

    def _content_length(self) -> int:
        """Content-Length of a POST, validated. Never trusts it past MAX_BODY_BYTES."""
        raw = self._single_header("Content-Length")
        if raw is None:
            raise _Rejected(411, "Content-Length required")
        raw = raw.strip()
        if not (raw.isascii() and raw.isdigit()):
            raise _Rejected(400, "Invalid Content-Length")
        length = int(raw)
        if length > MAX_BODY_BYTES:
            raise _Rejected(413, f"Body too large: the limit is {MAX_BODY_BYTES} bytes")
        return length

    def _read_json_object(self) -> Dict[str, Any]:
        if self._single_header("Content-Type") is None \
                or self.headers.get_content_type() != "application/json":
            raise _Rejected(415, "Content-Type must be application/json")
        length = self._content_length()
        body = self.rfile.read(length) if length else b""
        self._body_consumed = True
        if len(body) != length:
            raise _Rejected(400, "Body shorter than Content-Length")
        try:
            data = json.loads(body.decode("utf-8")) if body else {}
        except (UnicodeDecodeError, ValueError, RecursionError):
            raise _Rejected(400, "Invalid JSON body") from None
        if not isinstance(data, dict):
            raise _Rejected(400, "The JSON body must be an object")
        return data

    def _discard_body(self) -> None:
        """Drop the part of a refused request's body that has already arrived.

        Never waits for more (see _DRAIN_LIMIT_BYTES): a client that is still sending is
        not served, it is disconnected.
        """
        if getattr(self, "_body_consumed", False):
            return
        self._body_consumed = True
        raw = (self.headers.get("Content-Length") or "").strip()
        if not (raw.isascii() and raw.isdigit()):
            return
        remaining = min(int(raw), _DRAIN_LIMIT_BYTES)
        try:
            self.connection.settimeout(0)
            while remaining > 0:
                chunk = self.rfile.read1(min(remaining, 65536))
                if not chunk:
                    break
                remaining -= len(chunk)
        except OSError:
            pass

    # ----------------------------------------------------------------- dispatch
    def _dispatch(self, method: str) -> None:
        self.close_connection = True
        self._body_consumed = False
        self._host_ok = False
        if self._expired or self.server.was_evicted(self.request):
            return          # the deadline passed (or the slot was taken) while it was read
        try:
            try:
                self._check_host()
                self._host_ok = True
                self._check_origin()
                if self.headers.get("Transfer-Encoding") is not None:
                    raise _Rejected(501, "Transfer-Encoding is not supported: "
                                         "send a Content-Length")
                if method == "OPTIONS":
                    self._preflight()
                    return
                self._check_token()

                parsed = urlsplit(self.path)
                handler_name = ROUTES.get((method, parsed.path))
                if handler_name is None:
                    if any(path == parsed.path for _m, path in ROUTES):
                        raise _Rejected(405, "Method not allowed for this endpoint")
                    raise _Rejected(404, "Unknown endpoint")
                query = parse_qs(parsed.query)
                body = self._read_json_object() if method == "POST" else None
                self._request_received()
                getattr(self, handler_name)(query, body)
            except _Rejected as rejected:
                self._discard_body()
                self._request_received()
                headers = (("WWW-Authenticate", "Bearer"),) if rejected.status == 401 else ()
                self.send_error_json(rejected.message, rejected.status, headers)
            except EngineUnavailable:
                self._discard_body()
                self._request_received()
                self.send_error_json("Engine unavailable", 503)
        except OSError:
            # The client went away or stalled; nothing to answer.
            pass
        except Exception:
            # The details go to the game's console, never to the client.
            print("[API ERROR] unhandled exception while serving a request:",
                  file=sys.stderr, flush=True)
            traceback.print_exc()
            try:
                self.send_error_json("Internal error", 500)
            except Exception:
                pass

    def _preflight(self) -> None:
        """Answer a CORS preflight. Host and Origin were checked; no endpoint runs.

        A preflight cannot carry the token (the browser sends it without credentials),
        so this is the one answer given without it, and only to an allowed origin: it
        tells that origin which headers it may send, nothing about the game.
        """
        if self._allowed_origin() is None:
            raise _Rejected(403, "Origin not allowed")
        self._send(204, b"", "text/plain", (
            ("Access-Control-Allow-Methods", "GET, POST"),
            ("Access-Control-Allow-Headers", "Authorization, Content-Type"),
            ("Access-Control-Max-Age", "600"),
        ))

    def do_OPTIONS(self):
        self._dispatch("OPTIONS")

    def do_GET(self):
        self._dispatch("GET")

    def do_POST(self):
        self._dispatch("POST")

    # Any other method gets the same checks and then 404/405 from the route table.
    def do_HEAD(self):
        self._dispatch("HEAD")

    def do_PUT(self):
        self._dispatch("PUT")

    def do_DELETE(self):
        self._dispatch("DELETE")

    def do_PATCH(self):
        self._dispatch("PATCH")

    # ---------------------------------------------------------------- endpoints
    # Each takes (query, body); body is the parsed JSON object of a POST, else None.

    def handle_health(self, query: Dict, body) -> None:
        """Health check endpoint."""
        self.send_json({
            "status": "ok",
            "version": "0.1.0",
            "timestamp": time.time()
        })

    def handle_scene(self, query: Dict, body) -> None:
        """Return the current scene graph with semantic annotations.

        Query parameters:
            omniscient: If 'true', show all entities regardless of FOV.
                        Default is to respect perspective (show only what
                        the perspective entity can see).
        """
        omniscient = query.get('omniscient', ['false'])[0].lower() == 'true'
        with self.locked():
            scene_data = serialize_scene(respect_perspective=not omniscient)
        self.send_json(scene_data)

    def handle_affordances(self, query: Dict, body) -> None:
        """Return only interactive elements with their semantic labels."""
        with self.locked():
            scene = mcrfpy.current_scene
            scene_name = scene.name if scene else "unknown"
            affordances = extract_affordances()
            keyboard_hints = extract_keyboard_hints()
        self.send_json({
            "scene_name": scene_name,
            "affordances": affordances,
            "keyboard_hints": keyboard_hints,
            "timestamp": time.time()
        })

    def handle_screenshot(self, query: Dict, body) -> None:
        """Return a PNG screenshot."""
        # Only the capture (one render) is inside the lock; the PNG is encoded outside it.
        try:
            width, height, pixels = capture_screen(self.api)
        except ScreenshotUnavailable as exc:
            print(f"[API] screenshot unavailable: {_printable(str(exc))}", flush=True)
            self.send_error_json("Screenshot unavailable: the engine cannot render now", 503)
            return
        data = encode_png(pixels, width, height)

        if query.get('format', ['binary'])[0] == 'base64':
            b64 = base64.b64encode(data).decode('ascii')
            self.send_json({
                "image": f"data:image/png;base64,{b64}",
                "timestamp": time.time()
            })
        else:
            self._send(200, data, 'image/png')

    def handle_metadata(self, query: Dict, body) -> None:
        """Return game metadata."""
        with self.locked():
            metadata = get_game_metadata()
        self.send_json(metadata)

    def handle_set_metadata(self, query: Dict, body: Dict[str, Any]) -> None:
        """Update game metadata."""
        set_game_metadata(body)
        self.send_json({"success": True})

    def handle_wait(self, query: Dict, body) -> None:
        """Long-poll endpoint that returns when scene state changes."""
        try:
            timeout = float(query.get('timeout', ['30'])[0])
        except ValueError:
            raise _Rejected(400, "Invalid timeout") from None
        if not math.isfinite(timeout) or not 0 <= timeout <= MAX_WAIT_SECONDS:
            raise _Rejected(400, f"timeout must be between 0 and {MAX_WAIT_SECONDS:g} seconds")
        previous_hash = query.get('scene_hash', [None])[0]

        deadline = time.monotonic() + timeout
        poll_interval = 0.1  # 100ms

        while True:
            with self.locked():
                current_hash = get_scene_hash()
                scene = mcrfpy.current_scene
                scene_name = scene.name if scene else "unknown"

            if previous_hash is not None and current_hash != previous_hash:
                self.send_json({
                    "changed": True,
                    "new_hash": current_hash,
                    "old_hash": previous_hash,
                    "scene_name": scene_name,
                    "reason": "state_change"
                })
                return

            # First call (no hash to compare with), the server stopping, or time up:
            # report the current state.
            if (previous_hash is None or not self.api.is_running
                    or time.monotonic() >= deadline):
                self.send_json({
                    "changed": False,
                    "hash": current_hash,
                    "scene_name": scene_name
                })
                return

            time.sleep(poll_interval)  # outside the lock: the game runs meanwhile

    def handle_input(self, query: Dict, body: Dict[str, Any]) -> None:
        """Inject keyboard or mouse input.

        The whole action is validated first (under the lock, since that reads the scene)
        and refused with 400 before anything is sent. Then each injection runs under its
        own short hold of the lock, and the waits between them outside it. One action at
        a time, so that two clients' key presses do not interleave.
        """
        if 'action' not in body:
            raise _Rejected(400, "Missing 'action' field")

        with self.api.action_gate:
            try:
                with self.locked():
                    steps, result = plan_action(body)
            except ValueError as e:
                self.send_error_json(str(e), 400)
                return
            try:
                run_plan(steps, lock=self.locked,
                         release_lock=lambda: self.locked(stopping_ok=True))
            except OSError as exc:
                # not a dead client (that is the only OSError the dispatcher ignores)
                raise RuntimeError("input injection failed") from exc
        self.send_json(result)


class GameAPIServer:
    """Background HTTP server for the game API.

    Args:
        port: TCP port on 127.0.0.1; 0 picks a free one (read it back from ``port``).
        token: The access token clients must send, or None to generate one.
        allowed_origins: Web origins (exact strings such as "http://localhost:3000")
            whose pages may call the API from a browser. Default: none.

    Attributes:
        port: The port actually listened on (set by start()).
        token: The access token.
        url: Base URL, e.g. "http://127.0.0.1:8765".
        allowed_origins: frozenset of the allowed origins.
    """

    def __init__(self, port: int = 8765, *, token: Optional[str] = None,
                 allowed_origins: Optional[Iterable[str]] = None):
        self.port = _validate_port(port)
        self._token_generated = token is None
        self.token = secrets.token_urlsafe(32) if token is None else _validate_token(token)
        self.allowed_origins = _validate_origins(allowed_origins)
        self.server = None
        self.thread = None
        self._running = False
        self.action_gate = threading.Lock()

    @property
    def url(self) -> str:
        return f"http://{BIND_ADDRESS}:{self.port}"

    def start(self) -> None:
        """Bind and start serving in a background thread.

        Raises:
            RuntimeError: already started.
            OSError: the port cannot be bound (for example, it is in use).
        """
        if self._running:
            raise RuntimeError(f"Game API server is already running on port {self.port}")

        self.server = _LoopbackHTTPServer((BIND_ADDRESS, self.port), GameAPIHandler)
        self.server.api = self
        self.port = self.server.server_address[1]
        self._running = True

        self.thread = threading.Thread(
            target=self.server.serve_forever,
            kwargs={"poll_interval": 0.05},
            daemon=True,
            name="GameAPI"
        )
        self.thread.start()

        shown = self.token if self._token_generated else "<the token passed to start_server()>"
        origins = (f"; browser origins allowed: {', '.join(sorted(self.allowed_origins))}"
                   if self.allowed_origins else "")
        print(f"[API] Game API listening on {self.url} (loopback only); every request "
              f"needs the header 'Authorization: Bearer {shown}'{origins}", flush=True)

    def stop(self) -> None:
        """Stop the server. Safe to call from anywhere, including a Timer or key callback.

        Takes the server out of service at once: new connections are refused, and a
        request still waiting for the frame lock answers 503 (or just leaves) as soon as
        it gets it. Never waits for a request: a request waiting for ``mcrfpy.lock()``
        cannot finish until the frame that is calling this one does, so joining it from
        a frame deadlocked the game (#724). Only the accept loop, which never takes the
        lock, is waited for (milliseconds).
        """
        if not self._running:
            return

        self._running = False
        self.server.shutdown()    # the accept loop only
        self.server.server_close()
        print("[API] Game API stopped", flush=True)

    @property
    def is_running(self) -> bool:
        return self._running
