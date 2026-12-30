"""#724 follow-ups: the game API server's actions, availability and robustness.

Where issue_724_api_server_access_test.py asks "who may talk to the server", this asks
what the server does with a client that may:

* an action is validated whole before any of it is sent, and a failure part-way releases
  what it pressed (hotkey with an unknown key, type with a number, click at 1e308);
* injection holds the frame lock only per injection, and waits happen outside it (the
  spy sleeps inside an injection and counts the frames the main thread completes);
* `stop_server()` from a Timer callback while a request is open returns promptly and the
  game keeps stepping (it used to deadlock the game for ever);
* a client that trickles a request is cut off at a whole-request deadline and delays
  nobody; connections beyond the cap are refused;
* ancient / malformed / oversize requests and other methods get a JSON refusal, no
  traceback on the console;
* the type-name bug: `click`, `grid_click`, affordance extraction and the /scene FOV
  filter work on a mcrfpy.Grid (whose type is named GridView).

Run: ./mcrogueface --headless --exec ../tests/regression/issue_724_api_server_actions_test.py
"""

import http.client
import io
import json
import socket
import sys
import threading
import time
import zlib

import mcrfpy

import api
from api import input_handler
from api import server as api_server

STEP_SECONDS = 0.016
TOKEN = "issue-724-actions-token-0123456789"

failures = []


def check(condition, message):
    if not condition:
        failures.append(message)
    return bool(condition)


# --- the lab: a button, a grid with a perspective entity and two others -------------
scene = mcrfpy.Scene("lab")
events = []      # (key, action) the scene's key handler saw
clicks = []      # (pos, button, action) the button's on_click saw
cell_clicks = []


def on_key(key, action):
    events.append((key, action))


scene.on_key = on_key

button = mcrfpy.Frame(pos=(300, 50), size=(120, 40))
button.name = "button"
button.on_click = lambda pos, btn, act: clicks.append((pos, btn, act))
button.children.append(mcrfpy.Caption(text="Play", pos=(10, 10)))
scene.children.append(button)

GRID_POS, GRID_SIZE = (50, 200), (320, 240)
grid = mcrfpy.Grid(grid_size=(10, 8), pos=GRID_POS, size=GRID_SIZE, texture=mcrfpy.default_texture)
grid.name = "map"
for gx in range(10):
    for gy in range(8):
        point = grid.at(gx, gy)
        point.walkable = True
        point.transparent = True
grid.on_cell_click = lambda cell, btn, act: cell_clicks.append((cell, btn, act))
player = mcrfpy.Entity(grid_pos=(1, 1))
player.name = "player"
near = mcrfpy.Entity(grid_pos=(2, 1))
near.name = "near"
far = mcrfpy.Entity(grid_pos=(9, 7))
far.name = "far"
for entity in (player, near, far):
    grid.entities.append(entity)
grid.fov_radius = 3
grid.perspective = player
player.update_visibility()
scene.children.append(grid)
mcrfpy.current_scene = scene

frames = [0]          # frames the main thread has completed
paused = threading.Event()   # the main thread stops stepping while this is set
is_paused = threading.Event()   # it has stopped


# --- raw HTTP client ---------------------------------------------------------------
class Reply:
    def __init__(self, status, headers, body):
        self.status, self.body = status, body
        self.headers = {k.lower(): v for k, v in headers}

    def json(self):
        return json.loads(self.body)


def request(port, method, path, *, body=None, authed=True):
    conn = http.client.HTTPConnection("127.0.0.1", port)
    try:
        headers = {}
        if authed:
            headers["Authorization"] = f"Bearer {TOKEN}"
        if body is not None:
            headers["Content-Type"] = "application/json"
            body = json.dumps(body) if not isinstance(body, (str, bytes)) else body
        conn.request(method, path, body=body, headers=headers)
        response = conn.getresponse()
        return Reply(response.status, response.getheaders(), response.read())
    finally:
        conn.close()


def act(port, payload):
    return request(port, "POST", "/input", body=payload)


def raw(port, data):
    """Send raw bytes, return everything the server answers before it closes."""
    sock = socket.create_connection(("127.0.0.1", port))
    try:
        try:
            # NOSIGNAL: the embedded interpreter does not ignore SIGPIPE, and the server
            # may answer (and close) before an oversize request has been sent in full.
            sock.sendall(data, socket.MSG_NOSIGNAL)
        except OSError:
            pass
        out = b""
        while True:
            try:
                chunk = sock.recv(65536)
            except ConnectionResetError:
                break
            if not chunk:
                break
            out += chunk
        return out
    finally:
        sock.close()


def status_of(answer):
    return int(answer.split(b" ", 2)[1]) if answer.startswith(b"HTTP/") else None


