"""#755 (S1): the engine's RenderContext and its SFML device draw what SFML draws.

Driven through _mcrf_testhooks.render_context_probe() (a build with -DMCRF_TEST_HOOKS=ON),
which draws the same things offscreen through RenderContext (immediate mode, a target scope
on an SFML render texture) and through SFML directly, and compares the images byte for byte:
a transformed triangle list, a textured quad under each of the four blend states, and
drawTexture() against an sf::Sprite (whole-pixel, fractional and rotated). It also checks the
device's texture upload / readback, a shader compile error, and that a context with no target
scope open refuses to draw. Later steps (S3, S4) move drawables onto these calls and rely on
them matching SFML pixel for pixel.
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
