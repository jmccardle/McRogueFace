# Test ledger, Milestone C (#732)

Edits to existing tests, each with its reason.

## S1, feat/window-styles

- `tests/integration/_x11_input.py` (CHILD_PRELUDE): `mcrfpy.window.show()` added after the
  hotkeys are switched off. Windows are now created hidden and shown at their first present
  (plan-732 Q3), and these children do their X work (xdotool, xprop) in the startup script,
  before the first frame; `find_window()` searches for a visible window. `show()` maps the window
  at once, which is what the prelude relied on before.
- `tests/regression/issue_557_callback_sys_exit_test.py` (the KEYS child): `mcrfpy.window.show()`
  at the top. The child holds its first frame inside a timer callback, which runs before that
  frame's present, and the test then looks for a visible window to type into. With windows shown
  at their first present (Q3) it found none and SKIPped (the SKIP was the only symptom: the check
  lost its teeth silently). `show()` maps the window before the hold, as it was mapped before.
- `tests/integration/null_backend_test.py`: extended, not changed: the probe also checks
  `mcrfpy.capabilities` on the null build (backend "null", no rasterizer, shaders, render
  targets or audio device, each with its reason; window rows headless; a style is stored), and
  `--capabilities` runs with no window system. New API, new checks; nothing old was loosened.
- `tests/unit/test_stubs.py`: `Window` and `Capabilities` added to `STRICT_CLASSES` (the plan's
  S1 docs list). The two Window properties it then found untyped (`resolution`,
  `game_resolution`) got their type in their docstrings.
- `tests/run_tests.py`: `SLOW_TESTS` budgets for the three new windowed tests (about 1 s alone
  each; they start several engines or a window manager).
- `tests/packaging/issue_525_linux_closure_packaged_test.py`: `libX11.so.6` removed from
  `HOST_PROVIDED`. The engine no longer links it (the display probe asks SDL, `Sdl3X11.cpp` uses
  `SDL_LoadObject`), so a DT_NEEDED on it anywhere in the package is now a failure: the gate is
  stricter, not looser.

## S5a, refactor/per-window-engine

- `tests/snapshots/api_surface.golden.txt`: regenerated (`MCRF_UPDATE_API_SNAPSHOT=1`). The 24
  `mcrfpy.automation` signatures gained `*, window: Window | None = None` (the plan's S5a API
  change); nothing else in the surface moved. New API, no check loosened.
- `tests/snapshots/api_surface.golden.txt`, again in the merge of milestone/desktop (S1): S1's
  surface (`mcrfpy.capabilities` / `Capabilities`, the Window style properties, `mouse.desktop_pos`,
  `work_area`) was not in the golden on milestone/desktop, so `api_surface_snapshot_test.py`
  failed there; regenerated with both steps' API. New API only.
