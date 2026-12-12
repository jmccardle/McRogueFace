"""#724: the game API server (scripts/api) answers only a client that was given access.

Before the fix the server sent `Access-Control-Allow-Origin: *`, checked neither `Host`
nor `Origin`, parsed a POST body whatever its Content-Type and had no token, so a page
on any web origin could read a running game's scene and screenshot and send it input.

The real server runs here, in the engine, on an ephemeral loopback port. A client thread
makes raw HTTP requests while the main thread steps frames (the server takes
`mcrfpy.lock()`, which opens once per frame). The scene is the reporter's lab game: a
key handler that records what it was sent, so "the game state did not change" is an
observation, not an inference from a status code.

Every endpoint in `api.server.ROUTES` is checked without a token, so an endpoint added
later cannot be left open by forgetting it here.

Run: ./mcrogueface --headless --exec ../tests/regression/issue_724_api_server_access_test.py
"""

import http.client
import json
import socket
import sys
import threading
import time

import mcrfpy

import api
from api import server as api_server

STEP_SECONDS = 0.016
DEADLINE_SECONDS = 60.0

ATTACKER_ORIGIN = "http://attacker.example"
ALLOWED_ORIGIN = "http://localhost:3000"
FIXED_TOKEN = "issue-724-fixed-token-0123456789"
METADATA_MARKER = "MRF-XORIGIN-MARKER"

failures = []


def check(condition, message):
    if not condition:
        failures.append(message)
    return bool(condition)


# --- the lab game: one caption, one key handler ------------------------------------
scene = mcrfpy.Scene("lab")
status = mcrfpy.Caption(text="marker: none", pos=(20, 20))
status.name = "status"
scene.children.append(status)
keys_seen = []


def on_key(key, action):
    if action == mcrfpy.InputState.PRESSED:
        keys_seen.append(key)
        status.text = "marker: key " + str(key)


scene.on_key = on_key
mcrfpy.current_scene = scene


# --- raw HTTP client ---------------------------------------------------------------
class Reply:
    def __init__(self, status, headers, body):
        self.status = status
        self.headers = {k.lower(): v for k, v in headers}
        self.body = body

    def json(self):
        return json.loads(self.body)


replies = []      # (description, Reply) of every answer the DEFAULT server gave
recording = True
default_reply_count = 0


def request(port, method, path, *, token=None, host="", origin=None, body=None,
            content_type=None, headers=None, content_length="auto", auth=None, extra=()):
    """One request, every header explicit. host="" means 127.0.0.1:<port>; None sends none."""
    conn = http.client.HTTPConnection("127.0.0.1", port, timeout=20)
    try:
        conn.putrequest(method, path, skip_host=True, skip_accept_encoding=True)
        if host == "":
            host = f"127.0.0.1:{port}"
        if host is not None:
            conn.putheader("Host", host)
        if auth is not None:
            conn.putheader("Authorization", auth)
        elif token is not None:
            conn.putheader("Authorization", f"Bearer {token}")
        if origin is not None:
            conn.putheader("Origin", origin)
        if content_type is not None:
            conn.putheader("Content-Type", content_type)
        if isinstance(body, str):
            body = body.encode("utf-8")
        if content_length == "auto":
            content_length = None if body is None else str(len(body))
        if content_length is not None:
            conn.putheader("Content-Length", content_length)
        for name, value in (headers or {}).items():
            conn.putheader(name, value)
        for name, value in extra:     # a header sent again, as often as listed
            conn.putheader(name, value)
        conn.endheaders(body)
        response = conn.getresponse()
        reply = Reply(response.status, response.getheaders(), response.read())
    finally:
        conn.close()
    if recording:
        replies.append((f"{method} {path}", reply))
    return reply


def cors_headers(reply):
    return sorted(name for name in reply.headers if name.startswith("access-control-"))


def expect(reply, status, what):
    return check(reply.status == status,
                 f"{what}: expected {status}, got {reply.status} {reply.body[:120]!r}")


def post_json(port, path, payload, **kw):
    kw.setdefault("content_type", "application/json")
    return request(port, "POST", path, body=json.dumps(payload), **kw)


def route_request(port, method, path, **kw):
    """A well-formed request for a ROUTES entry (it would succeed with a good token)."""
    if method == "POST":
        payload = {"action": "key", "key": "Z"} if path == "/input" else {"tags": ["t"]}
        return post_json(port, path, payload, **kw)
    return request(port, method, path + ("?timeout=0" if path == "/wait" else ""), **kw)