def expect(reply, status, what):
    return check(reply.status == status,
                 f"{what}: expected {status}, got {reply.status} {reply.body[:160]!r}")


def wait_until(condition):
    """Until condition() holds. A condition that never does is a hang, which the test runner
    reports (tests/hang_watch.py); how long it takes is the machine's business."""
    while not condition():
        time.sleep(0.005)


def wait_frames(count):
    """Until the main thread has completed `count` more frames."""
    end = frames[0] + count
    wait_until(lambda: frames[0] >= end)


def open_connections(server):
    """{socket: state} of the connections the server has accepted and not finished with."""
    with server.server._connections_lock:
        return dict(server.server._connections)


class deadlines:
    """with deadlines(headers=, body=): the server's request deadlines, for connections made
    inside. NEVER: a check that must be about something else than the deadline."""
    NEVER = 1e6

    def __init__(self, headers=NEVER, body=NEVER):
        self.values = headers, body

    def __enter__(self):
        self.saved = api_server.REQUEST_HEADER_DEADLINE_SECONDS, api_server.REQUEST_DEADLINE_SECONDS
        api_server.REQUEST_HEADER_DEADLINE_SECONDS, api_server.REQUEST_DEADLINE_SECONDS = self.values

    def __exit__(self, *exc):
        api_server.REQUEST_HEADER_DEADLINE_SECONDS, api_server.REQUEST_DEADLINE_SECONDS = self.saved


# --- offline checks (main thread, before the loop starts) --------------------------
def check_key_tables():
    """KEY_NAMES / TYPEABLE are mirrors of the C++ tables: prove they match its behaviour."""
    for name in sorted(input_handler.KEY_NAMES):
        try:
            mcrfpy.automation.keyDown(name)
            mcrfpy.automation.keyUp(name)
        except Exception as exc:  # noqa: BLE001
            check(False, f"KEY_NAMES lists {name!r} but keyDown refuses it: {exc!r}")
    for name in ("nosuchkey", "shiftt", "f16", "", "capslock", "ctrl+s", "\x00"):
        try:
            mcrfpy.automation.keyDown(name)
            mcrfpy.automation.keyUp(name)
            check(name in input_handler.KEY_NAMES,
                  f"keyDown accepts {name!r}, which KEY_NAMES does not list")
        except Exception:  # noqa: BLE001
            check(name not in input_handler.KEY_NAMES, f"KEY_NAMES lists {name!r}, keyDown refuses")
    for ch in sorted(input_handler.TYPEABLE):
        try:
            mcrfpy.automation.typewrite(ch)
        except Exception as exc:  # noqa: BLE001
            check(False, f"TYPEABLE lists {ch!r} but typewrite refuses it: {exc!r}")
    for ch in ("é", "☃", "\x00", "\x1b", "\r"):
        try:
            mcrfpy.automation.typewrite(ch)
            check(ch in input_handler.TYPEABLE, f"typewrite accepts {ch!r}, TYPEABLE does not list it")
        except Exception:  # noqa: BLE001
            check(ch not in input_handler.TYPEABLE, f"TYPEABLE lists {ch!r}, typewrite refuses")
    del events[:]


