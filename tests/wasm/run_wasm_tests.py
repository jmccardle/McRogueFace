#!/usr/bin/env python3
"""Headless-browser smoke tests for McRogueFace WASM builds (issues #239, #473).

Serves a built web directory, drives it with a headless Chromium via Playwright,
and exercises the real JS interop surface exported from
``src/platform/EmscriptenStubs.cpp``, called through ``Module.ccall``:

    run_python_string_with_output(code) -> stdout+stderr+repr/traceback
    reset_python_environment()          -> int
    get_python_state()                  -> "OK" | "NOT_INITIALIZED" | "ERROR_SET: <msg>"
    clear_python_error()
    get_python_globals_count()          -> int

Calling the exports directly, rather than the ``window.runPython`` wrappers that
only the dev/playground shell (src/shell.html) defines, is what lets the same
suite test the shipped game build (build-wasm-game, src/shell_game.html), which
is what the release WASM zip contains (#473).

This is a HOST-side tool (system Python + Playwright), separate from mcrfpy's
embedded interpreter. Its first check (#704) is that the page's own /scripts/game.py
boots: the main loop runs frames and the page prints no Python error. It validates
that the web build boots, that Python runs,
and that the interpreter recovers from errors -- the substrate the #388
cross-backend screenshot-diff harness will build on.

Usage:
    python run_wasm_tests.py [--build-dir DIR] [--url URL] [--port N]   # DIR: build-playground
                             [--headed] [--timeout MS] [-v]

Setup (see tests/wasm/README.md):
    python3 -m venv .venv-wasmtest
    .venv-wasmtest/bin/pip install playwright
    .venv-wasmtest/bin/python -m playwright install chromium-headless-shell

Exit code 0 = all tests passed, 1 = a test failed, 2 = harness/setup error.
"""
import argparse
import functools
import math
import http.server
import re
import socket
import socketserver
import sys
import threading
import time
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent.parent))  # tests/junit_report.py

REPO_ROOT = Path(__file__).resolve().parents[2]
DEFAULT_BUILD_DIR = REPO_ROOT / "build-playground"


# --------------------------------------------------------------------------- #
# Local static server (correct .wasm MIME; emscripten streaming instantiation
# needs application/wasm or it falls back to a slower arraybuffer path).
# --------------------------------------------------------------------------- #
class _Handler(http.server.SimpleHTTPRequestHandler):
    extensions_map = {
        **http.server.SimpleHTTPRequestHandler.extensions_map,
        ".wasm": "application/wasm",
        ".js": "text/javascript",
        ".data": "application/octet-stream",
    }

    def log_message(self, *args):  # silence per-request logging
        pass


class _Server:
    def __init__(self, directory: Path, port: int):
        handler = functools.partial(_Handler, directory=str(directory))
        # ThreadingHTTPServer so the WASM page can fetch .data/.wasm concurrently.
        self._httpd = socketserver.ThreadingTCPServer(("127.0.0.1", port), handler)
        self._httpd.daemon_threads = True
        self.port = self._httpd.server_address[1]
        self._thread = threading.Thread(target=self._httpd.serve_forever, daemon=True)

    def __enter__(self):
        self._thread.start()
        return self

    def __exit__(self, *exc):
        self._httpd.shutdown()
        self._httpd.server_close()


def _free_port() -> int:
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


# --------------------------------------------------------------------------- #
# Test cases. Each takes the Playwright `page` and returns (passed, detail).
# `rp` runs Python in the page and returns the combined output string.
# --------------------------------------------------------------------------- #
def ccall(page, name: str, ret, argtypes=(), args=()):
    """Call an EMSCRIPTEN_KEEPALIVE export. Works with either shell (#473)."""
    return page.evaluate(
        "([n, r, t, a]) => Module.ccall(n, r, t, a)", [name, ret, list(argtypes), list(args)])


def rp(page, code: str) -> str:
    # json-encode the code so arbitrary source (quotes, newlines) survives the
    # JS string boundary; evaluate arg-passing form, never string interpolation.
    return ccall(page, "run_python_string_with_output", "string", ["string"], [code])


def _expect(condition, detail):
    return (bool(condition), detail)


def t_basic_eval(page):
    out = rp(page, "1 + 1").strip()
    return _expect(out == "2", f"runPython('1 + 1') -> {out!r}")


def t_print_stdout(page):
    out = rp(page, "print('hello-wasm')")
    return _expect("hello-wasm" in out, f"stdout capture -> {out!r}")


def t_import_mcrfpy(page):
    out = rp(page, "import mcrfpy; print(mcrfpy.__name__)")
    return _expect("mcrfpy" in out, f"import mcrfpy -> {out!r}")


def t_ui_object(page):
    out = rp(page, "import mcrfpy; f = mcrfpy.Frame(pos=(0, 0), size=(10, 20)); print(f.w, f.h)")
    return _expect("10" in out and "20" in out, f"Frame(10x20).w/.h -> {out!r}")


def t_syntax_error_recovery(page):
    err = rp(page, "def bad(")
    ok = rp(page, "2 + 2").strip()
    return _expect("SyntaxError" in err and ok == "4",
                   f"syntax err -> {err!r}; recovery '2+2' -> {ok!r}")


def t_runtime_error_recovery(page):
    err = rp(page, "1 / 0")
    ok = rp(page, "3 + 3").strip()
    return _expect("ZeroDivisionError" in err and ok == "6",
                   f"runtime err -> {err!r}; recovery '3+3' -> {ok!r}")


def t_repl_semantics(page):
    # #730 (D2): the panel runs on the developer tools' executor: once, `_` set, SystemExit
    # reported (the page's interpreter carries on), nothing added to __main__.
    rp(page, "_wasm_n = 0")
    rp(page, "(_wasm_n := _wasm_n + 1, 1 / 0)")
    once = rp(page, "_wasm_n").strip()
    rp(page, "6 * 7")
    under = rp(page, "_").strip()
    ex = rp(page, "import sys; sys.exit(2)")
    alive = rp(page, "5 + 5").strip()
    before = rp(page, "sorted(globals())").strip()
    rp(page, "print('x'); 1 / 0")
    after = rp(page, "sorted(globals())").strip()
    return _expect(once == "1" and under == "42" and "SystemExit" in ex and alive == "10" and before == after,
                   f"once {once!r}, _ {under!r}, exit {ex!r}, after {alive!r}, globals added "
                   f"{sorted(set(eval(after)) - set(eval(before)))}")


def t_state_persistence(page):
    rp(page, "_wasm_persist = 42")
    out = rp(page, "_wasm_persist").strip()
    return _expect(out == "42", f"persisted global -> {out!r}")


def t_python_state_ok(page):
    # After forcing an error then clearing, the interpreter must report healthy.
    rp(page, "1 / 0")
    ccall(page, "clear_python_error", None)
    state = ccall(page, "get_python_state", "string")
    return _expect(state == "OK", f"getPythonState() -> {state!r}")


def t_globals_count(page):
    n = ccall(page, "get_python_globals_count", "number")
    return _expect(isinstance(n, (int, float)) and n > 0, f"globals count -> {n!r}")


def t_reset_environment(page):
    # reset_python_environment re-execs the build's /scripts/game.py; expect int 0.
    rc = ccall(page, "reset_python_environment", "number")
    # After reset the interpreter must still be usable.
    ok = rp(page, "7 + 7").strip()
    return _expect(rc == 0 and ok == "14", f"resetGame() -> {rc!r}; post-reset '7+7' -> {ok!r}")


def t_reset_environment_failure(page):
    # #715: a game.py that raises must make the reset return non-zero, not 0. Swap the
    # file on the virtual filesystem, reset, restore it, and reset again (must be 0).
    path = "/scripts/game.py"
    orig = page.evaluate("(p) => Module.FS.readFile(p, {encoding: 'utf8'})", path)
    try:
        page.evaluate("(p) => Module.FS.writeFile(p, 'raise RuntimeError(\"715 boom\")\\n')", path)
        bad = ccall(page, "reset_python_environment", "number")
        state = ccall(page, "get_python_state", "string")
    finally:
        page.evaluate("([p, s]) => Module.FS.writeFile(p, s)", [path, orig])
    good = ccall(page, "reset_python_environment", "number")
    alive = rp(page, "7 + 7").strip()
    return _expect(bad == 1 and state == "OK" and good == 0 and alive == "14",
                   f"raising game.py -> {bad!r} (want 1), state {state!r}; restored -> {good!r}; '7+7' -> {alive!r}")


def t_utf8_text(page):
    # #477: text is UTF-8 on every backend. The SDL2 glyph loops used to walk bytes,
    # so each non-ASCII character drew (and measured) as 2-4 garbage glyphs. The
    # default font is monospace, so a character between two 'e's is one cell wide.
    out = rp(page, (
        "import mcrfpy\n"
        "def w(t): return mcrfpy.Caption(text=t, pos=(0, 0), font_size=16).w\n"
        "c = mcrfpy.Caption(text='\u2554\u2550\u2557 caf\u00e9', pos=(0, 0))\n"
        "ref = w('eee')\n"
        "bad = [ch for ch in '\u00e9\u2554\u2591\u2588\u2192' if abs(w('e' + ch + 'e') - ref) > 0.5]\n"
        "print(c.text == '\u2554\u2550\u2557 caf\u00e9', ref > 0, bad)\n"
    )).strip()
    return _expect(out == "True True []", f"round-trip, width>0, wrong-width chars -> {out!r}")