def game_name(port, token):
    return request(port, "GET", "/metadata", token=token).json().get("game_name")


# --- the checks (client thread) ----------------------------------------------------
def check_default_server():
    server = api.start_server(0)
    port, token = server.port, server.token
    check(isinstance(port, int) and port > 0, f"port=0 did not report the bound port: {port!r}")
    check(isinstance(token, str) and len(token) >= 32, "start_server() generated no token")
    check(api.get_server() is server, "get_server() is not the started server")
    check(server.server.server_address[0] == "127.0.0.1",
          f"server is bound to {server.server.server_address[0]!r}, not 127.0.0.1")

    routes = sorted(api_server.ROUTES)
    check(("POST", "/input") in routes and ("GET", "/screenshot") in routes
          and ("GET", "/health") in routes, f"route table looks wrong: {routes}")

    # 1. No token, wrong token, wrong scheme: 401 on every endpoint, and nothing ran.
    name_before = game_name(port, token)
    for method, path in routes:
        expect(route_request(port, method, path), 401, f"{method} {path} without a token")
        expect(route_request(port, method, path, token="A" * len(token)), 401,
               f"{method} {path} with a wrong token")
        expect(route_request(port, method, path, auth=f"Basic {token}"), 401,
               f"{method} {path} with the token under another scheme")
        expect(route_request(port, method, path, auth=f"Bearer {token}x"), 401,
               f"{method} {path} with the token plus one character")
        expect(route_request(port, method, path, auth="Bearer \xe9\xff"), 401,
               f"{method} {path} with a non-ASCII token")
    expect(request(port, "GET", "/no-such-endpoint"), 401, "unknown path without a token")
    check(keys_seen == [], f"a request without the token sent keys: {keys_seen}")

    # 2. Good token: every GET endpoint answers, sanely.
    for method, path in routes:
        if method == "GET":
            expect(route_request(port, method, path, token=token), 200, f"GET {path} with the token")
    health = request(port, "GET", "/health", token=token)
    check(health.status == 200 and health.json().get("status") == "ok", "/health body")
    scene_reply = request(port, "GET", "/scene", token=token)
    check(scene_reply.status == 200 and scene_reply.json().get("scene_name") == "lab",
          f"/scene body: {scene_reply.body[:200]!r}")
    check("marker: none" in scene_reply.body.decode(), "/scene does not show the caption")
    aff = request(port, "GET", "/affordances", token=token)
    check(aff.status == 200 and isinstance(aff.json().get("affordances"), list), "/affordances body")
    meta = request(port, "GET", "/metadata", token=token)
    check(meta.status == 200 and meta.json().get("current_scene") == "lab", "/metadata body")
    wait = request(port, "GET", "/wait?timeout=0", token=token)
    check(wait.status == 200 and wait.json().get("hash"), "/wait body")
    shot = request(port, "GET", "/screenshot", token=token)
    check(shot.status == 200 and shot.body.startswith(b"\x89PNG\r\n\x1a\n")
          and shot.headers.get("content-type") == "image/png",
          f"/screenshot is not a PNG: {shot.status} {shot.body[:40]!r}")
    shot64 = request(port, "GET", "/screenshot?format=base64", token=token)
    check(shot64.status == 200 and shot64.json().get("image", "").startswith("data:image/png;base64,"),
          "/screenshot?format=base64 body")
    for query in ("timeout=1e9", "timeout=nan", "timeout=-1", "timeout=soon"):
        expect(request(port, "GET", f"/wait?{query}", token=token), 400, f"/wait?{query}")
    expect(request(port, "GET", "/no-such-endpoint", token=token), 404, "unknown path")
    expect(post_json(port, "/scene", {}, token=token), 405, "POST to a GET endpoint")

    # 3. The advisory's requests, exactly: a page on another origin, no token.
    #    (a) simple requests, no preflight: text/plain POSTs.
    poc_key = '{"action":"key","key":"M"}'
    r = request(port, "POST", "/input", origin=ATTACKER_ORIGIN, body=poc_key,
                content_type="text/plain")
    expect(r, 403, "PoC: cross-origin text/plain POST /input")
    r = request(port, "POST", "/metadata", origin=ATTACKER_ORIGIN, content_type="text/plain",
                body=json.dumps({"game_name": METADATA_MARKER}))
    expect(r, 403, "PoC: cross-origin text/plain POST /metadata")
    #    (b) reads.
    for path in ("/scene", "/scene?omniscient=true", "/metadata", "/screenshot?format=base64"):
        expect(request(port, "GET", path, origin=ATTACKER_ORIGIN), 403, f"PoC: cross-origin GET {path}")
    #    (c) the preflighted application/json POST: preflight, then the request.
    pre = request(port, "OPTIONS", "/input", origin=ATTACKER_ORIGIN, headers={
        "Access-Control-Request-Method": "POST",
        "Access-Control-Request-Headers": "content-type"})
    expect(pre, 403, "PoC: preflight from a foreign origin")
    check(cors_headers(pre) == [], f"foreign preflight got CORS headers: {cors_headers(pre)}")
    expect(post_json(port, "/input", {"action": "key", "key": "M"}, origin=ATTACKER_ORIGIN),
           403, "PoC: cross-origin application/json POST /input")
    #    (d) DNS rebinding: curl -H 'Host: rebind.attacker.example:8765' .../health
    r = request(port, "GET", "/health", host=f"rebind.attacker.example:{port}")
    expect(r, 403, "PoC: foreign Host")
    check(cors_headers(r) == [], "foreign Host got CORS headers")
    #    The same requests are still refused when the page somehow holds the token.
    expect(request(port, "POST", "/input", origin=ATTACKER_ORIGIN, body=poc_key,
                   content_type="text/plain", token=token), 403, "foreign Origin, good token, text/plain")
    expect(post_json(port, "/input", {"action": "key", "key": "M"}, origin=ATTACKER_ORIGIN,
                     token=token), 403, "foreign Origin, good token, JSON POST")
    for origin in (ATTACKER_ORIGIN, "null", f"http://127.0.0.1:{port}", f"http://localhost:{port}"):
        expect(request(port, "GET", "/scene", origin=origin, token=token), 403,
               f"Origin {origin!r} with a good token (no origin is allowed by default)")
    expect(request(port, "OPTIONS", "/input", token=token), 403, "OPTIONS without an Origin")
    check(keys_seen == [], f"a refused request sent keys: {keys_seen}")
    check(status.text == "marker: none", f"a refused request changed the caption: {status.text!r}")
    check(game_name(port, token) == name_before != METADATA_MARKER,
          "a refused POST /metadata changed the metadata")

    # 4. Host: only this server's loopback names, with its port.
    for host in (None, "", "rebind.attacker.example", f"rebind.attacker.example:{port}",
                 "localhost", "127.0.0.1", f"localhost:{port + 1}", f"127.0.0.1:{port}0",
                 f"127.0.0.1:{port}.attacker.example", f"attacker.example@127.0.0.1:{port}",
                 f"0.0.0.0:{port}", f"127.0.0.2:{port}"):
        sent = None if host is None else (host or " ")
        expect(request(port, "GET", "/health", host=sent, token=token), 403, f"Host {host!r}")
    for host in (f"localhost:{port}", f"127.0.0.1:{port}", f"[::1]:{port}", f"LocalHost:{port}"):
        expect(request(port, "GET", "/health", host=host, token=token), 200, f"Host {host!r}")
    expect(request(port, "GET", "/health", token=token, headers={"Host": "evil.example"}), 400,
           "two Host headers")

    # 4b. A header that decides access, sent twice, is refused whichever value is good.
    expect(request(port, "GET", "/health", token=token, extra=[("Authorization", f"Bearer {token}")]),
           400, "two Authorization headers (both good)")
    expect(request(port, "GET", "/health", token=token, extra=[("Authorization", "Bearer x" * 4)]),
           400, "two Authorization headers (second bad)")
    expect(request(port, "GET", "/health", token=token, origin=ATTACKER_ORIGIN,
                   extra=[("Origin", ATTACKER_ORIGIN)]), 400, "two Origin headers")
    expect(request(port, "GET", "/health", token=token, origin="null",
                   extra=[("Origin", "null")]), 400, "two Origin headers (null)")
    expect(request(port, "POST", "/input", token=token, body='{"action":"key","key":"M"}',
                   content_type="application/json",
                   extra=[("Content-Type", "text/plain")]), 400,
           "two Content-Type headers (json first)")
    expect(request(port, "POST", "/input", token=token, body='{"action":"key","key":"M"}',
                   content_type="text/plain", extra=[("Content-Type", "application/json")]),
           400, "two Content-Type headers (json second)")
    expect(request(port, "POST", "/input", token=token, body='{"action":"key","key":"M"}',
                   content_type="application/json", content_length="26",
                   extra=[("Content-Length", "26")]), 400, "two Content-Length headers")
    check(keys_seen == [], f"a request with a repeated header sent keys: {keys_seen}")
    # A preflight is subject to the Host check too, and to the single-Origin rule.
    pre = request(port, "OPTIONS", "/input", origin=ATTACKER_ORIGIN, host=f"rebind.attacker.example:{port}",
                  headers={"Access-Control-Request-Method": "POST"})
    expect(pre, 403, "preflight with a foreign Host")
    check(cors_headers(pre) == [], f"foreign-Host preflight got CORS headers: {cors_headers(pre)}")

    # 5. POST bodies: JSON only, declared, bounded. Refusals leave the game alone.
    expect(request(port, "POST", "/input", body=poc_key, content_type="text/plain", token=token),
           415, "text/plain POST with the token")
    expect(request(port, "POST", "/input", body=poc_key, token=token), 415, "POST with no Content-Type")
    expect(request(port, "POST", "/input", body=poc_key, token=token,
                   content_type="application/x-www-form-urlencoded"), 415, "form POST")
    expect(request(port, "POST", "/metadata", content_type="text/plain", token=token,
                   body=json.dumps({"game_name": METADATA_MARKER})), 415, "text/plain POST /metadata")
    big = b'{"action":"key","key":"M","pad":"' + b"x" * api_server.MAX_BODY_BYTES + b'"}'
    expect(request(port, "POST", "/input", body=big, content_type="application/json", token=token),
           413, "oversized body")
    expect(request(port, "POST", "/input", content_type="application/json", token=token,
                   content_length=str(10**12)), 413, "oversized Content-Length, no body")
    expect(request(port, "POST", "/input", content_type="application/json", token=token,
                   content_length=None), 411, "POST without Content-Length")
    for bad in ("abc", "-5", "1e3", "0x10", ""):
        expect(request(port, "POST", "/input", content_type="application/json", token=token,
                       content_length=bad), 400, f"Content-Length {bad!r}")
    for bad_body in ("{not json", "[1, 2]", '"key"', "\xff\xfe".encode("latin-1"), "[" * 5000):
        expect(request(port, "POST", "/input", body=bad_body, content_type="application/json",
                       token=token), 400, f"body {bad_body[:12]!r}")
    expect(post_json(port, "/input", {"key": "M"}, token=token), 400, "no action")
    for payload in ({"action": "type", "text": "abc", "interval": 5},
                    {"action": "type", "text": "abc", "interval": "1"},
                    {"action": "move", "x": 1, "y": 1, "duration": 1e9},
                    {"action": "click", "x": 1, "y": 1, "clicks": 10**6},
                    {"action": "click", "x": [1], "y": 1}):
        expect(post_json(port, "/input", payload, token=token), 400, f"unbounded action {payload}")
    check(keys_seen == [], f"a refused POST sent keys: {keys_seen}")
    check(game_name(port, token) == name_before, "a refused POST changed the metadata")

    # Errors: client text comes back only inside JSON, escaped; no traceback.
    r = post_json(port, "/input", {"action": "<script>alert(1)</script>"}, token=token)
    expect(r, 400, "unknown action")
    check(b"<" not in r.body and b"Traceback" not in r.body
          and r.headers.get("content-type") == "application/json"
          and r.headers.get("x-content-type-options") == "nosniff",
          f"error response echoes markup or is not inert JSON: {r.headers} {r.body!r}")
    check("alert(1)" in r.json().get("error", ""), "the error no longer names the unknown action")

    # 6. The token and JSON are what it takes: now the game does change.
    r = post_json(port, "/input", {"action": "key", "key": "M"}, token=token,
                  content_type="application/json; charset=utf-8")
    expect(r, 200, "JSON POST /input with the token")
    check(keys_seen == [mcrfpy.Key.M], f"the key did not reach the game: {keys_seen}")
    check(status.text == "marker: key " + str(mcrfpy.Key.M), f"caption: {status.text!r}")
    check("marker: key" in request(port, "GET", "/scene", token=token).body.decode(),
          "/scene does not show the change")
    expect(post_json(port, "/metadata", {"game_name": "Lab"}, token=token), 200, "JSON POST /metadata")
    check(game_name(port, token) == "Lab", "POST /metadata with the token did not apply")

    # 7. Starting twice is an error, not a silent no-op that ignores the new arguments.
    try:
        api.start_server(0, token=FIXED_TOKEN)
        check(False, "start_server() while running did not raise")
    except RuntimeError:
        pass
    check(api.get_server() is server, "a refused second start replaced the server")

    api.stop_server()
    check(api.get_server() is None, "stop_server() left a server")
    try:
        request(port, "GET", "/health", token=token)
        check(False, "the stopped server still answers")
    except OSError:
        pass