# --- online checks (client thread) -------------------------------------------------
def check_validation(port):
    """Each refused action is a 400 that sent NOTHING; a failure part-way lets go."""
    del events[:]
    bad = [
        {"action": "hotkey", "keys": ["shift", "ctrl", "nosuchkey"]},
        {"action": "hotkey", "keys": ["shift", "shift"]},
        {"action": "hotkey", "keys": []},
        {"action": "hotkey", "keys": ["a"] * 9},
        {"action": "hotkey", "keys": "ctrl"},
        {"action": "hotkey", "keys": ["ctrl", 5]},
        {"action": "key", "key": "nosuchkey"},
        {"action": "key", "key": 5},
        {"action": "type", "text": 12345},
        {"action": "type", "text": "abé"},
        {"action": "type", "text": "ab", "interval": 5},
        {"action": "click", "x": 1e308, "y": 1},
        {"action": "click", "x": 10 ** 30, "y": 1},
        {"action": "click", "x": 1, "y": -10 ** 400},
        {"action": "click", "x": float("nan"), "y": 1},
        {"action": "click", "x": 1, "y": 1, "clicks": 0},
        {"action": "click", "x": 1, "y": 1, "button": "side"},
        {"action": "move", "x": 1, "y": 10 ** 30},
        {"action": "drag", "end_x": 1, "end_y": 1, "start_x": 5},
        {"action": "grid_click", "cell": {"x": 99, "y": 0}},
        {"action": "grid_click", "cell": {"x": 0, "y": 0}, "grid_id": "nosuchgrid"},
        {"action": "grid_click", "cell": {"x": "1", "y": 0}},
        {"action": "click_affordance", "label": "no such thing"},
        {"action": "click_affordance", "id": 99999},
        {"action": "click_affordance"},
    ]
    for payload in bad:
        before = (len(events), len(clicks), len(cell_clicks))
        text = json.dumps(payload, allow_nan=True) if not any(
            isinstance(v, int) and abs(v) > 10 ** 300 for v in payload.values()) else None
        r = act(port, text if text is not None else json.dumps(payload))
        expect(r, 400, f"refused action {str(payload)[:70]}")
        check(b"Traceback" not in r.body, f"traceback in the answer to {payload}")
        check((len(events), len(clicks), len(cell_clicks)) == before,
              f"refused action {str(payload)[:70]} changed the game: {events[-4:]}")
    check(events == [], f"refused actions pressed keys: {events}")

    # Failure part-way: the 3rd keyDown raises. The two keys already down must go up.
    real_down = mcrfpy.automation.keyDown
    calls = []

    def flaky_down(name):
        calls.append(name)
        if len(calls) == 3:
            raise OSError("injected failure")
        return real_down(name)

    mcrfpy.automation.keyDown = flaky_down
    saved_stderr, console = sys.stderr, io.StringIO()
    sys.stderr = console         # the server prints the failure's traceback to the console
    try:
        r = act(port, {"action": "hotkey", "keys": ["shift", "ctrl", "a"]})
    finally:
        sys.stderr = saved_stderr
        mcrfpy.automation.keyDown = real_down
    check("injected failure" in console.getvalue(),
          "the failure's details did not reach the game's console")
    expect(r, 500, "hotkey whose 3rd key fails")
    check(b"injected" not in r.body and b"Traceback" not in r.body, "500 leaks the failure")
    down = [k for k, a in events if a == mcrfpy.InputState.PRESSED]
    up = [k for k, a in events if a == mcrfpy.InputState.RELEASED]
    check(len(down) == 2 and sorted(map(int, down)) == sorted(map(int, up)),
          f"keys pressed before the failure were not released: down={down} up={up}")
    check(len(act(port, {"action": "key", "key": "A"}).body) > 0, "server unusable after a failure")

    # Valid actions still work, and report what they did.
    del events[:]
    r = act(port, {"action": "hotkey", "keys": ["control", "s"]})
    expect(r, 200, "hotkey ctrl+s")
    names = [(int(k), a) for k, a in events]
    check(len(names) == 4 and [a for _k, a in names] == [
        mcrfpy.InputState.PRESSED, mcrfpy.InputState.PRESSED,
        mcrfpy.InputState.RELEASED, mcrfpy.InputState.RELEASED],
        f"hotkey was not down, down, up, up: {events}")
    del events[:]
    expect(act(port, {"action": "type", "text": "Hi"}), 200, "type")
    check(len([e for e in events if e[1] == mcrfpy.InputState.PRESSED]) >= 2, f"typed: {events}")


def check_clicks(port):
    """The type-name bug: click / click_affordance / grid_click and affordance extraction."""
    del clicks[:]
    r = act(port, {"action": "click", "x": 350, "y": 70})
    expect(r, 200, "click on the button")
    check([(c[1], c[2]) for c in clicks] == [(mcrfpy.MouseButton.LEFT, mcrfpy.InputState.PRESSED)]
          or any(c[2] == mcrfpy.InputState.PRESSED for c in clicks),
          f"click did not reach the button's on_click: {clicks}")
    check(all(abs(c[0].x - 350) < 1 and abs(c[0].y - 70) < 1 for c in clicks), f"click position: {clicks}")

    aff = request(port, "GET", "/affordances").json()["affordances"]
    kinds = {a["element_type"] for a in aff}
    check("Grid" in kinds, f"no Grid affordance (GridView type-name bug): {aff}")
    check("Frame" in kinds, f"no Frame affordance: {aff}")
    grid_aff = [a for a in aff if a["element_type"] == "Grid"][0]
    check(grid_aff["type"] == "interactive_grid" and "grid_cell_click" in grid_aff["actions"],
          f"grid affordance: {grid_aff}")
    b = grid_aff["bounds"]
    check(abs(b["x"] - GRID_POS[0]) < 1 and abs(b["y"] - GRID_POS[1]) < 1
          and abs(b["w"] - GRID_SIZE[0]) < 1 and abs(b["h"] - GRID_SIZE[1]) < 1,
          f"grid bounds are not its screen box: {b}")
    frame_aff = [a for a in aff if a["element_type"] == "Frame"][0]
    check(frame_aff["label"] == "Play", f"button label: {frame_aff}")

    del clicks[:]
    expect(act(port, {"action": "click_affordance", "label": "play"}), 200, "click_affordance by label")
    check(any(c[2] == mcrfpy.InputState.PRESSED for c in clicks), f"click_affordance missed: {clicks}")
    del clicks[:]
    expect(act(port, {"action": "click_affordance", "id": frame_aff["id"]}), 200,
           "click_affordance by id")
    check(any(c[2] == mcrfpy.InputState.PRESSED for c in clicks), f"click_affordance(id) missed: {clicks}")

    del cell_clicks[:]
    r = act(port, {"action": "grid_click", "cell": {"x": 3, "y": 2}})
    expect(r, 200, "grid_click")
    pressed = [c for c in cell_clicks if c[2] == mcrfpy.InputState.PRESSED]
    check(len(pressed) == 1 and (int(pressed[0][0].x), int(pressed[0][0].y)) == (3, 2),
          f"grid_click(3,2) reached cell {[(c[0].x, c[0].y) for c in cell_clicks]}")
    del cell_clicks[:]
    expect(act(port, {"action": "grid_click", "grid_id": "map", "cell": {"x": 0, "y": 0}}), 200,
           "grid_click by name")
    pressed = [c for c in cell_clicks if c[2] == mcrfpy.InputState.PRESSED]
    check(len(pressed) == 1 and (int(pressed[0][0].x), int(pressed[0][0].y)) == (0, 0),
          f"grid_click(0,0) reached {[(c[0].x, c[0].y) for c in cell_clicks]}")