def t_text_baseline(page):
    # #478: Caption.baseline places text the same way on every backend. A generated font
    # (tests/regression/_synthetic_font.py) has ascent 16 px at size 20, so pos.y=60 puts
    # the baseline at 76 for TOP, 60 for BASELINE, 80 for EM_TOP. #755 S7: every backend
    # lays text out with the engine's text (render/text/), whose bounds are the ink's, as
    # sf::Text's were: the 'X' box is 14 px tall, so its top is the baseline - 14. (Before
    # S7 the web drew with the shim's text, whose bounds were the line box: 60, 44, 64.)
    font_src = (REPO_ROOT / "tests" / "regression" / "_synthetic_font.py").read_text()
    out = rp(page, font_src + (
        "\nimport mcrfpy\n"
        "write('/tmp/f478.ttf', units_per_em=1000, ascender=800, descender=-200,"
        " box=(100, 0, 500, 700), advance=600)\n"
        "f = mcrfpy.Font('/tmp/f478.ttf')\n"
        "tops = [mcrfpy.Caption(text='X', pos=(10, 60), font=f, font_size=20,"
        " baseline=getattr(mcrfpy.TextBaseline, m)).bounds[0].y"
        " for m in ('TOP', 'BASELINE', 'EM_TOP')]\n"
        "ys = [mcrfpy.Caption(text='X', pos=(10, 60), font=f, font_size=20,"
        " baseline=getattr(mcrfpy.TextBaseline, m)).baseline_y"
        " for m in ('TOP', 'BASELINE', 'EM_TOP')]\n"
        "print(tops, ys, f.metrics(20), mcrfpy.default_text_baseline)\n"
    )).strip()
    # The desktop's values, the same before and after S7.
    want = "[62.0, 46.0, 66.0] [76.0, 60.0, 80.0] (16.0, 4.0, 20.0) TOP"
    return _expect(out == want, f"line tops, baseline_y, metrics, default -> {out!r}")


def canvas_image(page):
    """The WebGL canvas as the browser composited it, as a PIL RGBA image.

    Playwright's element screenshot reads the compositor output, so it needs no
    preserveDrawingBuffer and sees exactly what a player sees. Two animation frames
    first: the engine draws from requestAnimationFrame, so the scene a test just set
    has been drawn once the second callback runs. The shot must be 1:1 with the
    canvas backing store, or pixel coordinates would not be engine coordinates.
    The engine letterboxes its 1024x768 scene into the canvas, which follows the
    viewport, so a test wanting scene coordinates sizes the viewport to 1024x768
    first (see with_scene_viewport).
    """
    import io
    from PIL import Image
    # The playground shell lays the canvas out at a CSS size smaller than its backing
    # store; pin it to backing-store size at the page origin for the shot, then restore.
    old_css = page.evaluate("""() => {
        const c = Module.canvas, old = c.style.cssText;
        c.style.cssText = `position: fixed; left: 0; top: 0; z-index: 2147483647;
            width: ${c.width}px; height: ${c.height}px; margin: 0; padding: 0; border: 0`;
        return old;
    }""")
    try:
        page.evaluate("new Promise(r => requestAnimationFrame(() => requestAnimationFrame(r)))")
        png = page.locator("#canvas").screenshot()
    finally:
        page.evaluate("(css) => { Module.canvas.style.cssText = css; }", old_css)
    img = Image.open(io.BytesIO(png)).convert("RGBA")
    backing = tuple(page.evaluate("[Module.canvas.width, Module.canvas.height]"))
    if img.size != backing:
        raise RuntimeError(f"canvas shot is {img.size}, backing store is {backing}")
    return img


def with_scene_viewport(page, fn):
    """Run fn() with the viewport (and so the canvas) exactly the 1024x768 scene size,
    where one scene unit is one canvas pixel; restore the viewport afterwards and wait
    (bounded, raising on timeout) until the canvas is back at its prior size."""
    old = page.viewport_size
    old_canvas = page.evaluate("[Module.canvas.width, Module.canvas.height]")
    page.set_viewport_size({"width": 1024, "height": 768})
    try:
        page.wait_for_function(
            "() => Module.canvas.width === 1024 && Module.canvas.height === 768", timeout=10000)
        return fn()
    finally:
        page.set_viewport_size(old)
        page.wait_for_function(
            "([w, h]) => Module.canvas.width === w && Module.canvas.height === h",
            arg=old_canvas, timeout=10000)


# #542 scene, 1024x768 over a mid-grey Frame (100, 100, 100). Every arc is 10 px thick,
# so its band edges are at radius r - 5 and r + 5.
#   A  scene child, centre (300, 300), r 100, 0..180 (lower half; angles run clockwise
#      on screen, y down), opaque (200, 100, 50).
#   B  scene child, centre (700, 300), r 100, 270..360 (upper right), white at alpha 128.
#   C  child of a black Frame at (100, 450) 300x250, local centre (150, 100) = scene
#      (250, 550), r 60, 0..270, opaque (50, 200, 100): tests the parent's offset.
#   D  scene child, centre (700, 550), r 80, 0..90, rotation 90 about its own centre,
#      opaque (220, 40, 200): rotation turns a point at angle t to t + 90, so it
#      sweeps 90..180 (lower left). Its own centre is origin (0, 0): since #692 origin is
#      local (the anchor pos places), and an Arc's local (0, 0) is its centre. (This check set origin = centre,
#      the pre-#692 convention, which pivots about (1400, 1100) and puts D off-screen on
#      every backend: #756.)
ARC_SCENE_SRC = (
    "import mcrfpy\n"
    "sc = mcrfpy.Scene('arc542')\n"
    "sc.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768),"
    " fill_color=mcrfpy.Color(100, 100, 100)))\n"
    "sc.children.append(mcrfpy.Arc(center=(300, 300), radius=100, start_angle=0,"
    " end_angle=180, color=mcrfpy.Color(200, 100, 50), thickness=10))\n"
    "sc.children.append(mcrfpy.Arc(center=(700, 300), radius=100, start_angle=270,"
    " end_angle=360, color=mcrfpy.Color(255, 255, 255, 128), thickness=10))\n"
    "box = mcrfpy.Frame(pos=(100, 450), size=(300, 250), fill_color=mcrfpy.Color(0, 0, 0))\n"
    "box.children.append(mcrfpy.Arc(center=(150, 100), radius=60, start_angle=0,"
    " end_angle=270, color=mcrfpy.Color(50, 200, 100), thickness=10))\n"
    "sc.children.append(box)\n"
    "d = mcrfpy.Arc(center=(700, 550), radius=80, start_angle=0, end_angle=90,"
    " color=mcrfpy.Color(220, 40, 200), thickness=10)\n"
    "d.origin = (0, 0)\n"
    "d.rotation = 90\n"
    "sc.children.append(d)\n"
    "mcrfpy.current_scene = sc\n"
)


def t_arc_pixels(page):
    return with_scene_viewport(page, lambda: _arc_pixels(page))


def _arc_pixels(page, scene_src=ARC_SCENE_SRC):
    # #542: mcrfpy.Arc draws through RenderTarget::draw(const Vertex*, ...) (a triangle
    # strip), which was an empty stub on SDL2 until #539. See ARC_SCENE_SRC for the scene.
    out = rp(page, scene_src)
    if out.strip():
        return _expect(False, f"building the arc scene printed/raised: {out!r}")
    img = canvas_image(page)
    px = lambda x, y: img.getpixel((round(x), round(y)))

    def on_circle(cx, cy, r, deg):
        a = math.radians(deg)
        return cx + r * math.cos(a), cy + r * math.sin(a)

    bad = []

    def expect(label, xy, want):
        got = px(*xy)
        if got != want:
            bad.append(f"{label} at {tuple(round(v) for v in xy)}: {got} != {want}")

    GREY, BLACK = (100, 100, 100, 255), (0, 0, 0, 255)

    def check_arc(name, c, r, lo, hi, colour, bg):
        """colour on the band between angles lo..hi, bg just inside and just outside the
        band's edges (r -+ 5, sampled 2 px beyond, on diagonals as well as an axis so an
        offset in either axis moves a sample off the band), at the centre, and 5 degrees
        before lo and past hi (the band is a few px wide, so 5 degrees is 7 px at r 80)."""
        span = hi - lo
        for deg in (lo + 0.1 * span, lo + 0.3 * span, lo + 0.5 * span, lo + 0.7 * span,
                    lo + 0.9 * span):
            expect(f"{name} band {deg:g} deg", on_circle(*c, r, deg), colour)
            expect(f"{name} inside edge {deg:g} deg", on_circle(*c, r - 7, deg), bg)
            expect(f"{name} outside edge {deg:g} deg", on_circle(*c, r + 7, deg), bg)
        expect(f"{name} just inside start {lo + 3:g} deg", on_circle(*c, r, lo + 3), colour)
        expect(f"{name} just inside end {hi - 3:g} deg", on_circle(*c, r, hi - 3), colour)
        expect(f"{name} 5 deg before start {lo - 5:g}", on_circle(*c, r, lo - 5), bg)
        expect(f"{name} 5 deg past end {hi + 5:g}", on_circle(*c, r, hi + 5), bg)
        expect(f"{name} centre", c, bg)

    # A: scene child. Sweep is 0..180; the diagonals 45 and 135 are among the samples.
    check_arc("A", (300, 300), 100, 0, 180, (200, 100, 50, 255), GREY)
    # B: white at alpha 128 over grey 100, by the blend equation
    #   result = src * a + dst * (1 - a), a = 128 / 255   ->   177.8, i.e. 178.
    # Additive blending would give 228; ignoring alpha, 255; replacing the colour, 128.
    a = 128 / 255
    blended = round(255 * a + 100 * (1 - a))
    check_arc("B", (700, 300), 100, 270, 360, (blended, blended, blended, 255), GREY)
    # C: inside a Frame at (100, 450); local centre (150, 100) is scene (250, 550).
    check_arc("C", (250, 550), 60, 0, 270, (50, 200, 100, 255), BLACK)
    # D: rotated 90 about its own centre; 0..90 appears as 90..180.
    check_arc("D", (700, 550), 80, 90, 180, (220, 40, 200, 255), GREY)
    return _expect(not bad, "; ".join(bad) or "arc colour on every band, background elsewhere")