def check_default_replies():
    """Nothing the default server said carried a CORS header, whatever was asked."""
    global default_reply_count
    default_reply_count = len(replies)
    check(len(replies) > 100, f"only {len(replies)} replies recorded")
    for what, reply in replies:
        check(cors_headers(reply) == [], f"{what} -> {reply.status} carried {cors_headers(reply)}")
        check("python" not in reply.headers.get("server", "").lower(),
              f"Server header names the interpreter: {reply.headers.get('server')!r}")


def check_allowed_origin_server():
    del replies[:]          # from here on: only what the allow-list server said
    server = api.start_server(0, token=FIXED_TOKEN, allowed_origins=[ALLOWED_ORIGIN])
    port = server.port
    check(server.token == FIXED_TOKEN, "the token passed in was not used")

    r = request(port, "GET", "/scene", origin=ALLOWED_ORIGIN, token=FIXED_TOKEN)
    expect(r, 200, "allowed origin with the token")
    check(r.headers.get("access-control-allow-origin") == ALLOWED_ORIGIN,
          f"allowed origin not echoed: {r.headers}")
    check("origin" in r.headers.get("vary", "").lower(), "no Vary: Origin")

    pre = request(port, "OPTIONS", "/input", origin=ALLOWED_ORIGIN, headers={
        "Access-Control-Request-Method": "POST",
        "Access-Control-Request-Headers": "authorization,content-type"})
    check(pre.status == 204 and pre.body == b"", f"allowed preflight: {pre.status} {pre.body!r}")
    check(pre.headers.get("access-control-allow-origin") == ALLOWED_ORIGIN, "preflight origin not echoed")
    check("authorization" in pre.headers.get("access-control-allow-headers", "").lower(),
          "preflight does not allow the Authorization header")
    check("access-control-allow-credentials" not in pre.headers, "preflight allows credentials")

    before = list(keys_seen)
    expect(post_json(port, "/input", {"action": "key", "key": "Q"}, origin=ALLOWED_ORIGIN),
           401, "allowed origin without the token")
    check(keys_seen == before, "allowed origin without the token sent a key")
    expect(post_json(port, "/input", {"action": "key", "key": "Q"}, origin=ALLOWED_ORIGIN,
                     token=FIXED_TOKEN), 200, "allowed origin with the token, POST")
    check(keys_seen == before + [mcrfpy.Key.Q], "allowed origin's key did not arrive")

    for origin in (ATTACKER_ORIGIN, "null", "*", ALLOWED_ORIGIN + ".attacker.example",
                   "http://localhost:3001", "https://localhost:3000", ALLOWED_ORIGIN.upper(),
                   ALLOWED_ORIGIN + "/"):
        for r in (request(port, "GET", "/scene", origin=origin, token=FIXED_TOKEN),
                  request(port, "OPTIONS", "/input", origin=origin)):
            expect(r, 403, f"origin {origin!r} on a server allowing only {ALLOWED_ORIGIN}")
            check(cors_headers(r) == [], f"origin {origin!r} got {cors_headers(r)}")
    r = request(port, "GET", "/scene", token=FIXED_TOKEN)
    check(r.status == 200 and cors_headers(r) == [], "request without Origin on the allow-list server")
    expect(request(port, "GET", "/health", origin=ALLOWED_ORIGIN, token=FIXED_TOKEN,
                   host=f"rebind.attacker.example:{port}"), 403, "allowed origin, foreign Host")
    foreign_pre = request(port, "OPTIONS", "/input", origin=ALLOWED_ORIGIN,
                          host=f"rebind.attacker.example:{port}")
    expect(foreign_pre, 403, "allowed origin's preflight, foreign Host")
    check(cors_headers(foreign_pre) == [], "allowed origin's preflight, foreign Host, got CORS headers")
    expect(request(port, "GET", "/health", token=FIXED_TOKEN, origin=ALLOWED_ORIGIN,
                   extra=[("Origin", ALLOWED_ORIGIN)]), 400, "two Origin headers, both allowed")
    expect(request(port, "GET", "/health", token=FIXED_TOKEN, origin=ALLOWED_ORIGIN,
                   extra=[("Origin", ATTACKER_ORIGIN)]), 400, "two Origin headers, one allowed")
    expect(request(port, "GET", "/health", origin=ALLOWED_ORIGIN, token=FIXED_TOKEN,
                   extra=[("Authorization", f"Bearer {FIXED_TOKEN}")]), 400,
           "two Authorization headers on the allow-list server")
    # Every answer the allow-list server gave, to anyone: the only CORS origin it ever
    # names is the one it was given, never "*" (the list includes answers to requests
    # that carried that origin, so this is not vacuous).
    named = [reply.headers.get("access-control-allow-origin") for _w, reply in replies]
    check(len(replies) > 20, f"only {len(replies)} allow-list replies recorded")
    check(ALLOWED_ORIGIN in named, "no reply named the allowed origin: this check proves nothing")
    check(all(value in (None, ALLOWED_ORIGIN) for value in named),
          f"a reply allowed an origin that is not on the list: {sorted(set(map(str, named)))}")
    check("*" not in named, "wildcard CORS")
    api.stop_server()