def check_scene_fov(port):
    """/scene hides what the perspective entity cannot see; omniscient=true shows it."""
    def entity_names(path):
        scene_json = request(port, "GET", path).json()
        grids = []

        def walk(element):
            if element.get("type") == "Grid":
                grids.append(element)
            for child in element.get("children", []) or []:
                walk(child)
        for element in scene_json.get("elements", scene_json.get("children", [])):
            walk(element)
        check(len(grids) == 1, f"{path}: {len(grids)} grids in {list(scene_json)}")
        return grids[0], sorted(e.get("name") for e in grids[0]["entities"])

    fov_grid, fov = entity_names("/scene")
    omni_grid, omni = entity_names("/scene?omniscient=true")
    check("far" not in fov, f"FOV-filtered /scene shows the entity out of sight: {fov}")
    check("player" in fov and "near" in fov, f"FOV-filtered /scene lost visible entities: {fov}")
    check(omni == ["far", "near", "player"], f"omniscient /scene: {omni}")
    check(fov_grid["perspective"]["hidden_entities"] == 1, f"hidden count: {fov_grid['perspective']}")
    check("Omniscient" in omni_grid["perspective"]["note"], f"omniscient note: {omni_grid['perspective']}")


def check_png(port):
    shots = [request(port, "GET", "/screenshot") for _ in range(3)]
    for r in shots:
        check(r.status == 200 and r.body.startswith(b"\x89PNG\r\n\x1a\n"), "screenshot is not a PNG")
    body = shots[0].body
    width, height = int.from_bytes(body[16:20], "big"), int.from_bytes(body[20:24], "big")
    idat = body[body.index(b"IDAT") + 4:body.rindex(b"IEND") - 8]
    check(len(zlib.decompress(idat)) == height * (1 + width * 4),
          f"screenshot pixel data does not match its {width}x{height} header")
    check((width, height) == tuple(int(n) for n in mcrfpy.Window.get().resolution), "screenshot size")


def check_lock_discipline(port):
    """Injection holds the frame lock (no frame completes meanwhile); waits do not."""
    real_down, real_type = mcrfpy.automation.keyDown, mcrfpy.automation.typewrite
    seen = {}

    def held_down(name):
        if "frames" not in seen:                       # first injection of the action
            seen["thread"] = threading.current_thread()
            before = frames[0]
            time.sleep(0.4)
            seen["frames"] = frames[0] - before
        return real_down(name)

    mcrfpy.automation.keyDown = held_down
    try:
        expect(act(port, {"action": "key", "key": "A"}), 200, "key with a slow injection")
    finally:
        mcrfpy.automation.keyDown = real_down
    check(seen.get("thread") is not threading.main_thread(), "injection ran on the main thread")
    # Lock held: the main thread cannot finish more than the frame it was already in.
    check(seen.get("frames", 99) <= 2,
          f"{seen.get('frames')} frames completed while an injection was running: "
          "the injection is not inside mcrfpy.lock()")

    stamps = []

    def timed_type(text):
        stamps.append(frames[0])
        return real_type(text)

    class FrameClock:
        """input_handler's `time`: its wait between characters lasts five frames, not seconds."""
        waits = []

        @classmethod
        def sleep(cls, seconds):
            cls.waits.append(seconds)
            wait_frames(5)     # never ends if the caller holds the frame lock

    real_time = input_handler.time
    mcrfpy.automation.typewrite = timed_type
    input_handler.time = FrameClock
    try:
        expect(act(port, {"action": "type", "text": "ab", "interval": 0.5}), 200, "type with interval")
    finally:
        mcrfpy.automation.typewrite = real_type
        input_handler.time = real_time
    check(FrameClock.waits == [0.5], f"waits for a 0.5 s interval between two characters: {FrameClock.waits}")
    check(len(stamps) == 2 and stamps[1] - stamps[0] >= 5,
          f"frames between two typed characters, five frames apart: {stamps} "
          "(the characters were typed in one go)")