# #562 scene, 1024x768 over a blue Frame (0, 0, 255). Texture sprites (16x16): 0 white@128,
# 1 red@128. Every probe is the centre of a 32x16 grid (two cells), so cell 0's centre is
# (x + 8, y + 8). Translucent pixels used to be multiplied by alpha twice (a chunk or a
# cached Frame texture painted with alpha blending, then blitted with alpha blending).
LAYER_ALPHA_SCENE_SRC = (
    "import mcrfpy\n"
    "data = bytearray()\n"
    "for y in range(16):\n"
    "    for px in ((255, 255, 255, 128), (255, 0, 0, 128)):\n"
    "        data += bytes(px) * 16\n"
    "tex = mcrfpy.Texture.from_bytes(bytes(data), 32, 16, 16, 16, name='<a562>')\n"
    "tex2 = mcrfpy.Texture.from_bytes(bytes(data), 32, 16, 16, 16, name='<a562b>')\n"
    "sc = mcrfpy.Scene('alpha562')\n"
    "sc.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768),"
    " fill_color=mcrfpy.Color(0, 0, 255)))\n"
    "def grid(x, y, fill, parent=sc):\n"
    "    g = mcrfpy.Grid(grid_size=(2, 1), texture=tex, pos=(x, y), size=(32, 16))\n"
    "    g.cell_size = (16, 16)\n"
    "    g.center = (16, 8)\n"
    "    g.fill_color = fill\n"
    "    parent.children.append(g)\n"
    "    return g\n"
    "clear = mcrfpy.Color(0, 0, 0, 0)\n"
    "g = grid(100, 100, clear)\n"
    "g.layer('tilesprite').set((0, 0), 0)\n"
    "g.layer('tilesprite').set((1, 0), 1)\n"
    "g = grid(100, 200, clear)\n"
    "g.layer('tilesprite').set((0, 0), 0)\n"
    "top = mcrfpy.TileLayer(name='top', z_index=1, texture=tex2)\n"
    "g.add_layer(top)\n"
    "top.fill(-1)\n"
    "top.set((0, 0), 0)\n"
    "g = grid(100, 300, mcrfpy.Color(0, 0, 0, 128))\n"
    "g.layer('tilesprite').set((0, 0), 0)\n"
    "cf = mcrfpy.Frame(pos=(100, 400), size=(32, 16), fill_color=clear)\n"
    "cf.cache_subtree = True\n"
    "g = grid(0, 0, clear, cf)\n"
    "g.layer('tilesprite').set((0, 0), 0)\n"
    "sc.children.append(cf)\n"
    "cc = mcrfpy.Frame(pos=(100, 500), size=(32, 16),"
    " fill_color=mcrfpy.Color(255, 255, 255, 128))\n"
    "cc.cache_subtree = True\n"
    "sc.children.append(cc)\n"
    "mcrfpy.current_scene = sc\n"
)


def t_layer_alpha_pixels(page):
    return with_scene_viewport(page, lambda: _layer_alpha_pixels(page))


def _layer_alpha_pixels(page):
    out = rp(page, LAYER_ALPHA_SCENE_SRC)
    if out.strip():
        return _expect(False, f"building the #562 scene printed/raised: {out!r}")
    img = canvas_image(page)
    bad = []

    def expect(label, xy, want, tol=2):
        got = img.getpixel(xy)[:3]
        if any(abs(a - b) > tol for a, b in zip(got, want)):
            bad.append(f"{label} at {xy}: {got} != {want}")

    expect("TileLayer white@128", (108, 108), (128, 128, 255))
    expect("TileLayer red@128", (124, 108), (128, 0, 127))
    expect("two stacked TileLayers white@128", (108, 208), (192, 192, 255))
    expect("translucent grid fill + white@128 tile", (108, 308), (128, 128, 191))
    expect("transparent grid in cache_subtree frame", (108, 408), (128, 128, 255))
    expect("cache_subtree translucent frame", (108, 508), (128, 128, 255))
    return _expect(not bad, "; ".join(bad) or "layer, grid and cached-frame alpha applied once")


# #550 TerminalLayer on the web: the same C++ against the wasm libghostty-vt archive. A 6x2
# terminal at (100, 100), cells 1:1 with the atlas, over a blue Frame: an SGR truecolor
# background cell, a FULL BLOCK in a truecolor foreground, a default-background cell (which
# must show the blue underneath), a DSR reply through on_output and an encoded arrow key.
TERMINAL_SCENE_SRC = (
    "import mcrfpy\n"
    "f = mcrfpy.Font('assets/McRogueFaceMono-Regular.ttf')\n"
    "tex = mcrfpy.Texture.from_font(f, 16, codepoints=[(0x20, 0x7E), 0x2588])\n"
    "cw, ch = tex.sprite_width, tex.sprite_height\n"
    "sc = mcrfpy.Scene('term550')\n"
    "sc.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=mcrfpy.Color(0, 0, 255)))\n"
    "out = []\n"
    "t = mcrfpy.TerminalLayer(texture=tex, grid_size=(6, 2), on_output=out.append)\n"
    "g = mcrfpy.Grid(grid_size=(6, 2), texture=tex, pos=(100, 100), size=(6 * cw, 2 * ch), layers=[t])\n"
    "g.center = (3 * cw, ch)\n"
    "g.fill_color = mcrfpy.Color(0, 0, 0, 0)\n"
    "sc.children.append(g)\n"
    "t.show_cursor = False\n"
    "t.write('\\x1b[48;2;200;0;0m \\x1b[0m\\x1b[38;2;0;200;0m\\u2588\\x1b[0mhi\\x1b[6n'.encode())\n"
    "t.key(mcrfpy.Key.UP, mcrfpy.InputState.PRESSED, ())\n"
    "mcrfpy.current_scene = sc\n"
    "print(repr(t.screen_text().split(chr(10))[0]), out, cw, ch)\n"
)


def t_terminal_layer(page):
    return with_scene_viewport(page, lambda: _terminal_layer(page))


