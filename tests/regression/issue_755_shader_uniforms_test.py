"""Shaders are device handles; uniforms are snapshotted per draw (#755 S6).

A Shader is a device program (render::Shader); what a drawable's draw needs from it -- the
values set with Shader.set_uniform, the engine's (time, delta_time, resolution, mouse) and the
drawable's own `uniforms` -- is copied into that draw's snapshot and applied by the device at the
draw, in that order (a later value of a name wins). Checked here:
- one Shader on several drawables, each with its own uniform value, in one frame: each drawable
  is drawn with its own value;
- Shader.set_uniform is the default for every drawable using the shader; a drawable's own
  uniform overrides it, for that drawable only;
- a binding (CallableBinding) is evaluated per draw;
- Shader() is compiled on the device thread: from a thread holding mcrfpy.lock() it works, and
  a compile error is that thread's ValueError; a thread without the lock gets a RuntimeError
  naming mcrfpy.lock();
- a Shader released on another thread is destroyed by the device thread afterwards (a debug or
  ASan build aborts on a device call made off the device thread).
"""
import functools
import sys
import threading
import time

import mcrfpy

W, H = mcrfpy.Window.get().game_resolution
COLOR = """
uniform sampler2D texture;
uniform vec4 col;
void main() {
    vec4 t = texture2D(texture, gl_TexCoord[0].xy);
    gl_FragColor = vec4(col.rgb, 1.0) * t.a;
}
"""
failures = []


