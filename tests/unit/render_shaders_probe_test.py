"""#755 (S6): shader handles and per-draw uniform snapshots on the engine's device.

Driven through _mcrf_testhooks.render_shaders_probe() (a build with -DMCRF_TEST_HOOKS=ON):
- dialect: caps().shader_dialect names the fragment convention the device accepts
  ("glsl120-sfml" for desktop SFML; the web shim's is "glsl-es100-mcrf");
- snapshot_per_draw: two draws with one program and different uniform snapshots each get their
  own value (what S8's deferred submit must keep);
- later_value_wins: within one snapshot, the later value of a name is the one applied;
- compile_error: a bad fragment source is a ShaderError carrying the info log;
- release_offthread: a Shader released on another thread is still drawable until the device
  thread collects it, and destroyed then;
- scope_balanced: every pass the probe opened has closed.
"""
import sys

import _mcrf_testhooks
import mcrfpy  # noqa: F401  (the engine)

r = _mcrf_testhooks.render_shaders_probe()
errors = []
if r.get("dialect") != "glsl120-sfml":
    errors.append(f"dialect: {r.get('dialect')!r}")
expected = ["snapshot_per_draw", "later_value_wins", "compile_error", "release_offthread", "scope_balanced"]
for k in expected:
    print(("  ok: " if r.get(k) is True else "  FAIL: ") + k)
    if r.get(k) is not True:
        errors.append(k)
if set(r) != set(expected) | {"dialect"}:
    errors.append(f"unexpected keys: {sorted(set(r) ^ (set(expected) | {'dialect'}))}")
if errors:
    print("FAIL:", errors)
    sys.exit(1)
print("PASS")
sys.exit(0)