def check_stop_from_callback(port, state):
    """A Timer callback calls api.stop_server() while a /wait is open."""
    h = request(port, "GET", "/wait?timeout=0").json()["hash"]
    result = state["wait_result"] = {}
    real_hash, polls = api_server.get_scene_hash, []

    def counted_hash():
        polls.append(1)
        return real_hash()

    def waiter():
        try:
            conn = http.client.HTTPConnection("127.0.0.1", port)
            conn.request("GET", f"/wait?timeout=30&scene_hash={h}",
                         headers={"Authorization": f"Bearer {TOKEN}"})
            result["status"] = conn.getresponse().status
        except OSError as exc:
            result["status"] = repr(exc)

    thread = threading.Thread(target=waiter, daemon=True)
    api_server.get_scene_hash = counted_hash
    try:
        thread.start()
        wait_until(lambda: len(polls) >= 2)  # the request is open and polling
    finally:
        api_server.get_scene_hash = real_hash
    state["stop_requested"] = True
    state["stopped"].wait()
    check(state["wait_open_after_stop"], "stop_server() waited for the open /wait to finish")
    wait_frames(10)                          # the game goes on
    thread.join()
    check(result.get("status") in (200, 503) or isinstance(result.get("status"), str),
          f"/wait after stop: {result}")
    check(api.get_server() is None, "stop_server() left a server")
    try:
        request(port, "GET", "/health")
        check(False, "the stopped server still answers")
    except OSError:
        pass


def check_slow_clients(server):
    """A client that trickles its request holds nobody up, and is cut off by the deadline."""
    port = server.port

    def trickle(kind, stop, closed):
        sock = socket.create_connection(("127.0.0.1", port))
        try:
            if kind == "headers":
                sock.sendall(b"GET /health HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nX-Pad: " % port,
                             socket.MSG_NOSIGNAL)
            else:
                # AUTHENTICATED: when the deadline cuts it off, the server's 400 is
                # written to a socket it has shut down. Without MSG_NOSIGNAL that
                # write is a SIGPIPE, which ends the game (exit 141); the engine
                # leaves SIGPIPE at its default.
                sock.sendall(b"POST /input HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n"
                             b"Authorization: Bearer %s\r\n"
                             b"Content-Type: application/json\r\nContent-Length: 60000\r\n\r\n"
                             % (port, TOKEN.encode()), socket.MSG_NOSIGNAL)
            # A byte now and then, never finishing: only the server ends this (or `stop`).
            while not stop.is_set():
                sock.sendall(b"a", socket.MSG_NOSIGNAL)
                time.sleep(0.05)
        except OSError:
            closed.set()
        sock.close()

    def start(kind):
        stop, closed = threading.Event(), threading.Event()
        t = threading.Thread(target=trickle, args=(kind, stop, closed), daemon=True)
        t.start()
        return t, stop, closed

    for kind in ("headers", "body"):
        with deadlines():       # it is never cut off: others must be served beside it
            t, stop, closed = start(kind)
            # Its headers are in, for a body; for headers, the server has the connection.
            wait_until(lambda: any(s["headers"] == (kind == "body")
                                   for s in open_connections(server).values()))
            expect(request(port, "GET", "/health"), 200, f"/health during a trickled {kind}")
            check(not closed.is_set(), f"the trickled {kind} did not last until /health was answered")
            stop.set()
            t.join()
            wait_until(lambda: not open_connections(server))
        with deadlines(headers=1.0 if kind == "headers" else deadlines.NEVER, body=1.5):
            t, stop, closed = start(kind)
            t.join()            # `stop` is never set: the server's deadline ends it
            check(closed.is_set(), f"the trickling client ({kind}) was not cut off")
            wait_until(lambda: not open_connections(server))
    expect(request(port, "GET", "/health"), 200, "/health after the trickled authenticated body")