def check(cond, msg):
    print(("  ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def pixel(img, x, y):
    i = (y * W + x) * 4
    return tuple(img[i:i + 3])


def near(a, b, tol=2):
    return all(abs(p - q) <= tol for p, q in zip(a, b))


scene = mcrfpy.Scene("s6_uniforms")
scene.activate()
shader = mcrfpy.Shader(COLOR)
frames = []
for i, col in enumerate([(1.0, 0.0, 0.0, 1.0), (0.0, 1.0, 0.0, 1.0), (0.0, 0.0, 1.0, 1.0), None]):
    f = mcrfpy.Frame(pos=(10 + 60 * i, 10), size=(50, 50), fill_color=(255, 255, 255))
    f.shader = shader
    if col is not None:
        f.uniforms["col"] = col
    scene.children.append(f)
    frames.append(f)

shader.set_uniform("col", (1.0, 1.0, 0.0, 1.0))   # the default: yellow
img = mcrfpy.Window.get().screenshot()
check(near(pixel(img, 35, 35), (255, 0, 0)), f"frame 0 drawn with its own red: {pixel(img, 35, 35)}")
check(near(pixel(img, 95, 35), (0, 255, 0)), f"frame 1 drawn with its own green: {pixel(img, 95, 35)}")
check(near(pixel(img, 155, 35), (0, 0, 255)), f"frame 2 drawn with its own blue: {pixel(img, 155, 35)}")
check(near(pixel(img, 215, 35), (255, 255, 0)),
      f"frame 3 (no uniform of its own) drawn with the shader's set_uniform: {pixel(img, 215, 35)}")

# Removing a drawable's own value falls back to set_uniform.
del frames[2].uniforms["col"]
frames[1].uniforms["col"] = (0.0, 0.0, 1.0, 1.0)
img = mcrfpy.Window.get().screenshot()
check(near(pixel(img, 95, 35), (0, 0, 255)), f"frame 1 re-set to blue: {pixel(img, 95, 35)}")
check(near(pixel(img, 155, 35), (255, 255, 0)),
      f"frame 2, its own uniform removed, falls back to set_uniform: {pixel(img, 155, 35)}")

# A binding is evaluated per draw: one shader, two callables.
GREEN = """
uniform sampler2D texture;
uniform float g;
void main() {
    gl_FragColor = vec4(0.0, g, 0.0, 1.0) * texture2D(texture, gl_TexCoord[0].xy).a;
}
"""
gshader = mcrfpy.Shader(GREEN)
bound = []
for i, v in enumerate([1.0, 0.5]):
    f = mcrfpy.Frame(pos=(10 + 60 * i, 80), size=(50, 50), fill_color=(255, 255, 255))
    f.shader = gshader
    # functools.partial, not a lambda: a CallableBinding's callable is not reported to the GC,
    # so a lambda (whose globals hold `bound`) would make an uncollectable cycle.
    f.uniforms["g"] = mcrfpy.CallableBinding(functools.partial(float, v))
    scene.children.append(f)
    bound.append(f)
img = mcrfpy.Window.get().screenshot()
check(near(pixel(img, 35, 105), (0, 255, 0)), f"first binding's value: {pixel(img, 35, 105)}")
check(near(pixel(img, 95, 105), (0, 128, 0)), f"second binding's value: {pixel(img, 95, 105)}")

# Changing set_uniform changes every drawable without its own value.
shader.set_uniform("col", (0.0, 1.0, 1.0, 1.0))
img = mcrfpy.Window.get().screenshot()
check(near(pixel(img, 155, 35), (0, 255, 255)), f"frame 2 follows set_uniform: {pixel(img, 155, 35)}")
check(near(pixel(img, 215, 35), (0, 255, 255)), f"frame 3 follows set_uniform: {pixel(img, 215, 35)}")
check(near(pixel(img, 95, 35), (0, 0, 255)), f"frame 1 keeps its own value: {pixel(img, 95, 35)}")

# Shader() off the main thread.
result = {}


def holder():
    try:
        with mcrfpy.lock():
            result["shader"] = mcrfpy.Shader(COLOR)
            try:
                mcrfpy.Shader("void main() { this is not glsl }")
                result["bad"] = "no error"
            except ValueError as e:
                result["bad"] = str(e)
    except BaseException as e:   # reported on the main thread
        result["error"] = repr(e)


def stranger():
    try:
        mcrfpy.Shader(COLOR)
        result["stranger"] = "no error"
    except RuntimeError as e:
        result["stranger"] = str(e)


def run_holder(target):
    t = threading.Thread(target=target)
    t.start()
    deadline = time.monotonic() + 30
    while t.is_alive() and time.monotonic() < deadline:
        mcrfpy.step(0.016)
        time.sleep(0.001)
    t.join(5)
    return not t.is_alive()


check(run_holder(holder), "the lock holder finished")
check("error" not in result, f"the lock holder raised nothing: {result.get('error')}")
check(isinstance(result.get("shader"), mcrfpy.Shader) and result["shader"].is_valid,
      "Shader() under mcrfpy.lock() on another thread compiles")
check(result.get("bad", "").startswith("Shader compilation failed:"),
      f"a compile error there is that thread's ValueError: {result.get('bad')!r}")
s = threading.Thread(target=stranger)
s.start()
s.join(30)
check("mcrfpy.lock()" in result.get("stranger", ""), f"a thread without the lock: {result.get('stranger')!r}")

# The off-thread shader draws like any other.
frames[3].shader = result["shader"]
result["shader"].set_uniform("col", (1.0, 0.0, 1.0, 1.0))
img = mcrfpy.Window.get().screenshot()
check(near(pixel(img, 215, 35), (255, 0, 255)), f"the lock holder's shader draws: {pixel(img, 215, 35)}")

# Released on another thread: queued, destroyed by the device thread.
frames[3].shader = None
moved = [result.pop("shader")]


def drop():
    moved.clear()   # the last reference goes on this thread


t = threading.Thread(target=drop)
t.start()
t.join(10)
for _ in range(3):
    mcrfpy.step(0.016)
img = mcrfpy.Window.get().screenshot()
check(near(pixel(img, 95, 35), (0, 0, 255)), "drawing goes on after a shader is released off-thread")

if failures:
    print("FAIL:", failures)
    sys.exit(1)
print("PASS")
sys.exit(0)