def _terminal_layer(page):
    out = rp(page, TERMINAL_SCENE_SRC).strip()
    want_prefix = "' \u2588hi' [b'\\x1b[1;5R', b'\\x1b[A'] "
    if not out.startswith(want_prefix):
        return _expect(False, f"state: {out!r} (want prefix {want_prefix!r})")
    cw, ch = (int(v) for v in out[len(want_prefix):].split())
    img = canvas_image(page)
    bad = []

    def expect(label, xy, want):
        got = img.getpixel(xy)[:3]
        if got != want:
            bad.append(f"{label} at {xy}: {got} != {want}")

    expect("SGR background cell", (100 + cw // 2, 100 + ch // 2), (200, 0, 0))
    expect("truecolor full block", (100 + cw + cw // 2, 100 + ch // 2), (0, 200, 0))
    expect("default background is transparent", (100 + 5 * cw + cw // 2, 100 + ch + ch // 2), (0, 0, 255))
    return _expect(not bad, "; ".join(bad) or f"screen, replies, key encoding and cell colours ({cw}x{ch} cells)")


# Viewport3D on WebGL (#585, #586, #612, #614): the ES2 shaders compile and link, every
# draw reaches the framebuffer, and the premultiplied compositing holds. A 1024x768
# viewport at 256x192 internal resolution (4x), flat light (ambient white, no directional
# term), over a white Frame, transparent background:
#   left   an opaque red cube (add_mesh, scale (1, 2, 1))
#   right  an Entity3D sphere tinted blue
#   top    a camera-facing billboard, solid green texture at opacity 0.5
# Every draw used to fail with GL_INVALID_OPERATION ("feedback loop formed between
# framebuffer and active texture": the viewport's own colour texture was still bound on
# unit 0 from the previous frame's blit), so nothing but the background showed.
VIEWPORT3D_SCENE_SRC = (
    "import mcrfpy\n"
    "sc = mcrfpy.Scene('vp3d_web')\n"
    "sc.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768),"
    " fill_color=mcrfpy.Color(255, 255, 255)))\n"
    "vp = mcrfpy.Viewport3D(pos=(0, 0), size=(1024, 768), render_resolution=(256, 192),"
    " fov=60.0, camera_pos=(0, 0, 8), camera_target=(0, 0, 0), bg_color=(0, 0, 0, 0),"
    " light_color=(0, 0, 0), ambient_color=(255, 255, 255), enable_fog=False,"
    " enable_vertex_snap=False, enable_dither=False)\n"
    "vp.add_mesh('m', mcrfpy.Model3D.cube(1.0), (-2.5, 0, 0), scale=(1, 2, 1),"
    " color=(255, 0, 0))\n"
    "e = mcrfpy.Entity3D(pos=(0, 0), color=(0, 0, 255))\n"
    "e.model = mcrfpy.Model3D.sphere(1.0)\n"
    "vp.entities.append(e)\n"
    "e.world_x, e.world_y, e.world_z = 2.5, 0.0, 0.0\n"
    "tex = mcrfpy.Texture.from_bytes(bytes([0, 255, 0, 255]) * 256, 16, 16, 16, 16,"
    " name='<vp3d_web>')\n"
    "vp.add_billboard(mcrfpy.Billboard(texture=tex, sprite_index=0, pos=(0, 2.2, 0),"
    " scale=1.0, facing='camera', opacity=0.5))\n"
    "sc.children.append(vp)\n"
    "mcrfpy.current_scene = sc\n"
)


def t_viewport3d_pixels(page):
    return with_scene_viewport(page, lambda: _viewport3d_pixels(page))


def _viewport3d_pixels(page):
    out = rp(page, VIEWPORT3D_SCENE_SRC)
    if out.strip():
        return _expect(False, f"building the 3D scene printed/raised: {out!r}")
    img = canvas_image(page)
    # Screen x of world x at depth 8, fov 60: 512 + x / (tan(30 deg) * 8 * 4/3) * 512
    unit = 512 / (math.tan(math.radians(30)) * 8 * 1024 / 768)
    bad = []

    def expect(label, xy, want, tol=3):
        got = img.getpixel((round(xy[0]), round(xy[1])))[:3]
        if any(abs(g - w) > tol for g, w in zip(got, want)):
            bad.append(f"{label} at {tuple(round(v) for v in xy)}: {got} != {want}")

    expect("transparent background shows the white Frame", (20, 20), (255, 255, 255))
    expect("cube (add_mesh), opaque red", (512 - 2.5 * unit, 384), (255, 0, 0))
    expect("cube is 2 units tall (scale y 2)", (512 - 2.5 * unit, 384 - 0.8 * unit), (255, 0, 0))
    expect("sphere (Entity3D), blue tint", (512 + 2.5 * unit, 384), (0, 0, 255))
    # green at 0.5 over a transparent background, composited once over white
    expect("billboard opacity 0.5 over white", (512, 384 - 2.2 * unit), (127, 255, 127), tol=4)
    expect("between the shapes: background", (512, 384), (255, 255, 255))
    return _expect(not bad, "; ".join(bad) or "mesh, entity and billboard drawn and composited on WebGL")


# #730 widgets on WebGL: a Button, a TextInput and a TextArea over a blue Frame, driven by
# real browser mouse and keyboard events. Each widget must draw (pixels other than the
# backdrop inside its box, and more than one colour: box plus glyphs), a click must press the
# Button, and a click then keys must edit each text widget (End / Ctrl+End, then typing).
WIDGETS_SCENE_SRC = (
    "import mcrfpy\n"
    "sc = mcrfpy.Scene('widgets_web')\n"
    "sc.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768),"
    " fill_color=mcrfpy.Color(0, 0, 255)))\n"
    "presses = []\n"
    "btn = mcrfpy.Button(pos=(100, 100), size=(120, 40), icon='\\u25b6',"
    " on_press=lambda: presses.append(1))\n"
    "ti = mcrfpy.TextInput(pos=(100, 200), size=(300, 30), text='hello')\n"
    "ta = mcrfpy.TextArea(pos=(100, 300), size=(400, 150), text='line one\\nline two')\n"
    "sc.children.extend([btn, ti, ta])\n"
    "mcrfpy.current_scene = sc\n"
)
WIDGET_BOXES = {"Button": (100, 100, 120, 40), "TextInput": (100, 200, 300, 30),
                "TextArea": (100, 300, 400, 150)}


def t_widgets(page):
    return with_scene_viewport(page, lambda: _widgets(page))


def _widgets(page):
    out = rp(page, WIDGETS_SCENE_SRC)
    if out.strip():
        return _expect(False, f"building the widget scene printed/raised: {out!r}")
    img = canvas_image(page)
    bad = []
    for name, (x, y, w, h) in WIDGET_BOXES.items():
        colours = {img.getpixel((px, py))[:3] for px in range(x + 2, x + w - 2, 2)
                   for py in range(y + 2, y + h - 2, 2)}
        if colours <= {(0, 0, 255)} or len(colours - {(0, 0, 255)}) < 2:
            bad.append(f"{name} at {(x, y, w, h)} drew {len(colours)} colour(s): {sorted(colours)[:4]}")
    if bad:
        return _expect(False, "; ".join(bad))
    # Mouse coordinates are page coordinates: pin the canvas, 1:1, at the page origin.
    old_css = page.evaluate("""() => {
        const c = Module.canvas, old = c.style.cssText;
        c.style.cssText = `position: fixed; left: 0; top: 0; z-index: 2147483647;
            width: ${c.width}px; height: ${c.height}px; margin: 0; padding: 0; border: 0`;
        return old;
    }""")
    try:
        page.mouse.click(160, 120)
        _wait_frames(page, 2)
        page.mouse.click(150, 215)
        _wait_frames(page, 2)
        page.keyboard.press("End")
        page.keyboard.type("xy")
        _wait_frames(page, 2)
        page.mouse.click(200, 320)
        _wait_frames(page, 2)
        page.keyboard.press("Control+End")
        page.keyboard.type("!")
        _wait_frames(page, 2)
    finally:
        page.evaluate("(css) => { Module.canvas.style.cssText = css; }", old_css)
    out = rp(page, "print(repr((len(presses), ti.text, ta.text, sc.focused is ta)))").strip()
    want = repr((1, "helloxy", "line one\nline two!", True))
    return _expect(out == want, f"presses, TextInput, TextArea, focus -> {out} (want {want})")


DEV_CONSOLE_SCENE_SRC = r"""
import mcrfpy
_dc = mcrfpy.Scene("devconsole730")
_dc.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=(0, 0, 255, 255)))
_dc_keys = []
_dc.on_key = lambda k, s: _dc_keys.append(k.name)
mcrfpy.current_scene = _dc
mcrfpy.set_dev_console(True)
"""


def t_dev_console(page):
    """#730: the native developer console on the web: Backquote opens it focused, a typed line
    runs in __main__, the keys never reach on_key, and the canvas shows it while
    window.screenshot() does not (the overlay is never in a screenshot)."""
    return with_scene_viewport(page, lambda: _dev_console(page))


def _dev_console(page):
    import base64
    import io
    from PIL import Image
    out = rp(page, DEV_CONSOLE_SCENE_SRC)
    if out.strip():
        return _expect(False, f"building the scene printed/raised: {out!r}")
    old_css = page.evaluate("""() => {
        const c = Module.canvas, old = c.style.cssText;
        c.style.cssText = `position: fixed; left: 0; top: 0; z-index: 2147483647;
            width: ${c.width}px; height: ${c.height}px; margin: 0; padding: 0; border: 0`;
        return old;
    }""")
    try:
        page.mouse.click(512, 700)          # the page (and SDL) take the keyboard
        _wait_frames(page, 2)
        page.keyboard.press("Backquote")
        _wait_frames(page, 2)
        page.keyboard.type("x730 = 6*7")
        page.keyboard.press("Enter")
        _wait_frames(page, 2)
    finally:
        page.evaluate("(css) => { Module.canvas.style.cssText = css; }", old_css)
    value = rp(page, "print(x730)").strip()
    keys = rp(page, "print(_dc_keys)").strip()
    canvas = canvas_image(page)
    shot = rp(page, "import base64\nprint(base64.b64encode(mcrfpy.window.screenshot()).decode())").strip()
    try:
        raw = base64.b64decode(shot.splitlines()[-1])   # window.screenshot(): raw RGBA, row-major
        shot_img = Image.frombytes("RGBA", canvas.size, raw)
    except Exception as e:
        return _expect(False, f"window.screenshot() could not be read back ({e}): {shot[:300]!r}")
    inside = [(x, y) for x in range(100, 900, 50) for y in range(60, 280, 40)]   # the console: top 40%
    canvas_blue = sum(canvas.getpixel(p)[:3] == (0, 0, 255) for p in inside)
    shot_blue = sum(shot_img.getpixel(p)[:3] == (0, 0, 255) for p in inside)
    below_blue = canvas.getpixel((512, 600))[:3] == (0, 0, 255)
    rp(page, "mcrfpy.set_dev_console(False); mcrfpy.set_dev_console(True)")   # closed again
    ok = (value == "42" and keys == "[]" and canvas_blue < len(inside) // 4
          and shot_blue == len(inside) and below_blue)
    return _expect(ok, f"x730 -> {value!r}; on_key saw {keys}; console rect blue on the canvas "
                       f"{canvas_blue}/{len(inside)}, in the screenshot {shot_blue}/{len(inside)}; "
                       f"below it blue: {below_blue}")


# #680: mcrfpy.clipboard is the browser's clipboard. The run's browser context grants
# clipboard-read and clipboard-write, so the page can read and fill the real clipboard with
# navigator.clipboard. Checked: (1) clipboard.set() text reaches navigator.clipboard; (2) a real
# Ctrl+A, Ctrl+C in a TextArea (the native widgets' copy, the path of the dev console's copy
# button: C++ mcrf::clipboard::set from an input event the engine runs in a later frame) does
# too; (3) text put on the clipboard outside the game is what clipboard.get() returns in the
# on_key of the Ctrl+V press that pastes it (the DOM paste lands before the frame delivers the
# key), and the TextArea pastes it; (4) a paste into another element of the page is the page's,
# never the game's; (5) a write the browser refuses is printed on stderr (the page's console),
# and set() has still stored the text.
CLIPBOARD_SCENE_SRC = (
    "import mcrfpy\n"
    "_cl = mcrfpy.Scene('clipboard680')\n"
    "_cl.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768),"
    " fill_color=mcrfpy.Color(0, 0, 255)))\n"
    "_cl_ta = mcrfpy.TextArea(pos=(100, 300), size=(400, 150), text='copy me 680 \\u2713')\n"
    "_cl.children.append(_cl_ta)\n"
    "_cl_v = []\n"
    "def _cl_key(k, a):\n"
    "    if k == mcrfpy.Key.V and a == mcrfpy.InputState.PRESSED:\n"
    "        _cl_v.append(mcrfpy.clipboard.get())\n"
    "_cl.on_key = _cl_key\n"
    "mcrfpy.current_scene = _cl\n"
)


def _browser_clipboard(page):
    return page.evaluate("() => navigator.clipboard.readText()")


def _wait_browser_clipboard(page, want, timeout_ms=5000):
    """writeText() settles after the frame that called it: poll, bounded. (Not
    wait_for_function: it takes the Promise an async predicate returns as a truthy value.)"""
    deadline = time.monotonic() + timeout_ms / 1000
    while True:
        if _browser_clipboard(page) == want:
            return True
        if time.monotonic() > deadline:
            return False
        page.wait_for_timeout(50)


def t_clipboard_browser(page):
    return with_scene_viewport(page, lambda: _clipboard_browser(page))


def _clipboard_browser(page):
    out = rp(page, CLIPBOARD_SCENE_SRC)
    if out.strip():
        return _expect(False, f"building the scene printed/raised: {out!r}")
    bad = []
    # (1) set() from Python.
    want = "set 680 \u2713 \u00e9"
    rp(page, f"mcrfpy.clipboard.set({want!r})")
    if not _wait_browser_clipboard(page, want):
        bad.append(f"clipboard.set({want!r}): the browser clipboard holds {_browser_clipboard(page)!r}")
    old_css = page.evaluate("""() => {
        const c = Module.canvas, old = c.style.cssText;
        c.style.cssText = `position: fixed; left: 0; top: 0; z-index: 2147483647;
            width: ${c.width}px; height: ${c.height}px; margin: 0; padding: 0; border: 0`;
        return old;
    }""")
    try:
        # (2) a widget's copy, from real keys.
        page.mouse.click(200, 320)
        _wait_frames(page, 2)
        page.keyboard.press("Control+A")
        page.keyboard.press("Control+C")
        _wait_frames(page, 2)
        want = "copy me 680 \u2713"
        if not _wait_browser_clipboard(page, want):
            bad.append(f"TextArea Ctrl+A, Ctrl+C: the browser clipboard holds {_browser_clipboard(page)!r}")
        # (3) a paste of text copied outside the game.
        outside = "from outside 680 \u00fc"
        page.evaluate("(t) => navigator.clipboard.writeText(t)", outside)
        page.keyboard.press("Control+End")
        page.keyboard.press("Control+V")
        _wait_frames(page, 2)
        seen = rp(page, "print(repr((_cl_v, mcrfpy.clipboard.get(), _cl_ta.text)))").strip()
        want3 = repr(([outside], outside, "copy me 680 \u2713" + outside))
        if seen != want3:
            bad.append(f"Ctrl+V of outside text: (on_key's get(), get(), TextArea) -> {seen} (want {want3})")
    finally:
        page.evaluate("(css) => { Module.canvas.style.cssText = css; }", old_css)
    # (4) a paste into another element is not the game's.
    page.evaluate("""() => { const t = document.createElement('textarea');
        t.id = 'clip680'; document.body.appendChild(t); t.focus(); }""")
    try:
        page.evaluate("(t) => navigator.clipboard.writeText(t)", "elsewhere 680")
        page.keyboard.press("Control+V")
        page.wait_for_timeout(100)
        _wait_frames(page, 2)
        value = page.evaluate("() => document.getElementById('clip680').value")
        got = rp(page, "print(repr(mcrfpy.clipboard.get()))").strip()
        if value != "elsewhere 680" or got != repr("from outside 680 \u00fc"):
            bad.append(f"paste into a page textarea: its value {value!r}, clipboard.get() {got}"
                       " (want 'elsewhere 680', the game's clipboard unchanged)")
    finally:
        page.evaluate("() => document.getElementById('clip680').remove()")
    # (5) a refused write is reported (stderr: the page's console), and set() still stores it.
    page.evaluate("""() => { navigator.clipboard.writeText = () =>
        Promise.reject(new DOMException('refused by the test', 'NotAllowedError')); }""")
    try:
        with page.expect_console_message(lambda m: "mcrfpy.clipboard" in m.text, timeout=5000) as msg:
            got = rp(page, "mcrfpy.clipboard.set('refused 680')\nprint(repr(mcrfpy.clipboard.get()))").strip()
        text = msg.value.text
        if got != repr("refused 680") or "refused by the test" not in text:
            bad.append(f"a refused write: get() {got}, reported {text!r}")
    except Exception as e:
        bad.append(f"a refused write was not reported on the console: {e}")
    finally:
        page.evaluate("() => { delete navigator.clipboard.writeText; }")
    return _expect(not bad, "; ".join(bad) or "set() and a widget copy reach the browser clipboard;"
                   " an outside paste reaches get() before its Ctrl+V; page pastes stay the page's;"
                   " a refused write is reported")


def t_screenshot_file(page):
    """#752: automation.screenshot(path) writes the PNG to the in-memory file system, the same
    image window.screenshot() returns; an unknown extension writes nothing and returns False,
    as on desktop (the shim's Image::saveToFile used to return False for every path)."""
    return with_scene_viewport(page, lambda: _screenshot_file(page))


def _screenshot_file(page):
    import base64
    import io
    from PIL import Image
    out = rp(page, (
        "import base64, os, mcrfpy\n"
        "from mcrfpy import automation\n"
        "_s752 = mcrfpy.Scene('s752')\n"
        "_s752.children.append(mcrfpy.Frame(pos=(10, 20), size=(200, 100), fill_color=(200, 30, 40)))\n"
        "_s752.activate()\n"
        "for p in ('/tmp/s752.png', '/tmp/s752.xyz'):\n"
        "    if os.path.exists(p): os.remove(p)\n"
        "ok = automation.screenshot('/tmp/s752.png')\n"
        "bad = automation.screenshot('/tmp/s752.xyz')\n"
        "print(ok, bad, os.path.exists('/tmp/s752.xyz'))\n"
        "print(base64.b64encode(open('/tmp/s752.png', 'rb').read()).decode())\n"
        "print(base64.b64encode(mcrfpy.window.screenshot()).decode())\n"))
    lines = [l for l in out.strip().splitlines() if l.strip()]
    try:
        flags = lines[-3]
        png = Image.open(io.BytesIO(base64.b64decode(lines[-2]))).convert("RGBA")
        raw = Image.frombytes("RGBA", png.size, base64.b64decode(lines[-1]))
    except Exception as e:
        return _expect(False, f"could not read the screenshot back ({e}): {out[:400]!r}")
    same = png.tobytes() == raw.tobytes()
    red = png.getpixel((100, 70))[:3] == (200, 30, 40)
    return _expect(flags == "True False False" and same and red,
                   f"screenshot(.png), screenshot(.xyz), .xyz exists -> {flags!r}; file is "
                   f"{png.size[0]}x{png.size[1]}, equals window.screenshot(): {same}; "
                   f"frame pixel red: {red}")


# #731: the engine shader dialect on the web. One source for desktop and web: the page compiles
# a shader that reads mcrf_texture / mcrf_uv / mcrf_color and writes mcrf_out, and draws it.
#   tint: a white Frame at (100, 100) 100x100 through tex * vec4(0, 1, 1, 1) * mcrf_color: cyan.
#   ramp: a Frame at (300, 100) 200x100 drawing (mcrf_uv.x, mcrf_uv.y, 0): y is 1 at the top
#         (Q6), so its top edge is green, its right edge red, its bottom-left corner black.
# An old-dialect construct is a ValueError naming it, before compiling. (A compile error is
# shader_pixels' check, since the web build compiles with -fexceptions, #769.)
SHADER_SCENE_SRC = (
    "import mcrfpy\n"
    "sc = mcrfpy.Scene('shader731')\n"
    "sc.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=mcrfpy.Color(0, 0, 0)))\n"
    "tint = mcrfpy.Frame(pos=(100, 100), size=(100, 100), fill_color=mcrfpy.Color(255, 255, 255))\n"
    "tint.shader = mcrfpy.Shader('void main() {\\n"
    "  mcrf_out = texture(mcrf_texture, mcrf_uv) * vec4(0.0, 1.0, 1.0, 1.0) * mcrf_color;\\n}\\n')\n"
    "ramp = mcrfpy.Frame(pos=(300, 100), size=(200, 100))\n"
    "ramp.shader = mcrfpy.Shader('void main() { mcrf_out = vec4(mcrf_uv.x, mcrf_uv.y, 0.0, 1.0); }')\n"
    "sc.children.extend([tint, ramp])\n"
    "mcrfpy.current_scene = sc\n"
)
SHADER_ERRORS_SRC = (
    "import mcrfpy\n"
    "for src in ['void main() { gl_FragColor = vec4(1.0); }',\n"
    "            'void main() {\\n  mcrf_out = texture2D(mcrf_texture, mcrf_uv);\\n}']:\n"
    "    try:\n"
    "        mcrfpy.Shader(src)\n"
    "        print('compiled')\n"
    "    except ValueError as e:\n"
    "        print(repr(str(e)))\n"
)


def t_shader_dialect(page):
    return with_scene_viewport(page, lambda: _shader_dialect(page))


def _shader_dialect(page):
    out = rp(page, SHADER_SCENE_SRC)
    if out.strip():
        return _expect(False, f"building the shader scene printed/raised: {out!r}")
    img = canvas_image(page)
    bad = []

    def px(xy):
        return img.getpixel(xy)[:3]

    if any(abs(a - b) > 2 for a, b in zip(px((150, 150)), (0, 255, 255))):
        bad.append(f"tint at (150, 150): {px((150, 150))} != (0, 255, 255)")
    top, right, bl = px((400, 101)), px((498, 150)), px((301, 198))
    if not (top[1] > 247 and top[2] < 8):
        bad.append(f"ramp top edge (400, 101) not green: {top}")
    if not right[0] > 247:
        bad.append(f"ramp right edge (498, 150) not red: {right}")
    if max(bl) > 8:
        bad.append(f"ramp bottom-left (301, 198) not black: {bl}")
    errs = rp(page, SHADER_ERRORS_SRC).strip().split("\n")
    if len(errs) != 2:
        bad.append(f"shader errors printed {errs!r}")
    else:
        if "'gl_FragColor' (line 1)" not in errs[0] or "mcrf_out" not in errs[0]:
            bad.append(f"gl_FragColor not refused by name: {errs[0]!r}")
        if "'texture2D' (line 2)" not in errs[1] or "texture(mcrf_texture, mcrf_uv)" not in errs[1]:
            bad.append(f"texture2D not refused by name: {errs[1]!r}")
    return _expect(not bad, "; ".join(bad) or "dialect shaders draw; old constructs refused by name")



# #731 B7 (plan section 10): the web's shader pixel test, beyond the dialect check above. Over
# black, at 1024x768:
#   uniform: a Frame at (100, 100) 100x100 whose shader writes a user uniform set from Python
#            (frame.uniforms), magenta (255, 0, 255).
#   texture: a Sprite at (300, 100), scale 4, of a 16x16 texture that is pure green, through a
#            shader that swizzles the texel (.gbra): green becomes red, so the texture was
#            sampled through the user's code, not drawn around it.
# A compile error is Shader()'s ValueError with the user's line (the device's ShaderError,
# caught in C++: #769, the web build compiles with exceptions), and the page carries on.
SHADER_PIXELS_SRC = (
    "import mcrfpy\n"
    "sc = mcrfpy.Scene('shaderpx731')\n"
    "sc.children.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=mcrfpy.Color(0, 0, 0)))\n"
    "u = mcrfpy.Frame(pos=(100, 100), size=(100, 100), fill_color=mcrfpy.Color(255, 255, 255))\n"
    "u.shader = mcrfpy.Shader('uniform vec4 u_tint;\\nvoid main() { mcrf_out = u_tint; }')\n"
    "u.uniforms['u_tint'] = (1.0, 0.0, 1.0, 1.0)\n"
    "tex = mcrfpy.Texture.from_bytes(bytes((0, 255, 0, 255)) * 256, 16, 16, 16, 16, name='<g731>')\n"
    "sp = mcrfpy.Sprite(pos=(300, 100), texture=tex, sprite_index=0, scale=4.0)\n"
    "sp.shader = mcrfpy.Shader('void main() { mcrf_out = texture(mcrf_texture, mcrf_uv).gbra; }')\n"
    "sc.children.extend([u, sp])\n"
    "mcrfpy.current_scene = sc\n"
)
SHADER_COMPILE_ERROR_SRC = (
    "import mcrfpy\n"
    "try:\n"
    "    mcrfpy.Shader('void main() {\\n    float a = 1.0;\\n    this is not glsl;\\n}\\n')\n"
    "    print('compiled')\n"
    "except ValueError as e:\n"
    "    print('ValueError', str(e).replace(chr(10), ' | '))\n"
)


def t_shader_pixels(page):
    return with_scene_viewport(page, lambda: _shader_pixels(page))


def _shader_pixels(page):
    out = rp(page, SHADER_PIXELS_SRC)
    if out.strip():
        return _expect(False, f"building the shader scene printed/raised: {out!r}")
    img = canvas_image(page)
    bad = []
    for label, xy, want in (("uniform", (150, 150), (255, 0, 255)),
                            ("texture", (332, 132), (255, 0, 0)),
                            ("background", (250, 150), (0, 0, 0))):
        got = img.getpixel(xy)[:3]
        if got != want:
            bad.append(f"{label} at {xy}: {got} != {want}")
    err = rp(page, SHADER_COMPILE_ERROR_SRC).strip()
    if not (err.startswith("ValueError Shader compilation failed:") and re.search(r"\b0:3\b", err)):
        bad.append(f"a compile error is not a ValueError naming line 3: {err[:300]!r}")
    alive = rp(page, "9 + 9").strip()
    if alive != "18":
        bad.append(f"the page after the compile error: '9 + 9' -> {alive!r}")
    return _expect(not bad, "; ".join(bad) or "uniform and texture shaders draw; a compile error is a ValueError (line 3)")


# T6 on the web (#549, plan section 10): a held key is one PRESSED, a REPEATED per auto-repeat,
# then one RELEASED, and each repeat types its text, as on the desktop
# (tests/integration/key_repeat_x11_test.py). Playwright's keyboard.down() on a key that is
# already down sends a keydown with repeat set, as a held key does in a browser.
KEY_REPEAT_SRC = (
    "import mcrfpy\n"
    "_kr = mcrfpy.Scene('keyrepeat731'); _kr.activate()\n"
    "_kr_log = []\n"
    "_kr.on_key = lambda k, a: _kr_log.append((k.name, a.name))\n"
    "_kr.on_text = lambda t: _kr_log.append(('text', t))\n"
)


def t_key_repeat(page):
    out = rp(page, KEY_REPEAT_SRC)
    if out.strip():
        return _expect(False, f"building the scene printed/raised: {out!r}")
    # The canvas takes the keyboard when it has the focus (a click gives it; the playground's
    # start overlay would take a click here, so it is focused directly).
    page.evaluate("Module.canvas.focus()")
    _wait_frames(page, 2)
    rp(page, "_kr_log.clear()")
    page.keyboard.down("KeyD")
    for _ in range(3):
        page.keyboard.down("KeyD")         # repeat=true
    page.keyboard.up("KeyD")
    _wait_frames(page, 2)
    log = rp(page, "print(_kr_log)").strip()
    want = str([("D", "PRESSED"), ("text", "d")] + [("D", "REPEATED"), ("text", "d")] * 3
               + [("D", "RELEASED")])
    return _expect(log == want, f"held D -> {log}; want {want}")


# T2 on the web (plan 7.1, section 10): framerate_limit is the main loop's timing
# (emscripten_set_main_loop_timing, GameEngine), not a sleep. 30 runs about 30 frames a second
# (setTimeout(33 ms) makes it a little less); 0 runs on requestAnimationFrame, the display's rate
# (60 in headless Chromium), so clearly faster than 30. vsync must not change either: SDL's
# Emscripten driver turns a swap interval into the main loop's timing, which the backend must
# not let it do.
def _fps(page, seconds=2.0):
    f0, t0 = _frame(page), time.monotonic()
    page.wait_for_timeout(int(seconds * 1000))
    return (_frame(page) - f0) / (time.monotonic() - t0)


def t_framerate_limit(page):
    old = rp(page, "import mcrfpy; print(mcrfpy.window.framerate_limit, mcrfpy.window.vsync)").strip()
    if len(old.split()) != 2:
        return _expect(False, f"reading framerate_limit and vsync printed {old!r}")
    try:
        rp(page, "mcrfpy.window.framerate_limit = 30")
        limited = _fps(page)
        rp(page, "mcrfpy.window.vsync = True")
        limited_vsync = _fps(page)
        rp(page, "mcrfpy.window.vsync = False\nmcrfpy.window.framerate_limit = 0")
        raf = _fps(page)
    finally:
        limit, vsync = old.split()
        rp(page, f"mcrfpy.window.framerate_limit = {limit}\nmcrfpy.window.vsync = {vsync}")
    ok = 20 <= limited <= 33 and 20 <= limited_vsync <= 33 and raf > 1.5 * limited
    return _expect(ok, f"framerate_limit 30: {limited:.1f} fps, with vsync {limited_vsync:.1f}; "
                       f"0 (requestAnimationFrame): {raf:.1f} fps")


# #731 Q8 on the web: SDL_mixer's built-in decoders (WAV, Ogg Vorbis, FLAC, MP3), where the
# shim's SDL2_mixer had only OGG. The FLAC and MP3 are the desktop suite's own files
# (tests/assets/audio, 0.25 s of 440 Hz mono at 22050 Hz, audio_formats_test.py), written into
# the page's file system; the OGG is the engine's asset; the WAV (0.25 s, 16-bit mono PCM at
# 22050 Hz) is written by the page's Python (the web stdlib has no wave module). Each must load
# as a SoundBuffer (decoded whole), a Sound and a Music with the file's rate, channels and
# length, and play and stop. (Python cannot read a buffer's samples, so "not silent" is not
# checked here: the desktop's soundbuffer_format_test covers decoding.)
AUDIO_FILES = (("flac", "tests/assets/audio/tone.flac"), ("mp3", "tests/assets/audio/tone.mp3"))
AUDIO_DECODE_SRC = (
    "import math, struct, mcrfpy\n"
    "pcm = b''.join(struct.pack('<h', int(12000 * math.sin(i * 0.1254))) for i in range(5512))\n"
    "fmt = struct.pack('<4sIHHIIHH', b'fmt ', 16, 1, 1, 22050, 44100, 2, 16)\n"
    "with open('/tmp/a731.wav', 'wb') as f:\n"
    "    f.write(b'RIFF' + struct.pack('<I', 4 + len(fmt) + 8 + len(pcm)) + b'WAVE' + fmt\n"
    "            + b'data' + struct.pack('<I', len(pcm)) + pcm)\n"
    "rows = []\n"
    "for fmt, path in (('wav', '/tmp/a731.wav'), ('ogg', '/assets/sfx/splat1.ogg'),\n"
    "                  ('flac', '/tmp/a731.flac'), ('mp3', '/tmp/a731.mp3')):\n"
    "    try:\n"
    "        b = mcrfpy.SoundBuffer(path)\n"
    "        s = mcrfpy.Sound(path); s.play(); s.stop()\n"
    "        m = mcrfpy.Music(path); m.play(); m.stop()\n"
    "        rows.append((fmt, b.sample_rate, b.channels, b.duration, b.sample_count, s.duration, m.duration))\n"
    "    except Exception as e:\n"
    "        rows.append((fmt, type(e).__name__, str(e)))\n"
    "print(rows)\n"
)


def t_audio_decode(page):
    import base64
    for fmt, rel in AUDIO_FILES:
        data = base64.b64encode((REPO_ROOT / rel).read_bytes()).decode()
        page.evaluate("([p, d]) => Module.FS.writeFile(p, Uint8Array.from(atob(d), c => c.charCodeAt(0)))",
                      [f"/tmp/a731.{fmt}", data])
    out = rp(page, AUDIO_DECODE_SRC).strip()
    try:
        import ast
        rows = ast.literal_eval(out.splitlines()[-1])
    except Exception:
        return _expect(False, f"the probe printed {out[:600]!r}")
    bad = []
    for row in rows:
        fmt = row[0]
        if len(row) != 7:
            bad.append(f"{fmt}: {row[1]}: {row[2]}")
            continue
        _, rate, ch, dur, count, sdur, mdur = row
        want_dur = {"wav": 0.25, "flac": 0.25, "mp3": 0.25}.get(fmt)
        # MP3 frames pad the stream: one frame (1152 samples at 22050 Hz) and a bit, as on desktop.
        if want_dur is not None and (rate != 22050 or ch != 1 or abs(dur - want_dur) > 0.08):
            bad.append(f"{fmt}: rate {rate}, channels {ch}, duration {dur} (want 22050, 1, ~{want_dur})")
        if dur <= 0.05 or abs(count - dur * rate * ch) > ch:
            bad.append(f"{fmt}: {count} samples for {dur} s at {rate} Hz x {ch}")
        if abs(sdur - dur) > 0.01 or abs(mdur - dur) > 0.08:
            bad.append(f"{fmt}: Sound {sdur} s, Music {mdur} s, SoundBuffer {dur} s")
    return _expect(not bad and len(rows) == 4, "; ".join(bad) or f"WAV, OGG, FLAC, MP3 decode and play: {rows}")


def t_zoomed_resize(page):
    """#731 B7 deleted src/emscripten_pre.js, which made window.innerWidth/innerHeight/outerWidth/
    outerHeight/pageXOffset/pageYOffset return integers and gave resize/scroll events a detail
    of 0, because Emscripten's resize handler wrote them to the heap through checkInt32
    (-sASSERTIONS=2) and a zoomed page made them fractional or undefined. Emscripten 5.0.0's
    handler (libhtml5.js registerUiEventCallback) writes a constant 0 for detail, ORs the scroll
    offsets with 0, and the rest are integers by definition (IDL long). A resize at a fractional
    device pixel ratio (browser zoom) must raise nothing and the page must run on."""
    errors = []
    page.on("pageerror", lambda e: errors.append(str(e)))
    old = page.viewport_size
    cdp = page.context.new_cdp_session(page)
    try:
        for w, h, dpr in ((1003, 701, 1.25), (877, 655, 1.5), (1024, 768, 0.9)):
            cdp.send("Emulation.setDeviceMetricsOverride",
                     {"width": w, "height": h, "deviceScaleFactor": dpr, "mobile": False})
            page.evaluate("window.dispatchEvent(new Event('resize')); window.dispatchEvent(new Event('scroll'))")
            _wait_frames(page, 2)
        alive = rp(page, "4 * 4").strip()
    finally:
        cdp.send("Emulation.clearDeviceMetricsOverride")
        cdp.detach()
        page.set_viewport_size(old)
        _wait_frames(page, 2)
    return _expect(not errors and alive == "16",
                   f"page errors {errors}; '4 * 4' after three zoomed resizes -> {alive!r}")

TESTS = [
    ("basic_eval", t_basic_eval),
    ("print_stdout", t_print_stdout),
    ("import_mcrfpy", t_import_mcrfpy),
    ("ui_object", t_ui_object),
    ("syntax_error_recovery", t_syntax_error_recovery),
    ("runtime_error_recovery", t_runtime_error_recovery),
    ("repl_semantics", t_repl_semantics),
    ("state_persistence", t_state_persistence),
    ("python_state_ok", t_python_state_ok),
    ("globals_count", t_globals_count),
    ("reset_environment", t_reset_environment),
    ("reset_environment_failure", t_reset_environment_failure),
    ("utf8_text", t_utf8_text),
    ("text_baseline", t_text_baseline),
    ("arc_pixels", t_arc_pixels),
    ("layer_alpha_pixels", t_layer_alpha_pixels),
    ("terminal_layer", t_terminal_layer),
    ("viewport3d_pixels", t_viewport3d_pixels),
    ("widgets", t_widgets),
    ("dev_console", t_dev_console),
    ("clipboard_browser", t_clipboard_browser),
    ("screenshot_file", t_screenshot_file),
    ("shader_dialect", t_shader_dialect),
    ("shader_pixels", t_shader_pixels),
    ("key_repeat", t_key_repeat),
    ("framerate_limit", t_framerate_limit),
    ("audio_decode", t_audio_decode),
    ("zoomed_resize", t_zoomed_resize),
]


# #704: the page runs the build's /scripts/game.py at load, as a player's browser does. It
# must run to its first frames with no error: a game.py that raised has failed the run
# (#581), so the main loop runs no frame and its traceback went to console.error (printErr).
# A Python error's lines: the traceback header, or an exception's last line (a SyntaxError
# has no "Traceback" line).
PY_ERROR_LINE = re.compile(r"^(Traceback \(most recent call last\):"
                           r"|([A-Za-z_][\w.]*\.)?[A-Za-z_]\w*(Error|Exception)(: |$))", re.M)
ANSI_ESCAPE = re.compile(r"\x1b\[[0-9;]*m")   # the web build colours its tracebacks
BOOT_FRAMES = 3          # frames the main loop must have completed
BOOT_TIMEOUT_MS = 15000


def t_default_game_boot(console_errors):
    def t(page):
        from playwright.sync_api import TimeoutError as PlaywrightTimeout
        try:
            page.wait_for_function(
                "(n) => Number(Module.ccall('run_python_string_with_output', 'string', ['string'],"
                " ['import mcrfpy; print(mcrfpy.get_metrics()[\"current_frame\"])']).trim()) >= n",
                arg=BOOT_FRAMES, timeout=BOOT_TIMEOUT_MS, polling=100)
            frames_ok = True
        except PlaywrightTimeout:
            frames_ok = False
        frames = rp(page, "import mcrfpy; print(mcrfpy.get_metrics()['current_frame'])").strip()
        # the live list (later tests add to it), without colour
        boot_console = [ANSI_ESCAPE.sub("", c) for c in console_errors]
        errors = [line for text in boot_console for line in text.splitlines()
                  if PY_ERROR_LINE.match(line)]
        if frames_ok and not errors:
            return True, f"/scripts/game.py booted; main loop at frame {frames}"
        why = []
        if not frames_ok:
            why.append(f"the main loop is at frame {frames} after {BOOT_TIMEOUT_MS} ms "
                       f"(expected >= {BOOT_FRAMES})")
        if errors:
            why.append(f"the page printed {errors[-1].strip()!r}")
        return False, ("the default game did not boot: " + "; ".join(why)
                       + "\n    console errors at boot:\n      "
                       + "\n      ".join(c[:300] for c in boot_console[-20:]))
    return t


# #720: the game build's default game is the cookbook launcher. In the browser: the menu is
# up, Enter (a real key event) runs the selected entry, Escape returns, and every entry of
# the menu starts from the files preloaded into the page, runs frames and is left again.
COOKBOOK_FRAMES = 3
COOKBOOK_PRELUDE = (
    "import os, sys, mcrfpy\n"
    "from cookbook import launcher as _cb\n"
    "_app = _cb.launcher\n")


def _frame(page):
    return int(rp(page, "import mcrfpy; print(mcrfpy.get_metrics()['current_frame'])").strip())


def _wait_frames(page, n):
    page.wait_for_function(
        "(n) => Number(Module.ccall('run_python_string_with_output', 'string', ['string'],"
        " ['import mcrfpy; print(mcrfpy.get_metrics()[\"current_frame\"])']).trim()) >= n",
        arg=_frame(page) + n, timeout=BOOT_TIMEOUT_MS, polling=20)


def t_cookbook_launcher(page):
    shipped = rp(page, "import os; print(os.path.isfile('/scripts/cookbook/manifest.txt'))").strip()
    if shipped != "True":
        # The playground, or a game's own web build: its scripts are not the engine's.
        return True, "this build's scripts have no cookbook launcher (not the engine's game build)"
    out = rp(page, COOKBOOK_PRELUDE + (
        "print(mcrfpy.current_scene is _app.menu, _app.running, len(_app.entries),\n"
        "      'Esc: quit' in _app.footer.text,\n"
        "      [e.name for e in _app.entries if not os.path.isfile(e.path)],\n"
        "      sorted(set(os.listdir('/scripts/cookbook/recipes'))\n"
        "             ^ set(e.name + '.py' for e in _app.entries if e.kind == 'recipe')))\n")).strip()
    parts = out.split(" ", 3)
    if parts[:2] != ["True", "None"] or not parts[2].isdigit() or parts[3] != "False [] []":
        return False, ("menu current, nothing running, entries, Esc-to-quit hint, missing files, "
                       f"recipes not in the manifest -> {out!r}")
    count = int(parts[2])

    # Real key events, as a player's: Enter runs the selected entry, Escape comes back.
    page.keyboard.press("Enter")
    _wait_frames(page, COOKBOOK_FRAMES)
    out = rp(page, COOKBOOK_PRELUDE +
             "print(_app.running is _app.selected, mcrfpy.current_scene is not _app.menu, _app.last_error)\n").strip()
    if out != "True True None":
        return False, f"after Enter: running the selection, its scene current, error -> {out!r}"
    page.keyboard.press("Escape")
    _wait_frames(page, 2)
    out = rp(page, COOKBOOK_PRELUDE +
             "print(_app.running, mcrfpy.current_scene is _app.menu, [t.name for t in mcrfpy.timers])\n").strip()
    if out != f"None True ['{'cookbook.watchdog'}']":
        return False, f"after Escape: running, menu current, timers -> {out!r}"

    # Every entry of the menu.
    for index in range(count):
        out = rp(page, COOKBOOK_PRELUDE +
                 f"_e = _app.entries[{index}]\nprint(_e.kind, _e.name, _app.launch(_e))\n").strip()
        if not out.endswith(" True"):
            err = rp(page, COOKBOOK_PRELUDE + "print(_app.last_error)\n")
            return False, f"entry {index} did not start: {out!r}\n{err[-1500:]}"
        # Its scene is current at once, or when its own scene transition ends.
        page.wait_for_function(
            "() => Module.ccall('run_python_string_with_output', 'string', ['string'],"
            " ['from cookbook import launcher as c; import mcrfpy;"
            " print(c.launcher.running is None or mcrfpy.current_scene is not c.launcher.menu)'])"
            ".trim() === 'True'", timeout=BOOT_TIMEOUT_MS, polling=20)
        _wait_frames(page, COOKBOOK_FRAMES)
        state = rp(page, COOKBOOK_PRELUDE + (
            f"print(_app.running is _app.entries[{index}], mcrfpy.current_scene is not _app.menu)\n"
            "_app.back()\n"
            "print(mcrfpy.current_scene is _app.menu)\n")).split()
        if state != ["True", "True", "True"]:
            err = rp(page, COOKBOOK_PRELUDE + "print(_app.last_error)\n")
            return False, (f"{out}: still running, scene up, menu back after back() -> {state}"
                           f"\n{err[-1500:]}")
        _wait_frames(page, 1)
    out = rp(page, COOKBOOK_PRELUDE + "print(_app.last_error, [s.name for s in mcrfpy.scenes])\n").strip()
    return _expect(out == "None ['cookbook_menu']",
                   f"all {count} entries launched; last error, scenes left -> {out!r}")


def t_version(expected):
    def t(page):
        # The release pipeline (#475) checks a package reports the version it is named for.
        out = rp(page, "import mcrfpy; print(mcrfpy.__version__)").strip()
        return _expect(out == expected, f"mcrfpy.__version__ -> {out!r}, expected {expected!r}")
    return t


def t_page_header(page):
    # The REPL page's header names the engine's version and its dot says Python is up. Both were
    # asked for before main() had started Python: the header read "vError: Python not initialized".
    # The shipped game's page (shell_game.html) has neither.
    if page.query_selector("#engineVersion") is None:
        return True, "no version header on this page (the game shell)"
    want = "v" + rp(page, "import mcrfpy; print(mcrfpy.__version__)").strip()
    got = page.text_content("#engineVersion")
    dot = page.get_attribute("#interpreterStatus", "title")
    return _expect(got == want and dot != "Python not initialized",
                   f"header -> {got!r}, expected {want!r}; status dot -> {dot!r}")


# #731 B6: a game that quits (mcrfpy.exit(): the main loop stops, then GameEngine::cleanup()
# destroys the window's render surface and closes the window) does so without an error. The
# SDL3 device used to move its GL context to a hidden SDL window of its own there; on the web
# every SDL window is the page's #canvas (SDL's Emscripten_CreateWindow) and the WebGL context
# cannot be made current on another window (Emscripten_GLES_MakeCurrent), so the page printed
# "internal error: destroying window 0's render surface". Runs last: the main loop is gone.
# The canvas is reported, not checked: SDL sizes a destroyed window's canvas to 0x0
# (Emscripten_DestroyWindow), which is the game's window closing, not this.
QUIT_TIMEOUT_MS = 5000


def t_quit(console_errors):
    def t(page):
        from playwright.sync_api import TimeoutError as PlaywrightTimeout
        before = len(console_errors)
        rp(page, "import mcrfpy; mcrfpy.exit()")
        # cleanup() has run once the engine is gone: current_scene then raises.
        try:
            page.wait_for_function(
                "() => Module.ccall('run_python_string_with_output', 'string', ['string'],"
                " ['import mcrfpy\\ntry:\\n    mcrfpy.current_scene\\nexcept RuntimeError as e:\\n"
                "    print(e)']).includes('No game engine initialized')",
                timeout=QUIT_TIMEOUT_MS, polling=50)
            cleaned_up = True
        except PlaywrightTimeout:
            cleaned_up = False
        errors = [ANSI_ESCAPE.sub("", c) for c in console_errors[before:]]
        internal = [e for e in errors if "internal error" in e]
        canvas = page.evaluate("() => { const c = document.querySelector('#canvas');"
                               " return c ? c.width + 'x' + c.height : 'none'; }")
        if cleaned_up and not internal:
            return True, f"mcrfpy.exit(): the engine cleaned up, no internal error (canvas {canvas})"
        why = []
        if not cleaned_up:
            why.append(f"the engine was still there {QUIT_TIMEOUT_MS} ms after mcrfpy.exit()")
        if internal:
            why.append(f"the page printed {internal[0].strip()!r}")
        return False, "quitting failed: " + "; ".join(why) + f" (canvas {canvas})"
    return t


# Readiness without Module.calledRun (current emsdk no longer exposes it, #512).
# Calling a native function before the runtime is initialised is not a safe probe: with
# ASSERTIONS it abort()s the module for good. So the page tells us instead: before any page
# script runs, a setter on window.Module wraps the shell's onRuntimeInitialized hook and
# raises window.__mcrfRuntimeReady once it has run (the same moment the runtime is callable).
RUNTIME_READY_INIT_SCRIPT = """
(() => {
  let mod;
  Object.defineProperty(window, 'Module', {
    configurable: true,
    get() { return mod; },
    set(v) {
      mod = v;
      const prev = v.onRuntimeInitialized;
      v.onRuntimeInitialized = function () {
        const r = prev ? prev.apply(this, arguments) : undefined;
        window.__mcrfRuntimeReady = true;
        return r;
      };
    },
  });
})();
"""


def wait_runtime_ready(page, timeout_ms):
    """Block until the runtime has booted AND Python reports OK. Call after page.add_init_script
    (RUNTIME_READY_INIT_SCRIPT) and before anything uses Module.ccall."""
    page.wait_for_function("() => window.__mcrfRuntimeReady === true", timeout=timeout_ms)
    page.wait_for_function(
        "() => Module.ccall('get_python_state', 'string', [], []) === 'OK'", timeout=timeout_ms)


# JUnit cases of this run (--junit): (classname, name, seconds, status, detail)
JUNIT_CASES = []


def run(url: str, headed: bool, timeout_ms: int, verbose: bool, expect_version=None) -> int:
    try:
        from playwright.sync_api import sync_playwright
    except ImportError:
        print("ERROR: playwright not installed. See tests/wasm/README.md for setup.",
              file=sys.stderr)
        return 2

    console_errors = []
    page_errors = []

    with sync_playwright() as p:
        browser = p.chromium.launch(headless=not headed)
        # #680: the clipboard check reads and fills the real clipboard.
        context = browser.new_context(permissions=["clipboard-read", "clipboard-write"])
        page = context.new_page()
        page.on("console", lambda m: console_errors.append(m.text)
                if m.type == "error" else None)
        page.on("pageerror", lambda e: page_errors.append(str(e)))
        page.add_init_script(RUNTIME_READY_INIT_SCRIPT)

        print(f"[wasm-test] loading {url}")
        page.goto(url, timeout=timeout_ms, wait_until="load")

        # Wait for the emscripten runtime to boot AND Python to initialize.
        # ccall is only safe once the runtime is initialised (see RUNTIME_READY_INIT_SCRIPT);
        # get_python_state() returns "OK" once Py_Initialize has completed.
        try:
            wait_runtime_ready(page, timeout_ms)
        except Exception as e:
            print(f"[wasm-test] FATAL: runtime never became ready: {e}", file=sys.stderr)
            JUNIT_CASES.append(("wasm", "runtime_ready", 0.0, "error", str(e)))
            if console_errors:
                print("  console errors:", file=sys.stderr)
                for c in console_errors:
                    print(f"    {c}", file=sys.stderr)
            if page_errors:
                print("  page errors:", file=sys.stderr)
                for c in page_errors:
                    print(f"    {c}", file=sys.stderr)
            browser.close()
            return 2

        print("[wasm-test] runtime ready; running tests\n")
        passed = failed = 0
        # First, before any test runs Python of its own: until it ends, what the page
        # prints is the default game's output and nothing else.
        tests = ([("default_game_boot", t_default_game_boot(console_errors)),
                  ("page_header", t_page_header),
                  ("cookbook_launcher", t_cookbook_launcher)] + TESTS
                 + ([("version", t_version(expect_version))] if expect_version else [])
                 + [("quit", t_quit(console_errors))])   # last: it ends the main loop
        for name, fn in tests:
            t0 = time.time()
            try:
                ok, detail = fn(page)
            except Exception as e:  # a thrown test is a failure, not a crash
                ok, detail = False, f"raised {type(e).__name__}: {e}"
            JUNIT_CASES.append(("wasm", name, time.time() - t0, "pass" if ok else "fail",
                                "" if ok else str(detail)))
            mark = "PASS" if ok else "FAIL"
            if ok:
                passed += 1
            else:
                failed += 1
            if not ok or verbose:
                print(f"  [{mark}] {name}: {detail}")
            else:
                print(f"  [{mark}] {name}")

        browser.close()

    # A page-level JS error (e.g. the IDBFS regression) is a failure even if
    # every Python test passed -- it means the shell itself is broken.
    if page_errors:
        print(f"\n[wasm-test] {len(page_errors)} uncaught page error(s):", file=sys.stderr)
        for c in page_errors:
            print(f"    {c}", file=sys.stderr)
        failed += 1
        JUNIT_CASES.append(("wasm", "page_errors", 0.0, "fail", "\n".join(page_errors)))

    # A failing run is diagnosed from the CI log alone: show what the page said to the console.
    if failed and console_errors:
        print(f"\n[wasm-test] {len(console_errors)} console error(s) during the run:", file=sys.stderr)
        for c in console_errors[:40]:
            print(f"    {c[:300]}", file=sys.stderr)

    print(f"\n[wasm-test] {passed} passed, {failed} failed")
    return 0 if failed == 0 else 1


def main() -> int:
    ap = argparse.ArgumentParser(description="Headless-browser WASM build tests (#239, #473)")
    ap.add_argument("--build-dir", type=Path, default=DEFAULT_BUILD_DIR,
                    help="web build dir to serve: build-playground, build-wasm-game, an "
                         f"unpacked release zip... (default: {DEFAULT_BUILD_DIR})")
    ap.add_argument("--url", default=None,
                    help="test an already-served URL instead of serving --build-dir")
    ap.add_argument("--port", type=int, default=0, help="serve port (default: ephemeral)")
    ap.add_argument("--headed", action="store_true", help="show the browser window")
    ap.add_argument("--timeout", type=int, default=60000, help="runtime-ready timeout in ms")
    ap.add_argument("-v", "--verbose", action="store_true", help="print detail for passing tests")
    ap.add_argument("--junit", metavar="PATH", default=None,
                    help="also write the results as JUnit XML to PATH")
    ap.add_argument("--expect-version", help="also require mcrfpy.__version__ to equal this")
    args = ap.parse_args()

    def finish(rc):
        if args.junit:
            from junit_report import write_junit
            write_junit(args.junit, f"wasm:{args.build_dir.name}", JUNIT_CASES)
        return rc

    if args.url:
        return finish(run(args.url, args.headed, args.timeout, args.verbose, args.expect_version))

    build_dir = args.build_dir
    # A packaged web build's entry point is index.html (#474); a build tree's is
    # mcrogueface.html.
    entry = next((build_dir / n for n in ("index.html", "mcrogueface.html")
                  if (build_dir / n).is_file()), None)
    if entry is None:
        print(f"ERROR: no index.html or mcrogueface.html in {build_dir}. Run "
              f"'make playground' / 'make wasm-game' first (or pass --build-dir / --url).",
              file=sys.stderr)
        return 2

    port = args.port or _free_port()
    with _Server(build_dir, port):
        url = f"http://127.0.0.1:{port}/{entry.name}"
        return finish(run(url, args.headed, args.timeout, args.verbose, args.expect_version))


if __name__ == "__main__":
    sys.exit(main())
