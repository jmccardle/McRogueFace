"""#755 (S1): the engine's RenderContext and its device draw what the backend's raw GL draws.

Driven through _mcrf_testhooks.render_context_probe() (a build with -DMCRF_TEST_HOOKS=ON),
which draws the same things offscreen through RenderContext (a target scope on a render
target) and through the backend's reference drawing (src/testhooks/BackendReference.h), and
compares the images byte for byte: a transformed triangle list, a textured quad under each of
the four blend states, and drawTexture() whole-pixel, fractional and rotated. It also checks the
device's texture upload / readback, a shader compile error, and that a context with no target
scope open refuses to draw.
"""
import sys

import _mcrf_testhooks
import mcrfpy  # noqa: F401  (the engine)

r = _mcrf_testhooks.render_context_probe()
expected = ["triangles", "blends", "texture_whole", "texture_fractional", "texture_rotated",
            "roundtrip", "read_region", "shader_error", "no_target_raises", "scope_balanced"]
errors = [k for k in expected if r.get(k) is not True]
for k in expected:
    print(("  ok: " if r.get(k) is True else "  FAIL: ") + k)
if set(r) != set(expected):
    errors.append(f"unexpected keys: {sorted(set(r) ^ set(expected))}")
if errors:
    print("FAIL:", errors)
    sys.exit(1)
print("PASS")
sys.exit(0)
