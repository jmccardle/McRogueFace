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

## S4a: tray icon (feat/tray)

- `tests/integration/null_backend_test.py`: the probe also expects `Tray()` to raise
  RuntimeError naming the null backend (the null build has no window system, so no tray).
  An addition; nothing it checked before changed.
- `tests/run_tests.py`: `SLOW_TESTS["integration/tray_test.py"] = 60`. The new test starts 8
  windowed child engines that load GTK (5-10 s alone), over the 10 s default.
- `tests/packaging/issue_525_linux_closure_packaged_test.py`: the "README.md documents every
  package the gate installs" check now covers `RECOMMENDED_PACKAGES` and the new
  `OPTIONAL_PACKAGES` too (the gate installs both; it checked only the first two lists).
- `tests/unit/api_surface_snapshot_test.py`: `Tray`, `TrayEntry` and `TrayMenu` are listed in
  `EXPERIMENTAL_TYPES` (new with this milestone; the freeze decision is a reviewer's), and
  `tests/snapshots/api_surface.golden.txt` is re-baselined: the three types and the
  `mcrfpy.trays` module attribute are added, nothing else changed.
- `tests/unit/window_style_headless_test.py` (S1's): `tray` left the "not built yet" list; it is
  now checked False headless with a reason saying so (the capability is built).
- `tests/integration/null_backend_test.py`: the probe also checks `capabilities.tray` is False
  naming the null backend. An addition.
- `tests/snapshots/api_surface.golden.txt`: re-baselined at the merge of milestone/desktop into
  feat/tray. S1 merged its API (`Capabilities`, `mcrfpy.capabilities`, the Window styles,
  `show()`/`hide()`, `work_area`, `mouse.desktop_pos`) without re-baselining, so the test failed
  on milestone/desktop; the diff is exactly those additions.

## S5a, refactor/per-window-engine

- `tests/snapshots/api_surface.golden.txt`: regenerated (`MCRF_UPDATE_API_SNAPSHOT=1`). The 24
  `mcrfpy.automation` signatures gained `*, window: Window | None = None` (the plan's S5a API
  change); nothing else in the surface moved. New API, no check loosened.
- `tests/snapshots/api_surface.golden.txt`, again in the merge of milestone/desktop (S1): S1's
  surface (`mcrfpy.capabilities` / `Capabilities`, the Window style properties, `mouse.desktop_pos`,
  `work_area`) was not in the golden on milestone/desktop, so `api_surface_snapshot_test.py`
  failed there; regenerated with both steps' API. New API only.
- `tests/snapshots/api_surface.golden.txt`, a third time in the merge of milestone/desktop (S4a,
  the tray): regenerated from the merged build (S1's, the tray's and the automation `window=`
  surface), not hand-merged. New API only.

## Preview demos, feat/preview-demos (0.7.0-preview.1)

- `tests/integration/cookbook_demos_test.py`: drivers for the two new Desktop demos
  (`demo_transparent_window`, `demo_tray_icon`), which the test requires of every demo in the
  manifest. Headless both say why (capabilities.why); their windowed behaviour is the new
  `cookbook_desktop_demos_x11_test.py`. Nothing existing changed.
- `tests/unit/api_manifest_test.py`: the version_key check now also orders pre-releases
  (`X.Y.Z-dev < X.Y.Z-preview.1 < X.Y.Z-rc.1 < X.Y.Z`) and rejects malformed suffixes; the two
  old comparisons are in the ordered list. Stricter, not looser.
- `tests/run_tests.py`: a 40 s budget for `cookbook_desktop_demos_x11_test.py` (3 s alone; two
  windowed launchers, picom and GTK), as for the other windowed #732 tests.

- `tests/unit/audio_and_keyboard_test.py` (release 0.7.0-preview.1): `test_version` required
  exactly three dot-separated parts, so a pre-release version (`0.7.0-preview.1`) failed it. It
  now accepts MAJOR.MINOR.PATCH with an optional pre-release suffix (`-dev`, `-preview.1`,
  `-rc.2`), the forms `tools/release.sh` accepts.

- `tests/run_tests.py` (release 0.7.0-preview.1): `SERIAL_TESTS` runs
  `unit/music_duration_position_test.py` and `unit/sound_pitch_live_test.py` in the serial phase
  (after the parallel one, as `packaging/`). They time audio playback against the wall clock on
  SDL's dummy driver, which falls behind on a busy machine: two of three `make release` runs failed
  them at load 7-9; each passes alone. Their checks are unchanged.