def check_idle_connections(server):
    """Idle connections cannot hold the slots: the oldest one that has not sent its
    headers is dropped for a new one, and a connection past its headers is not."""
    port = server.port
    cap = api_server.MAX_CONNECTIONS

    def idle_socket():
        sock = socket.create_connection(("127.0.0.1", port))
        sock.sendall(b"GET /health HTTP/1.1\r\n", socket.MSG_NOSIGNAL)
        return sock

    # Every slot held by a silent socket (a request line and no headers), over and over. With no
    # header deadline, only dropping one of them can let the request in.
    for round_number in range(3):
        with deadlines():
            idle = [idle_socket() for _ in range(cap)]
            wait_until(lambda: len(open_connections(server)) == cap)
            expect(request(port, "GET", "/health"), 200,
                   f"/health with {cap} idle connections (round {round_number})")
            for sock in idle:
                sock.close()
            wait_until(lambda: not open_connections(server))

    # A flood of idle connects from two threads while an authenticated client works. The server
    # drops the oldest idle connection, so a client is safe while fewer than `cap` newer ones
    # arrive before its headers do: the flood is that fast, counted per request, not per second.
    permits, made, total = threading.Semaphore(0), [0], [0]
    count_lock = threading.Lock()
    stop_flood = threading.Event()

    def flood():
        socks = []
        while True:
            permits.acquire()
            if stop_flood.is_set():
                break
            try:
                socks.append(idle_socket())
            except OSError:
                pass
            if len(socks) > 40:
                socks.pop(0).close()
            with count_lock:
                made[0] += 1
        for sock in socks:
            sock.close()

    def allow(n):
        total[0] += n
        permits.release(n)

    def flood_is_through():
        wait_until(lambda: made[0] == total[0])

    with deadlines():
        flooders = [threading.Thread(target=flood, daemon=True) for _ in range(2)]
        for t in flooders:
            t.start()
        allow(cap)
        flood_is_through()
        good = 0
        for _ in range(20):
            allow(cap - 2)
            try:
                if request(port, "GET", "/health").status == 200:
                    good += 1
            except OSError:
                pass
            flood_is_through()
        stop_flood.set()
        permits.release(len(flooders))
        for t in flooders:
            t.join()
        wait_until(lambda: not open_connections(server))
    check(good == 20, f"only {good}/20 authenticated requests got through an idle-connect flood")

    # Connections that HAVE sent their headers (a POST waiting for its body) are not
    # evicted, so with all slots in use the next connection is turned away...
    def waiting_bodies():
        waiting = []
        for _ in range(cap):
            sock = socket.create_connection(("127.0.0.1", port))
            sock.sendall(b"POST /input HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nAuthorization: Bearer %s\r\n"
                         b"Content-Type: application/json\r\nContent-Length: 100\r\n\r\n"
                         % (port, TOKEN.encode()), socket.MSG_NOSIGNAL)
            waiting.append(sock)
        return waiting

    with deadlines():
        waiting = waiting_bodies()
        wait_until(lambda: sum(s["headers"] for s in open_connections(server).values()) == cap)
        extra = raw(port, b"GET /health HTTP/1.1\r\nHost: 127.0.0.1:%d\r\n\r\n" % port)
        check(extra == b"", f"a connection over the cap was served: {extra[:60]!r}")
        for sock in waiting:
            sock.close()
        wait_until(lambda: not open_connections(server))
    # ...and the body deadline frees them, though the clients stay connected.
    with deadlines(body=1.5):
        waiting = waiting_bodies()
        for sock in waiting:
            while sock.recv(65536):
                pass
        wait_until(lambda: not open_connections(server))
        expect(request(port, "GET", "/health"), 200, "/health after the waiting bodies timed out")
        for sock in waiting:
            sock.close()


def check_expired_request_not_served(server):
    """A request cut off by the deadline mid-headers is dropped, not answered from the
    headers that had arrived (they could be a truncated, different request)."""
    port = server.port
    served = []
    real_log = api_server.GameAPIHandler.log_message
    api_server.GameAPIHandler.log_message = lambda self, fmt, *args: served.append(fmt % args)
    try:
        sock = socket.create_connection(("127.0.0.1", port))
        sock.sendall(b"GET /health HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nAuthorization: Bearer %s\r\nX-Pad: "
                     % (port, TOKEN.encode()), socket.MSG_NOSIGNAL)
        answer = sock.recv(65536)       # b"": the server's deadline shut the connection
        wait_until(lambda: not open_connections(server))
        sock.close()
    finally:
        api_server.GameAPIHandler.log_message = real_log
    check(answer == b"" and served == [],
          f"a request cut off mid-headers was served: {served} {answer[:80]!r}")


