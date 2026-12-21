# WASM browser tests (#239, #473)

Host-side smoke tests that boot a built WebAssembly build in a headless
Chromium (via Playwright) and exercise the JS interop surface exported from
`src/platform/EmscriptenStubs.cpp` (`run_python_string_with_output`,
`reset_python_environment`, `get_python_state`, `clear_python_error`,
`get_python_globals_count`), called through `Module.ccall`. That works with
either HTML shell, so the same suite covers the playground (`build-playground`)
and the shipped game build (`build-wasm-game`, which the release WASM zip
contains). `make test-wasm` runs both.

The first check, `default_game_boot` (#704), requires the build's own
`/scripts/game.py` to boot as the page loads it: the main loop reaches frame 3 and
the page prints no Python error (a game.py that raised runs no frame, #581). A
failing boot usually fails the later pixel tests too (no GL context); read it first.

This validates that the web build boots, that Python runs, that UI objects
construct, and that the interpreter reports **and recovers from** errors — the
substrate the #388 cross-backend screenshot-diff harness builds on.

This is a **host** tool (system Python + Playwright), separate from mcrfpy's
embedded interpreter. It does not touch the desktop test suite in `tests/`.

## One-time setup

The host Python is PEP-668 externally-managed, so use a dedicated venv
(`.venv-wasmtest/` is gitignored). Either run the Makefile target:

```bash
make test-wasm-setup
```

or do it by hand:

```bash
python3 -m venv .venv-wasmtest
.venv-wasmtest/bin/pip install playwright
.venv-wasmtest/bin/python -m playwright install chromium-headless-shell
```

## Running

```bash
source ~/emsdk/emsdk_env.sh
make playground        # build build-playground/ if needed
make wasm-game         # build build-wasm-game/ if needed
make test-wasm         # serves each build + runs the suite headless
```

Or directly:

```bash
.venv-wasmtest/bin/python tests/wasm/run_wasm_tests.py            # serves build-playground/
.venv-wasmtest/bin/python tests/wasm/run_wasm_tests.py --build-dir build-wasm-game
.venv-wasmtest/bin/python tests/wasm/run_wasm_tests.py --url URL  # test an already-served page
.venv-wasmtest/bin/python tests/wasm/run_wasm_tests.py --headed -v
.venv-wasmtest/bin/python tests/wasm/run_wasm_key_tests.py       # real key presses: on_key/on_text/modifiers/dev hotkeys (playground only; also run by make test-wasm)
```

Exit code `0` = all passed, `1` = a test failed, `2` = setup/harness error.

The checks `shader_pixels`, `key_repeat`, `framerate_limit`, `audio_decode` and
`zoomed_resize` have no allowance: a failure fails.

## Web-vs-desktop snippet diff (#388, #347): a triage tool

`snippet_diff.py` runs every `tests/snippets/` snippet in a web build (headless Chromium)
at the same simulated time and state as its desktop shot, and sorts the differences. It is
**not** a pixel gate: the desktop shots (`tools/generate_snippet_shots.py`, `shot_diff.py`)
stay byte-exact. The oracle is always named, a directory of desktop shots or a desktop build
to take them with; compare builds of the same commit.
A `match` (every channel within 1/255) is accepted as the same picture; anything else
(categories below) is a lead to investigate, not a verdict.

```bash
source ~/emsdk/emsdk_env.sh
make && make playground
.venv-wasmtest/bin/python tests/wasm/snippet_diff.py \
    --build-dir build-playground --desktop-build build     # whole corpus, ~15 min
.venv-wasmtest/bin/python tests/wasm/snippet_diff.py \
    --build-dir build-playground --oracle build/shots/core 14 124   # given shots (make shots)
make test-wasm-diff [SNIPPETS="1 6 8"] [WASM_DIFF_BUILD=...] [WASM_DIFF_DESKTOP=...]
```

**Deterministic capture.** The desktop shot steps the simulation clock (0.016 s per step) and
calls `automation.screenshot()`; a windowed engine has no simulation clock (`step()` is a
no-op) and runs timers and animations on `performance.now()`. So the harness, host-side
only, empties `/scripts/game.py` before `main()` (a desktop `--exec` run has no default
script), gives the page a virtual `performance.now()` and gates Emscripten's main loop
(`MainLoop.preMainLoop`): each frame it lets through moves the virtual time on by exactly
16 ms. Per snippet: two primer frames, `_seed.py`, the snippet, the step count
`_screenshot.py` would use (the same `OVERRIDES`), that many frames, then
`automation.screenshot()` read out of the in-memory file system: the same offscreen render as
the desktop shot, never a canvas readback. Animated and timer-driven snippets are compared
like static ones.

**Categories** (largest channel difference of any pixel): `identical` (0), `match` (1: John's
rule of 2026-12-21, blend rounding between GL implementations), `small` (2-8), `large`
(more, or a size mismatch), `web-failed` (the desktop has a shot, the web page raised, stopped
or wrote none), `skipped` (no desktop shot; each listed with its reason).

**Exit status:** `2` setup or harness error; `1` a `web-failed` snippet, or a `large` one that
`KNOWN_LARGE` (in the script, each entry with its demonstrated cause) does not explain; `0`
otherwise. `small` never fails, and a `KNOWN_LARGE` entry that is no longer large is reported
as stale. Outputs in `--out` (default `<build-dir>/snippet-diff/`): `web/`, `diff/` (the
difference x32), `report.txt`, `report.json`; the oracle in `oracle/` with `--desktop-build`.

## Notes

- The runner serves the build in-process with the correct `application/wasm`
  MIME type so emscripten's streaming instantiation is used.
- A page-level uncaught JS error (e.g. the IDBFS regression, or the `_colorize`
  traceback bug #392) fails the run even if every Python assertion passes —
  a broken shell is a failure.
- Playwright pins a specific Chromium build; `chromium-headless-shell` is the
  smaller headless-only download and is sufficient here.
- `snippet_diff.py` additionally needs `pillow` + `numpy` (installed by
  `make test-wasm-setup`).
