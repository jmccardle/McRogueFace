"""#755 (S5): render targets, passes and transient targets on the engine's RenderContext.

Driven through _mcrf_testhooks.render_targets_probe() (a build with -DMCRF_TEST_HOOKS=ON):
- target_orientation: a target's rows read back top-down whatever the device stores (SFML
  keeps render textures upside down), and a target drawn into another keeps its orientation;
- nested_view_restored: draws made after a nested pass on another target, and after a view
  pushed on the same target, land where they land with neither (the outer pass keeps its view);
- transients: RenderContext::transient() lends distinct targets within a frame, and pooled
  ones after it;
- scope_balanced: every pass the probe opened has closed.
"""
import sys

import _mcrf_testhooks
import mcrfpy  # noqa: F401  (the engine)

r = _mcrf_testhooks.render_targets_probe()
expected = ["target_orientation", "nested_view_restored", "transients", "scope_balanced"]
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
