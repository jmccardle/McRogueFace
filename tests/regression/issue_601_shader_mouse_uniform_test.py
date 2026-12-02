"""#601 follow-up: a shader's `mouse` uniform is the engine pointer, in game coordinates.

PyShader::applyEngineUniforms polled sf::Mouse::getPosition(window): window pixels of the real
cursor. So an injected pointer (automation.moveTo) never reached shaders, a scaled or
letterboxed window (game_resolution != window size) gave the wrong position, and headless it
was always (0, 0). Now `mouse` is GameEngine::pointerPosition(): game coordinates, origin top
left, y down, the same value as mcrfpy.mouse.pos and what click handlers receive.

The shader paints mouse.x and mouse.y into red and green; the screenshot reads them back. Each
case runs in a child engine, headless and windowed (the suite runs under Xvfb), with and
without a smaller letterboxed game resolution. The timeout is only a hang detector.
"""
import ast
import os
import shutil
import subprocess
import sys
import tempfile

DETECTOR_TIMEOUT = 20 * float(os.environ.get("MCRF_TIMEOUT_MULTIPLIER", "1"))
failures = []


def check(cond, msg, detail=""):
    print(("ok: " if cond else "FAIL: ") + msg + ("" if cond else detail))
    if not cond:
        failures.append(msg)


CHILD = r'''
import mcrfpy, os, sys
from mcrfpy import automation
sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _png
RES = %r
win = mcrfpy.Window.get()
if RES:
    win.game_resolution = RES
    win.scaling_mode = "fit"
shader = mcrfpy.Shader("""
uniform sampler2D texture;
uniform vec2 mouse;
void main() { gl_FragColor = vec4(mouse.x / 255.0, mouse.y / 255.0, 0.0, 1.0); }
""", dynamic=True)
scene = mcrfpy.Scene("s601m"); mcrfpy.current_scene = scene
f = mcrfpy.Frame(pos=(0, 0), size=tuple(win.game_resolution), fill_color=(255, 255, 255))
f.shader = shader
scene.children.append(f)
out = {}
for p in ((100, 50), (37, 200)):
    automation.moveTo(p)
    automation.screenshot("m.png")
    w, h, ch, px = _png.read_png("m.png")
    i = ((h // 2) * w + w // 2) * ch   # the middle: inside the frame, whatever the letterbox
    out[p] = tuple(px[i:i + 2])
print("RESULT " + repr(out), flush=True)
sys.exit(0)
'''

HERE = os.path.dirname(os.path.abspath(__file__))


def run(label, windowed, res=None):
    tmp = tempfile.mkdtemp(prefix="mcrf601m_", dir=os.getcwd())
    try:
        path = os.path.join(tmp, "child.py")
        with open(path, "w") as fh:
            fh.write(CHILD % (res,))
        shutil.copy(os.path.join(HERE, "_png.py"), tmp)
        cmd = [sys.executable] + ([] if windowed else ["--headless"]) + ["--exec", path]
        try:
            r = subprocess.run(cmd, capture_output=True, text=True, timeout=DETECTOR_TIMEOUT,
                               stdin=subprocess.DEVNULL, cwd=tmp)
        except subprocess.TimeoutExpired:
            check(False, "%s: hung" % label)
            return
    finally:
        shutil.rmtree(tmp, ignore_errors=True)
    lines = [l for l in r.stdout.splitlines() if l.startswith("RESULT ")]
    detail = "\n--- stdout:\n" + r.stdout[-600:] + "\n--- stderr:\n" + r.stderr[-900:]
    if r.returncode != 0 or len(lines) != 1:
        check(False, "%s: child ran (rc=%d)" % (label, r.returncode), detail)
        return
    o = ast.literal_eval(lines[0][len("RESULT "):])
    for p, got in o.items():
        check(all(abs(a - b) <= 1 for a, b in zip(got, p)),
              "%s: mouse uniform after moveTo%r is %r (got %r)" % (label, p, p, got))


for windowed in (False, True):
    m = "windowed" if windowed else "headless"
    run("%s, window = game resolution" % m, windowed)
    run("%s, game_resolution 640x400 fit" % m, windowed, (640, 400))

if failures:
    print("FAIL: %d check(s) failed" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