def check_fail_early():
    """Bad arguments and a busy port raise from start_server(); nothing is left running."""
    bad = [
        (dict(port=-1), ValueError), (dict(port=70000), ValueError),
        (dict(port="8765"), TypeError), (dict(port=True), TypeError),
        (dict(port=0, token="short"), ValueError), (dict(port=0, token=""), ValueError),
        (dict(port=0, token="has spaces in it, so no good"), ValueError),
        (dict(port=0, token="line\r\nbreak-0123456789abcdef"), ValueError),
        (dict(port=0, token=12345678901234567890), TypeError),
        (dict(port=0, allowed_origins=["*"]), ValueError),
        (dict(port=0, allowed_origins=["null"]), ValueError),
        (dict(port=0, allowed_origins=["http://*.example.com"]), ValueError),
        (dict(port=0, allowed_origins=["http://localhost:3000/"]), ValueError),
        (dict(port=0, allowed_origins=["http://localhost:3000/app"]), ValueError),
        (dict(port=0, allowed_origins=["localhost:3000"]), ValueError),
        (dict(port=0, allowed_origins=["HTTP://LOCALHOST:3000"]), ValueError),
        (dict(port=0, allowed_origins="http://localhost:3000"), TypeError),
        (dict(port=0, allowed_origins=[b"http://localhost:3000"]), TypeError),
    ]
    for kwargs, expected in bad:
        try:
            api.start_server(**kwargs)
            check(False, f"start_server({kwargs}) did not raise")
            api.stop_server()
        except expected:
            pass
        except Exception as exc:  # noqa: BLE001
            check(False, f"start_server({kwargs}) raised {exc!r}, expected {expected.__name__}")
        check(api.get_server() is None, f"start_server({kwargs}) left a server behind")

    for unknown in ("host", "bind", "address"):
        try:
            api.start_server(0, **{unknown: "0.0.0.0"})
            check(False, f"start_server({unknown}=...) is accepted: the server can be exposed")
            api.stop_server()
        except TypeError:
            pass

    busy = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    busy.bind(("127.0.0.1", 0))
    busy.listen(1)
    try:
        api.start_server(busy.getsockname()[1])
        check(False, "start_server() on a port in use did not raise")
        api.stop_server()
    except OSError:
        pass
    finally:
        busy.close()
    check(api.get_server() is None, "a failed bind left a server behind")


done = threading.Event()
worker_error = []


def worker():
    try:
        check_default_server()
        check_default_replies()
        check_allowed_origin_server()
        check_fail_early()
    except BaseException as exc:  # noqa: BLE001 - reported on the main thread
        import traceback
        worker_error.append(traceback.format_exc())
    finally:
        done.set()


thread = threading.Thread(target=worker, name="api-client", daemon=True)
thread.start()

deadline = time.monotonic() + DEADLINE_SECONDS
while not done.is_set() and time.monotonic() < deadline:
    mcrfpy.step(STEP_SECONDS)
    time.sleep(0.0005)   # let the client and server threads have the GIL

check(done.is_set(), f"the client thread did not finish within {DEADLINE_SECONDS:g}s")
for text in worker_error:
    failures.append("client thread raised:\n" + text)

if failures:
    print(f"FAIL: {len(failures)} check(s)")
    for message in failures:
        print("  - " + message)
    sys.exit(1)

print(f"PASS ({default_reply_count} replies from the default server checked)")
sys.exit(0)