def check_gate_and_transfer_encoding(server):
    """Concurrent actions do not interleave; Transfer-Encoding is refused."""
    port = server.port
    real_down, real_up = mcrfpy.automation.keyDown, mcrfpy.automation.keyUp
    held = [0]
    peak = [0]
    guard = threading.Lock()

    def down(name):
        with guard:
            held[0] += 1
            peak[0] = max(peak[0], held[0])
        return real_down(name)

    def up(name):
        with guard:
            held[0] -= 1
        return real_up(name)

    combos = [["ctrl", "shift", "a"], ["alt", "shift", "b"], ["ctrl", "alt", "c"],
              ["shift", "d"], ["ctrl", "e"], ["alt", "f"], ["ctrl", "shift", "alt"], ["g", "h", "i"]]
    codes = []
    mcrfpy.automation.keyDown, mcrfpy.automation.keyUp = down, up
    try:
        threads = [threading.Thread(
            target=lambda c=c: codes.append(act(port, {"action": "hotkey", "keys": c}).status),
            daemon=True) for c in combos]
        for t in threads:
            t.start()
        for t in threads:
            t.join()
    finally:
        mcrfpy.automation.keyDown, mcrfpy.automation.keyUp = real_down, real_up
    check(codes == [200] * len(combos), f"concurrent hotkeys: {codes}")
    largest = max(len(c) for c in combos)
    check(peak[0] <= largest,
          f"{peak[0]} keys were held at once by concurrent actions (largest combo: {largest}): "
          "two clients' actions interleaved")
    check(held[0] == 0, f"{held[0]} keys left held after concurrent actions")

    # (the helper sends Content-Length; add Transfer-Encoding as well)
    answer = raw(port, (b"POST /input HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nAuthorization: Bearer %s\r\n"
                        b"Content-Type: application/json\r\nTransfer-Encoding: chunked\r\n\r\n"
                        b"1a\r\n{\"action\":\"key\",\"key\":\"M\"}\r\n0\r\n\r\n")
                 % (port, TOKEN.encode()))
    check(status_of(answer) in (400, 501), f"Transfer-Encoding request: {answer[:60]!r}")
    del events[:]
    answer = raw(port, (b"POST /input HTTP/1.1\r\nHost: 127.0.0.1:%d\r\nAuthorization: Bearer %s\r\n"
                        b"Content-Type: application/json\r\nContent-Length: 26\r\n"
                        b"Transfer-Encoding: chunked\r\n\r\n{\"action\":\"key\",\"key\":\"M\"}")
                 % (port, TOKEN.encode()))
    check(status_of(answer) in (400, 501), f"Transfer-Encoding + Content-Length request: {answer[:60]!r}")
    check(events == [], f"a Transfer-Encoding request injected keys: {events}")


def check_screenshot_unavailable(port):
    """No display (or a frame being drawn): 503 and one console line, not a traceback."""
    class Ns:
        pass
    shim = Ns()
    shim.__dict__.update({k: getattr(mcrfpy, k) for k in ("lock",)})

    def refuse():
        raise RuntimeError("Window.screenshot() needs a display, and none is available\nsecond line")
    window = Ns()
    window.resolution = (1, 1)
    window.screenshot = refuse
    shim.Window = Ns()
    shim.Window.get = staticmethod(lambda: window)
    real, saved_stderr, saved_stdout = api_server.mcrfpy, sys.stderr, sys.stdout
    err, out = io.StringIO(), io.StringIO()
    api_server.mcrfpy, sys.stderr, sys.stdout = shim, err, out
    try:
        r = request(port, "GET", "/screenshot")
    finally:
        api_server.mcrfpy, sys.stderr, sys.stdout = real, saved_stderr, saved_stdout
    expect(r, 503, "/screenshot with no display")
    check("Traceback" not in err.getvalue() + out.getvalue(),
          f"/screenshot without a display printed a traceback: {err.getvalue()[-200:]}")
    check("needs a display" in out.getvalue(), f"no one-line console message: {out.getvalue()!r}")
    expect(request(port, "GET", "/screenshot"), 200, "/screenshot afterwards")


def check_stop_with_waiting_request(server):
    """A request waiting for the frame lock when the server stops does not run."""
    port = server.port
    paused.set()
    is_paused.wait()                    # the main thread is no longer stepping
    result = {}

    def waiter():
        try:
            result["status"] = request(port, "GET", "/scene").status
        except OSError as exc:
            result["status"] = repr(exc)

    thread = threading.Thread(target=waiter, daemon=True)
    thread.start()
    wait_until(lambda: mcrfpy.get_metrics()["lock_waiting"] == 1)   # inside mcrfpy.lock()
    api.stop_server()
    paused.clear()
    thread.join()
    check(result.get("status") == 503,
          f"a request waiting for the lock when the server stopped answered {result.get('status')}, "
          "not 503: it ran after the stop")


