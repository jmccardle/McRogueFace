"""#755 (S8): the deferred frame. RenderContext records draws and the device runs them when
the outermost pass closes; every case where the order or a resource's lifetime matters must
draw what immediate execution drew.

Driven through _mcrf_testhooks.render_deferred_probe() (a build with -DMCRF_TEST_HOOKS=ON):
- write_after_sample: a target drawn, sampled, drawn again and sampled again in one frame;
- view_order: draws before, inside and after a pushed view on one target;
- transients: two transients lent in one frame keep their own contents until the submit;
- uniforms_growth: a uniform span recorded before the snapshot arena grew;
- release_texture / release_shader: released on the device thread after a recorded draw names
  them: drawn, then destroyed after the submit;
- glyph_growth / glyph_dirty: a text drawn before another text of its size that grows its glyph
  page, or adds glyphs to it, in the same frame draws as it does alone;
- read_in_pass: a readback inside an open pass, which then resumes;
- native_flushed: runNative runs with everything recorded submitted;
- two_contexts (#731 B6): a texture released while only a second context (on a second
  offscreen surface) has recorded it survives the engine context's submit, is drawn by the
  second's and destroyed after it; the second surface's backbuffer has what it drew;
- scope_balanced: every pass the probe opened has closed.
"""
import sys

import _mcrf_testhooks
import mcrfpy  # noqa: F401  (the engine)

r = _mcrf_testhooks.render_deferred_probe()
expected = ["write_after_sample", "view_order", "transients", "uniforms_growth",
            "release_texture", "release_shader", "glyph_growth", "glyph_dirty",
            "read_in_pass", "native_flushed", "two_contexts", "scope_balanced"]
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