def check_bad_requests(port):
    """Ancient, malformed and unusual requests: a JSON refusal, nothing on stderr."""
    saved, captured = sys.stderr, io.StringIO()
    sys.stderr = captured
    try:
        host = b"Host: 127.0.0.1:%d\r\n" % port
        auth = b"Authorization: Bearer " + TOKEN.encode() + b"\r\n"
        cases = {
            "HTTP/0.9": b"GET /health\r\n\r\n",
            "HTTP/0.9 other method": b"POST /input\r\n\r\n",
            "garbage": b"\x00\x01\x02 \xff\xfe\r\n\r\n",
            "no version": b"GET\r\n\r\n",
            "bad version": b"GET /health HTTP/9.9\r\n" + host + b"\r\n",
            "unknown method": b"FOO /health HTTP/1.1\r\n" + host + auth + b"\r\n",
            "HEAD": b"HEAD /health HTTP/1.1\r\n" + host + auth + b"\r\n",
            "PUT": b"PUT /health HTTP/1.1\r\n" + host + auth + b"Content-Length: 0\r\n\r\n",
            "DELETE": b"DELETE /metadata HTTP/1.1\r\n" + host + auth + b"\r\n",
            "oversize request line": b"GET /" + b"a" * 70000 + b" HTTP/1.1\r\n" + host + b"\r\n",
            "oversize header": b"GET /health HTTP/1.1\r\n" + host + b"X: " + b"a" * 70000 + b"\r\n\r\n",
            "many headers": b"GET /health HTTP/1.1\r\n" + host + b"".join(b"X%d: 1\r\n" % i for i in range(300)) + b"\r\n",
        }
        for what, data in cases.items():
            answer = raw(port, data)
            code = status_of(answer)
            if what.startswith("HTTP/0.9") and not answer.startswith(b"HTTP/"):
                # HTTP/0.9 has no status line or headers: the refusal is the bare JSON body.
                check(answer.startswith(b"{") and "error" in json.loads(answer),
                      f"{what}: {answer[:80]!r}")
                continue
            check(code is not None and 400 <= code < 600, f"{what}: no HTTP error answer: {answer[:80]!r}")
            body = answer.split(b"\r\n\r\n", 1)[-1]
            if what != "HEAD":
                try:
                    check("error" in json.loads(body), f"{what}: not the JSON refusal: {body[:80]!r}")
                except ValueError:
                    check(False, f"{what}: the refusal is not JSON: {answer[:120]!r}")
            check(b"<html" not in answer.lower() and b"Python" not in answer,
                  f"{what}: library error page or version in the answer")
        for what, data, code in (("unknown method, wrong Host", b"FOO /health HTTP/1.1\r\nHost: evil.example\r\n\r\n", None),
                                 ("PUT, wrong Host", b"PUT /health HTTP/1.1\r\nHost: evil.example\r\nContent-Length: 0\r\n\r\n", 403)):
            answer = raw(port, data)
            check(status_of(answer) in (403, 501, 400) and (code is None or status_of(answer) == code),
                  f"{what}: {answer[:80]!r}")
        expect(request(port, "GET", "/health"), 200, "/health after the bad requests")
    finally:
        sys.stderr = saved
    check("Traceback" not in captured.getvalue(), f"bad requests printed a traceback:\n{captured.getvalue()[-600:]}")


done = threading.Event()
worker_error = []
state = {"stop_requested": False, "stopped": threading.Event()}


def worker():
    try:
        server = api.start_server(0, token=TOKEN)
        port = server.port
        check_validation(port)
        check_clicks(port)
        check_scene_fov(port)
        check_png(port)
        check_lock_discipline(port)
        check_bad_requests(port)
        check_slow_clients(server)
        check_idle_connections(server)
        check_expired_request_not_served(server)
        check_gate_and_transfer_encoding(server)
        check_screenshot_unavailable(port)
        check_stop_with_waiting_request(server)
        server = api.start_server(0, token=TOKEN)
        port = server.port
        check_stop_from_callback(port, state)
        # A server started after another was stopped still takes screenshots.
        server2 = api.start_server(0, token=TOKEN)
        r = request(server2.port, "GET", "/screenshot")
        check(r.status == 200 and r.body.startswith(b"\x89PNG"), f"screenshot after a restart: {r.status}")
        api.stop_server()
    except BaseException:  # noqa: BLE001 - reported on the main thread
        import traceback
        worker_error.append(traceback.format_exc())
    finally:
        done.set()


def stopper(timer, runtime):
    if state["stop_requested"] and not state["stopped"].is_set():
        api.stop_server()                       # on the main thread, inside a frame
        state["wait_open_after_stop"] = "status" not in state["wait_result"]
        state["stopped"].set()


check_key_tables()
mcrfpy.Timer("stopper", stopper, 20)
thread = threading.Thread(target=worker, name="api-client", daemon=True)
thread.start()

while not done.is_set():
    if paused.is_set():
        is_paused.set()
        time.sleep(0.01)
        continue
    mcrfpy.step(STEP_SECONDS)
    frames[0] += 1
    time.sleep(0.0005)

for text in worker_error:
    failures.append("client thread raised:\n" + text)

if failures:
    print(f"FAIL: {len(failures)} check(s)")
    for message in failures:
        print("  - " + message)
    sys.exit(1)

print("PASS")
sys.exit(0)
