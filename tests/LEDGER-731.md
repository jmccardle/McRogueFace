# #731 ledger: what changed under the SDL3 milestone, and why

Tracked on `milestone/sdl3`; the docs step (B11) folds it into the merge commit and the wiki,
then deletes it. Procedure: plan section 4.4 (akb #1330). A row is entered only with a cause
that was demonstrated, never assumed. `shot_diff.py` is never given a tolerance.

Each branch appends rows under its own heading in each table, so parallel branches merge
without conflicts.

## 1. Shots that differ

Cause classes: C1 interpolation last-bit, C2 edge pixel, C3 3D shader port, C4 defect fixed
in the new backend, C5 intended change.

| Shot | Pixels differing | Max channel delta | Class | Evidence | Branch / reviewer |
|---|---|---|---|---|---|

### feat/sdl3-gl-device

No row: no shot differs. First measurement of the GL device (`build-sdl3`, llvmpipe, 9b1276c1)
against the SFML baseline 2dc2bad1: all 345 captured 2D shots byte-identical (no C1/C2
difference); the 12 3D shots did not draw yet (3D waited for B2). After B2 and 3D on the
device's context (80eea6c3): 357 of 357 captured shots byte-identical to the baseline, the 12
3D shots included. `071_mouse_state` is not captured on sdl3 yet: it aborts in
`platform::isButtonPressed`, B3's. The `MCRF_GL=es` run is byte-identical to the core run on
all 357 (Q13), once the 3D shaders declare `precision highp sampler2D` (80eea6c3: without it
`528_3d_billboards` differed between ES and core in 112 px, max delta 8).

### feat/sdl3-join

First full suite on `build-sdl3` (`run_tests.py -j 4`, `SDL_AUDIO_DRIVER=dummy`, at 4b0559dc):
1111/1114 passed, 21 skipped; SFML on the same tree 1113/1114, 21 skipped. Shared failure:
`api_surface_snapshot_test` (fixed, section 2). SDL3-only: `packaging/issue_499_project_deps_test`
(2 checks) and `integration/mcrf_project_test` (1 check): a game packaged from `build-sdl3` by
`mcrf_project dist` lacks `libSDL3_mixer.so.0` (`runtime.py` still lists the SFML libraries by
name). That is B8's closure rule (plan section 3), not fixed here. The 13 tests that skip without
the test hooks pass on `build-sdl3-hooks`. Shots at 77899226: `make sdl3-shots` 358/358 core = ES,
and core = the SFML baseline 2dc2bad1 on all 358 (`071_mouse_state` is captured now); SFML 358/358.

### feat/sdl3-packaging

No row: B8 touches no rendering code; no shots were taken.
### feat/sdl3-web

No row: B7 changes no desktop code (every change is under `__EMSCRIPTEN__` or in the web build's
CMake), so the desktop shots were not re-taken. `tests/wasm/snippet_diff.py` (not a gate), web
canvas against the SFML desktop baseline 2dc2bad1: build-playground-sdl3 291 pass, 2 diverge, 75
skipped (74 animated or without an oracle, and `531_3d_moving_parts`, whose own wall-clock
assertion raised on web). The two divergences, `271/272_part_02_tiles_collision` (8.83% of
pixels, mean 19.2), are the same numbers on the shim's build-playground: not the backend's.

### feat/sdl3-web-package

No row: no rendering code changed; no shots were taken.

### chore/sdl3-default

**Evidence run (plan 11.1, last bullet), on 9fa4968a, before the flip.** `DISPLAY` unset; suites
`-j 4`; a test that failed in a suite was re-run alone with no load (directly, or through
`run_tests.run_test` with the suite's environment), and both results are given.

- Suite on build-sdl3: `make sdl3-test TEST_JOBS=4` -> 1116/1120 passed, 19 skipped. The 4
  failures pass alone: `engine_config_test` 7.5 s, `issue_505_interpreter_flags_test` 6.2 s,
  `issue_557_callback_sys_exit_test` 6.5 s (10 s timeouts under load), `sound_pitch_live_test`
  3.8 s (pitch 0.5 measured 1.60 s, ratio 1.56, under load: a wall-clock audio timing check).
- Shots: `make sdl3-shots SHOT_BASE=<shots-baseline-2dc2bad1>` -> 358 captured, core = ES
  358/358, core = the SFML baseline 358/358.
- Hooks suite: `make sdl3-hooks-test TEST_JOBS=4` -> 1113/1121, 5 skipped. Pass alone:
  `music_duration_position_test`, `sound_pitch_live_test` (timing under load),
  `issue_505_interpreter_flags_test`, `issue_505_virtual_env_ignored_test`,
  `issue_557_callback_sys_exit_test`, `issue_730_console_callback_exception_test` (timeouts).
  Fail by construction on any hooks build: `integration/issue_517_console_scripts_test` and
  `integration/mcrf_project_test` package the running engine, which `package-engine` refuses for a
  hooks build (`hooks-test` excludes only `packaging/`); not backend-related.
- ASan: `make sdl3-asan-test TEST_JOBS=4` (new target, the `asan-test` environment on
  build-sdl3-asan) -> 1104/1115, 11 skipped. 10 fail alone too, and the same 10 fail alone on an
  SFML ASan build of the same tree (`make asan`, build-asan): none is SDL3's. They are
  `cpython_openssl_floor_test` (__lib_debug's `_ssl` built against OpenSSL 3.0.20 headers),
  `model3d_from_mesh_buffer_test` (UBSan: "null pointer passed as argument 1, which is declared to never be null", `Model3D.cpp:2133`),
  the libX11 leak in every windowed child (`key_repeat_x11`, `platform_clipboard_x11`,
  `text_control_chars`, `window_recreate`: 70966 bytes in 29 allocations on SFML, the known
  `window_recreate` X11 leak), `issue_677_headless_script_return_test` (576 bytes from a daemon
  thread), `issue_724_api_server_access/actions_test` (LSan: objects held by the API server's
  thread, ~3 MB), `issue_730_console_callback_exception_test` (its own output contains a
  traceback, which the runner scores as a failure). `music_duration_position_test` passes alone.
- SFML, one last time: `make` (build/, sfml) then `run_tests.py -j 4` -> 1118/1118, 21 skipped.
- Web: `make test-wasm-sdl3` -> build-playground-sdl3 30/30, build-wasm-game-sdl3 30/30
  (`arc_pixels` passes on both: #756), key tests 13/13.
- Packaging: `make package-linux-sdl3 package-windows-sdl3 package-web-sdl3`, then
  `tools/smoke_package.py` on the three. Linux: PASS on the host, debian:13-slim and
  ubuntu:24.04 (podman). Web: PASS. **Windows (Wine): FAIL**, every run (3 of 3): the default
  game boots and writes its screenshot (exit 0), then prints `mcrogueface: internal error:
  destroying window 0's render surface: could not make the GL context current on its hidden
  window: wglMakeCurrent():`. Cause, demonstrated: `Sdl3Platform::create` makes the game window
  without `applyGLAttributes()` (`Sdl3Context.h` says the platform calls it before every
  `SDL_CreateWindow` with `SDL_WINDOW_OPENGL`; nothing does), so the window has SDL's default
  pixel format; the context is made on it (B6), and at shutdown `GLContext::rehome()` makes the
  hidden carrier with the device's attributes, a different pixel format, on which WGL refuses
  the context. GLX does not care, so Linux never showed it. With one line,
  `sdl3::applyGLAttributes(false)` before that `SDL_CreateWindow`, the error is gone (2 of 2) and
  the screenshot is byte-identical. Fixed in 62678a0d (row in section 4): every OpenGL window
  gets one pixel format; Wine smoke 3 of 3 PASS after it, shots unchanged 358/358.
- TSan (SDL3, 62678a0d, `make sdl3-tsan-test TEST_JOBS=4`): 1106/1120, 6 skipped. 7 pass alone
  (button, scrollview, textarea_syntax, textinput, demo_scripts_smoke, widgets_guide_recipes:
  200-260 s of a 300 s budget alone, so load timeouts; issue_505_python_mode). The other 7 fail
  alone the same way on the SFML TSan build (build-tsan, sfml): cpython_openssl_floor (host
  OpenSSL headers in __lib_tsan), textarea_log (timeout alone), issue_529 (timeout alone),
  issue_716 (runs build-asan under the TSan environment), issue_724 access and actions (thread
  leak in CPython's do_start_joinable_thread), issue_730_console_callback_exception. No data
  race or report in SDL3 code.
- After the flip (40b963eb; build-*-sdl3 deleted, plain targets rebuilt): `build/` is SDL3
  (links libSDL3/libSDL3_mixer). Suite `run_tests.py -j 4` (packaging included) -> 1120/1123,
  16 skipped; the 3 failures (sound_pitch_live, issue_505_interpreter_flags, issue_557) pass
  alone, as before the flip. `make test-wasm`: build-playground 30/30, build-wasm-game 30/30,
  keys 13/13. `make package-linux package-windows package-web` + `tools/smoke_package.py`:
  PASS (3 packages; Linux host, debian:13-slim, ubuntu:24.04; Windows under Wine; web).
  `make sdl3-shots` on build/: core = ES = SFML baseline 2dc2bad1, 358/358. SDL3 baseline:
  `.claude/scratch/shots-baseline-sdl3-5c9da1c0` (358; equals 2dc2bad1 but for 110, below).
  `api/manifest.json`: no API change with the flip (the generator says "No API changes").

| Shot | Pixels differing | Max channel delta | Class | Evidence | Branch / reviewer |
|---|---|---|---|---|---|
| `110_version_info` | 265 (bbox x 452-480, y 545-556: the one word) | 215 | C5 intended change | The snippet's caption says "Built with SDL3, libtcod, and Python" (was "SFML"). Before that edit, the flipped default build (40b963eb) gave core = ES = SFML baseline 2dc2bad1 on 358/358 | chore/sdl3-default |

### test/web-snippet-triage

No row: no engine code or desktop shot changed (the oracle build-sdl3 takes, 358 shots, is
byte-identical to the SFML baseline 2dc2bad1). `tests/wasm/snippet_diff.py` (triage, not a
gate), now deterministic, web build-playground-sdl3 against build-sdl3 shots: 233 identical, 96
within 1/255, 9 small (2-8), 20 large, 0 web-failed, 10 skipped (`noshot`). Every large one has its
demonstrated cause in the script's `KNOWN_LARGE`: 17 rasterizer precision at pixel centres
(perturbing zoom/scale by 0.0003 removes or shrinks them; drawing the desktop after every step
changes none of them), `136` timer names from `id()` (same-frame timers fire in name order),
`434` a grid's first draw assigns its texture (#453; web frames draw, a desktop step() does not)
and `091` get_metrics() counts the web's draws. The `271/272` pair noted under feat/sdl3-web is
precision at zoom 1.5 (69440 px -> 990 at 1.5003).

### chore/remove-sfml

No row: no shot differs. `make shots SHOT_BASE=.claude/scratch/shots-baseline-sdl3-5c9da1c0` at
df8d3f2d: 358 captured, core = ES 358/358, core = the B9 baseline 358/358.

**Evidence run (B10), at df8d3f2d.** Suites `-j 6`; a test that failed was re-run alone with no load.

- `run_tests.py -j 6` on build/ (packaging included): 1118/1124, 15 skipped (hooks-only tests).
  Failures: `music_duration_position`, `sound_pitch_live`, `issue_505_interpreter_flags`,
  `issue_505_virtual_env_ignored`, `issue_557_callback_sys_exit` (all pass alone; timing under
  load) and `license_notices_web` (build-wasm-game was built before the licence change and
  carried the old THIRD_PARTY_LICENSES.md; passes after `make wasm-game`).
- `make hooks-test TEST_JOBS=6`: 1117/1125, 1 skipped (the paid pack). `issue_517_console_scripts`
  and `mcrf_project` fail alone too (#777: dist refuses a hooks build); the rest pass alone
  (`sound_pitch_live` once failed alone on a slow first pitch-1 run, then passed 4 of 4).
- `make null-test`: PASS. `make test-wasm`: 30/30 on each web build, keys 13/13.
- `make asan-test TEST_JOBS=6` (the first full suite on an SDL3 ASan build; build-asan was
  configured sfml before): 1107/1119, 7 skipped. None comes from this branch: libX11's
  XOpenDisplay leak in the windowed children of `window_recreate`, `key_repeat_x11`,
  `text_control_chars`, `platform_clipboard_x11` (B9 noted it); UBSan `Model3D.cpp:2133` (null
  to memcpy, an empty buffer) in `model3d_from_mesh_buffer`; LSan of CPython objects in
  `issue_724_api_server_{access,actions}`; `cpython_openssl_floor` (__lib_debug's `_ssl` built
  against the host's OpenSSL 3.0.20); timeouts under load (`textarea_log` passes alone in 22 s,
  `demo_scripts_smoke`, `issue_677_headless_script_return`, `issue_730_console_callback_exception`
  passes alone).
- Package smokes (`tools/smoke_package.py`): Linux (host, debian:13-slim, ubuntu:24.04), Windows
  (Wine), web: PASS (3 packages).

## 2. Tests edited

Reason classes: dialect port, env var rename, SFML-only reference removed, packaging set,
backend name in text.

| File | What changed | Reason class | Commit |
|---|---|---|---|

### feat/shader-dialect

| File | What changed | Reason class | Commit |
|---|---|---|---|
| `tests/unit/shader_test.py` | 9 shader sources: `uniform sampler2D texture` removed, `texture2D(texture, gl_TexCoord[0].xy)` -> `texture(mcrf_texture, mcrf_uv)`, `gl_Color` -> `mcrf_color`, `gl_FragColor` -> `mcrf_out` | dialect port, verified on SFML at 057eafc2 | 057eafc2 |
| `tests/regression/issue_563_shader_alpha_contract_test.py` | 2 shader sources ported as above; docstring and failure-message text say `mcrf_color` | dialect port, verified on SFML at 057eafc2 | 057eafc2 |
| `tests/regression/issue_562_tilelayer_alpha_test.py` | 3 shader sources ported; comment and row-label text say `mcrf_color` | dialect port, verified on SFML at 057eafc2 | 057eafc2 |
| `tests/regression/issue_755_shader_uniforms_test.py` | 2 shader sources ported | dialect port, verified on SFML at 057eafc2 | 057eafc2 |
| `tests/regression/issue_465_466_shader_uniform_leaks_test.py` | 1 shader source: `gl_FragColor` -> `mcrf_out` | dialect port, verified on SFML at 057eafc2 | 057eafc2 |
| `tests/regression/issue_601_shader_mouse_uniform_test.py` | 1 shader source: unused `uniform sampler2D texture` removed, `gl_FragColor` -> `mcrf_out` | dialect port, verified on SFML at 057eafc2 | 057eafc2 |
| `tests/regression/issue_692_bounds_hit_draw_test.py` | 1 shader source ported | dialect port, verified on SFML at 057eafc2 | 057eafc2 |
| `tests/regression/issue_451_no_display_test.py` | 1 shader source: `gl_FragColor` -> `mcrf_out` (still a RuntimeError with no display) | dialect port, verified on SFML at 057eafc2 | 057eafc2 |
| `tests/unit/grid_cell_sizes_test.py` | 1 shader source ported | dialect port, verified on SFML at 057eafc2 | 057eafc2 |
| `tests/integration/null_backend_test.py` | 1 shader source: `gl_FragColor` -> `mcrf_out` (still a RuntimeError on the null backend) | dialect port, verified on SFML at 057eafc2 | 057eafc2 |
| `tests/benchmarks/render_batch_bench.py` | 1 shader source ported | dialect port, verified on SFML at 057eafc2 | 057eafc2 |
| `tests/fuzz/fuzz_shader_bindings.py` | `GOOD_FRAG`: `gl_FragColor` -> `mcrf_out` (compiles on SFML; the fuzz build was not run) | dialect port, verified on SFML at 057eafc2 | 057eafc2 |
| `tests/unit/render_shaders_probe_test.py` | the asserted dialect name `glsl120-sfml` -> `mcrf-glsl-1` (plan 5.2; the only assertion changed), and the docstring; the probe's own source (TestHooks.cpp) writes `mcrf_out` | dialect port, verified on SFML at 057eafc2 | 057eafc2 |

### feat/sdl3-gl-device

| File | What changed | Reason class | Commit |
|---|---|---|---|
| `src/testhooks/TestHooks.cpp` (`render_deferred_probe`'s shader) | `gl_FragColor = col` -> `mcrf_out = col`: B1 missed this source, which reaches the device directly (no old-dialect check); Mesa's 3.30 core accepts `gl_FragColor`, GLSL ES 3.00 refuses it, so the probe failed only under `MCRF_GL=es` | dialect port | c3c0241c |
| `tests/regression/issue_480_stretch_sprites_test.py` | section 3's precondition ("the chunk render target really failed") reads the engine's own `TextureWarning` ("...RenderTexture for chunk..."), recorded with `warnings.catch_warnings`, instead of looking for SFML's "render texture" line on stderr (the test ignores TextureWarning, so only SFML's message reached stderr). Passes on SFML and sdl3 | backend name in text | 81257bb0 |
| `src/backend/sdl3/Sdl3TestHooks.cpp` (`render_context_probe_test`'s reference) | on the sdl3 backend the reference is raw GL (own program, buffer, framebuffer, matrices) instead of SFML; the test file is unchanged and passes on core and ES | SFML-only reference removed (replaced on sdl3; the SFML one stays until B10) | 75f61883 |

### feat/sdl3-audio

| File | What changed | Reason class | Commit |
|---|---|---|---|
| `tests/benchmarks/run_terrain_voxel_vs_050.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/benchmarks/terrain_chunk_cull_bench.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/benchmarks/terrain_voxel_vs_050.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/benchmarks/viewport3d_blit_bench.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/benchmarks/voxel_upload_bench.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/integration/cookbook_audio_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/integration/cookbook_demos_standalone_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/integration/issue_500_engine_locate_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/integration/issue_509_deps_keeps_foreign_venv_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/integration/issue_517_console_scripts_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/integration/mcrf_project_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/integration/venv_pip_end_to_end_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/packaging/issue_498_sysconfigdata_packaged_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/packaging/issue_499_project_deps_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/packaging/network_stdlib_packaged_windows_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/packaging/venv_packaged_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/callback_sys_exit_quiet_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_422_script_filename_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_440_audio_voices_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_451_no_display_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_452_main_script_path_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_453_454_grid_texture_cell_size_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_468_exit_teardown_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_496_dev_hotkeys_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_502_sys_path_order_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_503_profiler_key_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_505_interpreter_flags_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_505_python_mode_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_505_venv_prefix_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_505_virtual_env_ignored_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_508_hotkey_text_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_511_x11_modifier_state_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_518_init_ready_path_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_566_windows_freetype_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_580_script_path_directory_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_585_headless_3d_screenshot_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_603_non_ascii_argv_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_605_windows_utf8_argv_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_709_exec_script_dir_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_718_running_engine_first_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/regression/issue_755_text_no_display_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/run_tests.py` | sets `SDL_AUDIO_DRIVER=dummy` in every test's environment (the runner did not set `ALSOFT_DRIVERS`; it still does not) | env var rename | 948beecc |
| `tests/snippets/CONTRIBUTING.md` | the documented test environment gains `SDL_AUDIO_DRIVER=dummy` | env var rename | 948beecc |
| `tests/stress/run_thread_matrix.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/unit/audio_formats_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |
| `tests/unit/engine_config_test.py` | `SDL_AUDIO_DRIVER=dummy` added beside `ALSOFT_DRIVERS=null` (child env, or the documented command line) | env var rename | 948beecc |

### feat/sdl3-join

| File | What changed | Reason class | Commit |
|---|---|---|---|
| `tests/integration/window_recreate_test.py` | `vsync` is checked against the contract, not the request: after `vsync = True` it reads True with no warning, or False with exactly one `[McRogueFace] Warning: ... vsync ...` line on stderr (the fallback rule: degrade, warn once, queryable); every later state keeps whichever it was. Xvfb's GL refuses a swap interval of 1 once the SDL3 device's context exists; SFML cannot tell and reads the request. Passes on both | backend capability reported | 4f89e5de |
| `tests/regression/issue_601_real_pointer_mapping_test.py` | the child's window is searched with `xdotool search --onlyvisible`: the test's own engine (headless, same display) holds the SDL3 device's unmapped 1x1 "McRogueFace GL" context window (section 4), which the unfiltered search found first, so the pointer was placed relative to it (offset 511,383). The engine's mapping was right. Passes on both | test found the wrong window | a0a947bd |
| `tests/snapshots/api_surface.golden.txt` | `Sound.pitch: Any` -> `float`: e4c84861 (B5) typed the docstring without re-baselining, so `api_surface_snapshot_test` failed on SFML and build-sdl3 alike; regenerated with `MCRF_UPDATE_API_SNAPSHOT=1`, one line changed | docstring typed | 77899226 |

### feat/sdl3-packaging

| File | What changed | Reason class | Commit |
|---|---|---|---|
| `tests/packaging/issue_525_linux_closure_packaged_test.py` | check 1 (libsfml-audio's libFLAC is shipped) becomes: lib/ is exactly the binary's and extension modules' DT_NEEDED closure inside the build's lib/, walked with readelf, as real files under their recorded names (SFML's libFLAC ships as part of it); check 4 holds README.md to `ENGINE_PACKAGES` of every backend; packages the build under test. Passes on build/ and build-sdl3/ | packaging set | dfe7d0bf |
| `tests/packaging/license_notices_packaged_test.py` | the gate's teeth use the libtcod row and the `libtcod` entry (every backend ships it) instead of libFLAC / `flac` (SFML only); packages the build under test | packaging set | 9a20f659 |
| `tests/packaging/license_notices_windows_test.py` | the Windows build is MCRF_WINDOWS_BUILD_DIR; the teeth use the `libtcod.dll` row instead of `openal32.dll` (SFML only) | packaging set | 9a20f659 |
| `tests/packaging/issue_675_windows_dll_closure_test.py` | the Windows build is MCRF_WINDOWS_BUILD_DIR; the fixed list of SFML DLLs and openal32.dll that must ship becomes every DLL beside the exe that the exe imports itself, plus libtcod.dll and python3.dll (the llvm-readobj oracle comparison is unchanged) | packaging set | 9a20f659 |
| `tests/packaging/issue_498_sysconfigdata_packaged_test.py` | packages the build under test (the running engine) instead of build/ | packaging set | 9a20f659 |
| `tests/packaging/issue_703_stale_build_scripts_test.py` | checks the build under test instead of build/ | packaging set | 9a20f659 |
| `tests/packaging/issue_704_default_game_boot_test.py` | packages the build under test instead of build/ | packaging set | 9a20f659 |
| `tests/packaging/network_stdlib_packaged_test.py` | runs tools/package.sh with BUILD_DIR = the build under test | packaging set | 9a20f659 |
| `tests/packaging/network_stdlib_packaged_windows_test.py` | runs tools/package.sh with BUILD_DIR and WINDOWS_BUILD_DIR = the builds under test | packaging set | 9a20f659 |
| `tests/packaging/venv_packaged_test.py` | runs tools/package.sh with BUILD_DIR = the build under test | packaging set | 9a20f659 |
| `tests/packaging/web_package_test.py` | stand-in builds write `EMSCRIPTEN:INTERNAL=1` (what emcmake writes) and MCRF_BACKEND; a desktop build is refused as "not a web build" instead of naming MCRF_SDL2; new cases: an SDL3 web build is accepted, a desktop SDL3 build refused | packaging set | b77030d3 |
| `tests/run_tests.py` | MCRF_WINDOWS_BUILD_DIR (default build-windows/), made absolute and exported; the three Windows packaging tests' EXTERNAL_INPUTS name it; comments say packaging packages the build under test | packaging set | 9a20f659 |
### feat/sdl3-web

| File | What changed | Reason class | Commit |
|---|---|---|---|
| `tests/wasm/run_wasm_tests.py` (`arc_pixels`) | arc D's `origin` is `(0, 0)`, not its centre `(700, 550)`: since #692 (bc7a557e) the pivot is pos + origin and an Arc's pos is its centre, so the old value turned D about (1400, 1100), off the frame, on every backend (desktop SFML and SDL3: no magenta pixel, bounds at x 1865; with `(0, 0)` 1257 px). #756 was this stale test, not the renderer. Passes on all four web builds | stale test (pre-#692 origin) | 10370c86 |
| `tests/wasm/run_wasm_tests.py` (`shader_dialect`) | comment only: a compile error is `shader_pixels`' check now that the web compiles with `-fexceptions` (#769) | comment | 1326ff85 |
| `tests/wasm/run_wasm_tests.py` (runner) | `SHIM_KNOWN`: on a page without `Module.SDL3` (the SDL2 shim), a failure of `framerate_limit` or `audio_decode` is printed `[KNOWN]` with its detail, JUnit `skipped`, not counted; the SDL3 build has no allowance. Deleted with the shim (B10) | backend capability reported | 1326ff85 |
| `tests/wasm/run_wasm_key_tests.py` (`focus_loss_clears_modifiers`) | after its window `blur`, dispatches the `focus` a browser sends when the user returns. SDL3 kept the window unfocused, and an unfocused SDL3 window gets no text, so every later typing test failed on SDL3. Passes on both | test left the page in a state no user reaches | 6b15f8b5 |
| `tests/packaging/web_package_test.py` | stand-in caches are SDL3 caches (`MCRF_BACKEND:STRING=sdl3`); a web one carries `EMSCRIPTEN:INTERNAL=1`, and the desktop one is refused naming `EMSCRIPTEN` (`web_archive` checks that now, not `MCRF_SDL2`). B8's file; the one check line plan section 10 gives B7 | packaging set | 62095210 |

### feat/window-object

| File | What changed | Reason class | Commit |
|---|---|---|---|
| `tests/unit/render_deferred_probe_test.py` (hooks) | a new expected key, `two_contexts`: a second RenderContext on a second offscreen surface records a draw of a texture, the texture is released, the engine context draws and submits a frame; the texture must survive that submit, be drawn by the second context's and be destroyed after it, and the second surface's backbuffer must read back what its pass drew at its own size. Mutation-checked: a submit that clears every context's recorded uses makes the second submit draw a freed texture (`SfmlDevice::draw: no texture has id 22`, abort). Passes on build-hooks and build-sdl3-hooks | new case (recorded uses per context, plan 9.1) | 3780a10c |
| `tests/regression/issue_430_identity_window_timer_test.py` | `Window()` is expected to raise RuntimeError naming #732, not TypeError: a second window is Milestone C, and the brief fixes the message | API changed on purpose | b2a5addd |
| `tests/snapshots/api_surface.golden.txt` | re-baselined with `MCRF_UPDATE_API_SNAPSHOT=1`: `current_scene`'s doc (it is `mcrfpy.window.scene`) and the new `Window.scene: Scene \| None` | API changed on purpose | b2a5addd |

### feat/sdl3-web-package

| File | What changed | Reason class | Commit |
|---|---|---|---|
| `tests/regression/issue_718_running_engine_first_test.py` | the in-tree fakes (`build/`, `build-windows/`) get a CMake cache (`MCRF_BACKEND=sfml`, Release): the Windows sibling is now chosen by backend from the caches (#773), and a fake without one cannot say its backend | packaging set | 82da3890 |
| `tests/integration/mcrf_project_test.py` | the Windows check no longer looks for `build-windows/` itself: it runs `dist --platform windows` and, if this tree has no Windows build of the engine's backend, requires the error to name the make target; the Linux and Windows packages' binaries must link the engine's backend (DT_NEEDED / PE imports, #773). Passes on build/ and build-sdl3/ (with build-windows-sdl3 there) | packaging set | 82da3890 |
| `tests/run_tests.py` (runner) | `MCRF_WEB_BUILD_DIR` (default build-wasm-game), made absolute and exported like `MCRF_WINDOWS_BUILD_DIR`; `license_notices_web_test.py` is in `EXTERNAL_INPUTS` (SKIP without the web build's `.wasm`) | packaging set | 04555d72 |
| `tests/packaging/_builds.py` (helper) | `WEB_DIR`: the web build the packaging tests package (`MCRF_WEB_BUILD_DIR`) | packaging set | 04555d72 |

### test/web-snippet-triage

| File | What changed | Reason class | Commit |
|---|---|---|---|
| `tests/wasm/snippet_diff.py` (triage tool, not a gate) | rewritten: the web capture runs at the desktop shot's simulated time (virtual `performance.now()`, a gate on Emscripten's main loop, 16 ms per frame, `/scripts/game.py` emptied before `main()`, `automation.screenshot()` read from the in-memory FS instead of the canvas); the oracle is named (`--oracle` / `--desktop-build`), no `snippet-shots/` default; categories identical / match (max 1/255) / small (2-8) / large / web-failed / skipped; exit 1 on web-failed or an unexplained large (`KNOWN_LARGE`); `--channel-tol`/`--frac-gate` gone. `make test-wasm-diff` takes `WASM_DIFF_BUILD` / `WASM_DIFF_DESKTOP`; tests/wasm/README.md section rewritten | triage rule (John, 2026-12-21: ±1/255 is a match) | ac00975a |

### chore/sdl3-default

| File | What changed | Reason class | Commit |
|---|---|---|---|
| `tests/regression/issue_773_backend_sibling_test.py` | the make command the "no Windows build" error names: `make windows` for an SDL3 engine (was `make windows-sdl3`) and `make windows MCRF_BACKEND=sfml` for an SFML one (was `make windows`), as `locate._make_target` now says with SDL3 the default. Every other check unchanged | default backend flipped | 40b963eb |
| `tests/snippets/110_version_info.py` | caption text "Built with SFML, libtcod, and Python" -> "Built with SDL3, libtcod, and Python" (plan 11.3); its shot is the one C5 row in section 1 | backend name in text | this commit |

### chore/remove-sfml

| File | What changed | Reason class | Commit |
|---|---|---|---|
| `tests/benchmarks/run_terrain_voxel_vs_050.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/benchmarks/terrain_chunk_cull_bench.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/benchmarks/terrain_voxel_vs_050.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/benchmarks/viewport3d_blit_bench.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/benchmarks/voxel_upload_bench.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/integration/cookbook_audio_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/integration/cookbook_demos_standalone_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/integration/framerate_limit_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/integration/issue_500_engine_locate_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/integration/issue_509_deps_keeps_foreign_venv_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/integration/issue_517_console_scripts_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/integration/venv_pip_end_to_end_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/packaging/issue_498_sysconfigdata_packaged_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | c64d62b4 |
| `tests/packaging/issue_499_project_deps_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | c64d62b4 |
| `tests/packaging/venv_packaged_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | c64d62b4 |
| `tests/regression/callback_sys_exit_quiet_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_422_script_filename_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_440_audio_voices_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_451_no_display_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_452_main_script_path_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_453_454_grid_texture_cell_size_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_468_exit_teardown_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_496_dev_hotkeys_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_502_sys_path_order_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_503_profiler_key_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_505_interpreter_flags_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_505_python_mode_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_505_venv_prefix_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_505_virtual_env_ignored_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_508_hotkey_text_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_511_x11_modifier_state_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_518_init_ready_path_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_580_script_path_directory_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_585_headless_3d_screenshot_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_603_non_ascii_argv_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_605_windows_utf8_argv_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_709_exec_script_dir_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_731_mouse_buttons_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_755_text_no_display_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/stress/run_thread_matrix.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/unit/engine_config_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/unit/music_duration_position_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/unit/sound_pitch_live_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/unit/soundbuffer_format_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/run_tests.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/integration/_x11_input.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/integration/mcrf_project_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | c64d62b4 |
| `tests/packaging/network_stdlib_packaged_windows_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | c64d62b4 |
| `tests/regression/issue_566_windows_freetype_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/regression/issue_718_running_engine_first_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | c64d62b4 |
| `tests/unit/audio_formats_test.py` | `ALSOFT_DRIVERS=null` (OpenAL Soft's, for the SFML build) no longer set; `SDL_AUDIO_DRIVER=dummy` stays | env var removed | 2afa8760 |
| `tests/unit/input_parity_test.py` | docstring rewritten for the SDL3 backend; `test_text_entry_audit` audits `src/backend/sdl3/Sdl3Platform.cpp` (TEXT_INPUT decodes every code point and queues the rest, `pollEvent` drains them, key events carry `modsFrom` with all four SDL_KMOD flags) instead of the deleted `SDL2Renderer.cpp` | SFML-only reference removed | 2afa8760 |
| `tests/unit/read_incomplete_target_test.py` | the `supported: False` branch ("only the SFML backend cannot make one") is now a failure: every hooks build is SDL3 | SFML-only reference removed | 2afa8760 |
| `tests/regression/issue_731_window_gone_before_surface_test.py` | the same: "only the SFML backend has no such case" is now a failure | SFML-only reference removed | 2afa8760 |
| `tests/unit/render_context_probe_test.py` | docstring: compares against the backend's raw-GL reference (BackendReference.h), not SFML; checks unchanged | backend name in text | 2afa8760 |
| `tests/wasm/run_wasm_tests.py` | `SHIM_KNOWN` and the KNOWN outcome removed (a shim web build no longer exists): `framerate_limit` and `audio_decode` must pass | SFML-only reference removed | 2afa8760 |
| `tests/wasm/run_wasm_key_tests.py` | docstring: SDL3's emscripten backend, not SDL2's | backend name in text | 2afa8760 |
| `tests/wasm/snippet_diff.py` | usage text names `build-playground`/`build` and `make shots` (the -sdl3 targets are gone) | backend name in text | 2afa8760 |
| `tests/run_tests.py` | comments: no build-*-sdl3 directories or `make wasm-game-sdl3` | backend name in text | 2afa8760 |
| `tests/integration/null_backend_test.py` | the banned-library regex drops `sfml` and `openal` (neither exists); docstring says no SDL, GL or X11 | SFML-only reference removed | 2afa8760 |
| `tests/integration/_x11_input.py` | two comments no longer name the SFML backend as live | backend name in text | 2afa8760 |
| `tests/integration/clipboard_system_test.py` | docstring: text crosses into the system clipboard as UTF-8 (no `from_utf8`/SFML) | backend name in text | 2afa8760 |
| `tests/integration/platform_key_table_x11_test.py` | docstring: the SFML build was the specification and passed before B10 | backend name in text | 2afa8760 |
| `tests/integration/window_recreate_test.py` | docstring and a comment: no SFML-backend alternative | backend name in text | 2afa8760 |
| `tests/regression/issue_692_bounds_hit_draw_test.py` | docstring: "Run with a display" (was "under the SFML build") | backend name in text | 2afa8760 |
| `tests/regression/issue_731_mouse_buttons_test.py` | docstring: "Runs on the SFML and SDL3 builds" removed | backend name in text | 2afa8760 |
| `tests/regression/issue_566_windows_freetype_test.py` | docstring/comment: Captions are the engine's text on the same FreeType, no `sfml-graphics-2.dll` | backend name in text | 2afa8760 |
| `tests/unit/audio_formats_test.py` | docstring: FLAC and MP3 are decoded by SDL_mixer 3's dr_flac/dr_mp3 | backend name in text | 2afa8760 |
| `tests/fuzz/fuzz_texture_factory.py` | docstring: no `sf::Texture`/SFML-backed fuzz build | backend name in text | 2afa8760 |
| `tests/packaging/issue_525_linux_closure_packaged_test.py` | one Linux closure: HOST_PROVIDED has no OpenAL/vorbis/ogg/FLAC, check 4 reads the flat `smoke_package.ENGINE_PACKAGES`; docstring updated | packaging set | c64d62b4 |
| `tests/packaging/web_package_test.py` | stand-in builds have `MCRF_BACKEND=sdl3` only (no `MCRF_SDL2` line, no `backend=` argument); case 1b (the SDL3 build) folds into case 1 and the desktop-SDL3 refusal into the desktop one | SFML-only reference removed | c64d62b4 |
| `tests/regression/issue_773_backend_sibling_test.py` | rewritten for one backend: the other backend's builds are stand-ins of a removed one (`old`), passed over and listed in the error; an engine of `null` or `old` asking for a Windows package is refused (`<backend>-backend build, which has no windows build`), not told `make windows MCRF_BACKEND=<it>`; the web configure is `-DMCRF_BACKEND=sdl3` and nothing else backend-specific; an `old` engine's web build is refused | SFML-only reference removed | c64d62b4 |
| `tests/regression/issue_718_running_engine_first_test.py` | the fake caches say `MCRF_BACKEND=sdl3` (were sfml) | SFML-only reference removed | c64d62b4 |
| `tests/integration/mcrf_project_test.py` | `package_backend` recognises SDL3 libraries only; a comment | SFML-only reference removed | c64d62b4 |
| `tests/packaging/_builds.py, issue_675_windows_dll_closure_test.py, license_notices_web_test.py, license_notices_windows_test.py, network_stdlib_packaged_test.py, network_stdlib_packaged_windows_test.py` | docstrings and messages: no `build-*-sdl3` directories, `make windows-sdl3`, `make wasm-game-sdl3` or `package-web-sdl3`; issue_675 names SDL3.dll and SDL3_mixer.dll only | backend name in text | c64d62b4 |

### docs/sdl3

| `tests/benchmarks/profile_workload.py` | a comment: the PNG encoder is `stbi_zlib_compress` (no libsfml) | backend name in text | 5de36296 |

## 3. Tests added

| File | What it pins | Branch |
|---|---|---|

### feat/shader-dialect

| File | What it pins | Branch |
|---|---|---|
| `tests/unit/shader_dialect_test.py` | the dialect compiles; `Shader.source` is the user's text; `mcrf_uv` orientation (y 1 at the top); compile-error lines are the user's; every old construct is a ValueError naming it, its line and its replacement; comments and longer identifiers are not | feat/shader-dialect |
| `tests/integration/shaders_guide_recipes_test.py` | every fence of docs/shaders.md runs and its claims hold by pixels | feat/shader-dialect |
| `tests/wasm/run_wasm_tests.py::shader_dialect` | on the web: two dialect shaders draw (tint, `mcrf_uv` ramp) and old constructs are refused by name | feat/shader-dialect |

### feat/sdl3-audio

| File | What it pins | Branch |
|---|---|---|
| `tests/unit/sound_pitch_live_test.py` | T1: pitch 2 / 0.5 finish a sound in half / twice the time, a pitch set while playing applies live (wall clock of a silent real-time device); `Sound.pitch` refuses values outside 0.01..100, NaN and inf (ValueError, value kept); `play_varied` keeps its draw in range. Passes on SFML and build-sdl3; fails on a backend whose setPitch does nothing | feat/sdl3-audio |
| `tests/unit/music_duration_position_test.py` | T3: `Music.duration` is the file's (WAV, FLAC, MP3, OGG); `position` advances while playing, holds while paused, is 0 after stop() and at the end of the file; a seek while playing jumps, a seek while stopped is where play() starts (sf::Music's behaviour, measured). Passes on SFML and build-sdl3; fails on a stream whose position is always 0 | feat/sdl3-audio |
| `tests/unit/soundbuffer_format_test.py` | T4: `SoundBuffer(path)` reports the file's channels and rate and all its samples; `from_samples` keeps (2 ch, 22050 Hz) and (1 ch, 11025 Hz) and plays each for its 0.6 s on the device. Passes on SFML and build-sdl3; fails on a device buffer forced to mono 44100 Hz (the old shim) | feat/sdl3-audio |

### feat/sdl3-platform

| File | What it pins | Branch |
|---|---|---|
| `tests/integration/_x11_input.py` | (helper, not a test) private Xvfb; a windowed child that drives its own window with xdotool in its startup script, so the first frame's input pass reads the events before anything is drawn | feat/sdl3-platform |
| `tests/integration/platform_key_table_x11_test.py` | all 101 keys from a real X keyboard (XTEST) arrive as SFML 2.6 named them (value = position in `mcrf::Key`), PRESSED then RELEASED; KP_Enter is ENTER, KP_Delete is PERIOD; keypad digits stay NUMPAD_n with NumLock on. The plan's `key_table_sdl3_test` (hooks) is instead compile-time `static_assert`s in `src/backend/sdl3/Sdl3Keys.h` (every Key once, no SDL key code twice, round trip) plus this test | feat/sdl3-platform |
| `tests/integration/text_control_chars_test.py` | Backspace, Tab, Enter, Escape, KP_Enter, Delete reach `on_key` and never `on_text`; printable and shifted keys type their text (pinned on SFML first) | feat/sdl3-platform |
| `tests/integration/key_repeat_x11_test.py` | T6 on the desktop: a held key is PRESSED, REPEATED (>= 3), RELEASED, and each repeat types its text | feat/sdl3-platform |
| `tests/integration/platform_events_x11_test.py` | real pointer motion, buttons LEFT/MIDDLE/RIGHT/X1/X2, wheel in four directions (#548 signs), `mouse.left/middle/right` real-time state, a window-system resize (`on_resize`), focus out and back (`on_unfocus`, `on_focus`) | feat/sdl3-platform |
| `tests/integration/platform_clipboard_x11_test.py` | the clipboard both ways with another X client (xclip), non-ASCII text, before the first frame (`clipboard_system_test.py` needs the owner to run frames) | feat/sdl3-platform |
| `tests/integration/window_recreate_test.py` | #757: `resolution` and `fullscreen` keep the style (WM_NORMAL_HINTS), `framerate_limit` and `vsync`; a windowed window the desktop's size reads `fullscreen` False; leaving fullscreen restores style and size | feat/sdl3-platform |

### feat/sdl3-join

| File | What it pins | Branch |
|---|---|---|
| `tests/regression/issue_731_mouse_buttons_test.py` | `mcrfpy.mouse.left/middle/right` and `repr(mouse)` are bools at top level, in a Timer callback and in a thread holding `mcrfpy.lock()`; with no display each raises RuntimeError and the process exits 0 (the B4-era abort of `071_mouse_state` was the B0 stub throwing through PyMouse). Passes on SFML and build-sdl3 | feat/sdl3-join |
| `tests/integration/framerate_limit_test.py` | T2: windowed, vsync off: `framerate_limit = 30` gives 20..33 fps over 2 s, `0` gives > 60 and > 1.8x the limited rate, `15` set on the running window gives 10..17. Passes on SFML (29.0 / 294 / 14.9) and build-sdl3 (29.9 / 426 / 15.0) | feat/sdl3-join |
| `tests/unit/read_incomplete_target_test.py` (hooks) | T5: a render target whose texture storage the backend took away (`make_unreadable`, 0x0 storage: incomplete framebuffer) read through the device raises DeviceError naming the unreadable framebuffer, returns no image, and the device works after. On SFML the probe reports it cannot make one (glGetTexImage reads never fail that way), section 4 | feat/sdl3-join |

### feat/sdl3-packaging

| File | What it pins | Branch |
|---|---|---|
| `tests/packaging/_builds.py` | (helper, not a test) the builds the packaging tests package: the running engine's directory, and MCRF_WINDOWS_BUILD_DIR | feat/sdl3-packaging |
### feat/sdl3-web

| File | What it pins | Branch |
|---|---|---|
| `run_wasm_tests.py::shader_pixels` | a user uniform tints a Frame (magenta), a shader samples a Sprite's texture (green to red by `.gbra`), the background stays black, by canvas pixels; a compile error is `Shader()`'s `ValueError` naming line 3 (#769), and Python runs after it | feat/sdl3-web |
| `run_wasm_tests.py::key_repeat` | T6 on the web: a key held on the focused canvas is PRESSED, REPEATED x3, RELEASED, with its text on every press and repeat. Passes on both backends | feat/sdl3-web |
| `run_wasm_tests.py::framerate_limit` | T2 on the web: limit 30 gives 20..33 fps over 2 s, also with vsync on; limit 0 (requestAnimationFrame) > 1.5x that. SDL3: passes; shim: `[KNOWN]` (vsync 60.3 fps: the shim's vsync replaces the limit) | feat/sdl3-web |
| `run_wasm_tests.py::audio_decode` | WAV (written by the page), OGG (engine asset), FLAC and MP3 (`tests/assets/audio`) load as SoundBuffer, Sound and Music with the file's rate, channels and length, and play and stop. SDL3: passes; shim: `[KNOWN]` (no FLAC/MP3, WAV resampled to 44100, Music duration 0) | feat/sdl3-web |
| `run_wasm_tests.py::zoomed_resize` | fractional device-pixel ratios (1.25, 1.5, 0.9) with resize and scroll give no page error, and Python keeps running: what `emscripten_pre.js` guarded against, deleted in 25e6b39e | feat/sdl3-web |
| `run_wasm_key_tests.py::editor_keeps_its_keys` | R7: with the playground's code editor focused, letters, Backspace and Backquote edit the code and reach neither `on_key`/`on_text` nor the developer tools; a canvas click gives the keyboard back. Passes on both backends | feat/sdl3-web |

### feat/window-object

| File | What it pins | Branch |
|---|---|---|
| `tests/unit/window_scene_test.py` | `Window.scene` and `mcrfpy.current_scene` are one property: each sees what the other set, by Scene and by name, and `Scene.activate()` shows the scene in the main window; the same TypeError / KeyError / AttributeError from both spellings, a failed assignment changes nothing; on_enter/on_exit once per switch whichever spelling switched; `Window()` raises RuntimeError naming #732; `Window.get() is mcrfpy.window`, and a weak reference to it stays alive after the last Python reference while the engine has the window (identity pin). Passes on SFML and build-sdl3 | feat/window-object |
| `tests/regression/issue_731_window_gone_before_surface_test.py` (hooks) | a window freed before its render surface (as `GameEngine::cleanup()` does when `destroySurface()` fails, or a constructor that throws after `createSurface()`), on a device and window of the probe's own (`_mcrf_testhooks.window_gone_probe`, `reference::window_gone`): `acquireBackbuffer()` and a texture raise DeviceError saying the window has closed, `destroySurface()` then moves the context to a hidden window and a texture reads back, and a device whose home window went first is destroyed. Before the fix the device kept the window by pointer: under `make sdl3-asan` the probe stopped with a SEGV in `__dynamic_cast` from `sdlWindowOf` on the freed window (`Sdl3Device.cpp:557`, acquireBackbuffer). On SFML the probe reports it has no such case (section 4) | feat/window-object |
| `run_wasm_tests.py::quit` | runs last: `mcrfpy.exit()` ends the main loop, `GameEngine::cleanup()` runs (`current_scene` then raises "No game engine initialized") and the page prints no `internal error`. Before the fix the SDL3 build printed `mcrogueface: internal error: destroying window 0's render surface: could not make the GL context current on its hidden window: Cannot make context current to another window` (measured on build-wasm-game-sdl3 at 8b944a3e). Passes on build-playground-sdl3 and build-wasm-game-sdl3 | feat/window-object |

### feat/sdl3-web-package

| File | What it pins | Branch |
|---|---|---|
| `tests/regression/issue_773_backend_sibling_test.py` | #773 with fake trees and stand-in emcmake/emmake: an SDL3 engine packages the tree's Release Windows build whose cache says sdl3 (an SFML engine the sfml one; a Debug build, a web build and a dependency build passed over; the directory name does not matter); none is an error naming `make windows-sdl3` / `make windows`, never the other backend's build or an install; two are an error asking for --engine; an engine with no `MCRF_BACKEND` or no cache is refused; the game's web build is configured `-DMCRF_BACKEND=sdl3 -DMCRF_SDL2=OFF` (sfml: `-DMCRF_SDL2=ON`), and a null-backend engine is refused | feat/sdl3-web-package |
| `tests/packaging/license_notices_web_test.py` | the web build under test (`MCRF_WEB_BUILD_DIR`) is the engine's backend; `package-web` from it makes a flat zip whose notices and assets pass; every input of its link map but the engine's objects has a Web row (SDL3: SDL 3, SDL_mixer 3 with dr_flac, dr_mp3, stb_vorbis; no SDL2 port, libogg or libvorbis); removing any Web row that covers the build names exactly the files it covered (25 rows on build-wasm-game, 29 on build-wasm-game-sdl3); a missing `sdl3` summary entry is named; a build without `mcrogueface.linkmap` fails. Passes on build/ + build-wasm-game and build-sdl3 + build-wasm-game-sdl3 | feat/sdl3-web-package |

## 4. Behaviour that differs below the engine (no test or shot changes)

A difference between the backends' raw events that no engine path reads. Entered only with the
reason it cannot be observed, demonstrated.

| Difference | Why nothing sees it | Pinned by | Branch |
|---|---|---|---|

### feat/sdl3-platform

| Difference | Why nothing sees it | Pinned by | Branch |
|---|---|---|---|
| SFML on X11 sends `TextEntered` 8, 9, 13, 27 (and 127) for Backspace, Tab, Enter, Escape (and Delete): it forwards whatever `Xutf8LookupString` returns (SFML `WindowImplX11.cpp:1831-1859`, only 0 skipped); SDL3 sends no text for them (`SDL_SendKeyboardText` drops text that starts with a control character, SDL `src/events/SDL_keyboard.c:777`) | `GameEngine::dispatchText` drops every code point below 0x20 and 0x7F-0x9F before `scene.on_text`, the overlay or any drawable (#495); `filterDevInput` only swallows text after a hotkey, without reading it; the TerminalLayer gets text only through `dispatchText` | `tests/integration/text_control_chars_test.py` passes on both builds | feat/sdl3-platform |
| **Deferred to #770 (hotkey/chord design review); SDL3 behaviour (no text while Ctrl/Alt held) kept meanwhile.** Alt+letter. Measured on Xvfb (XTEST): SFML types the letter (`on_text('a')` for LAlt+A and RAlt+A); SDL3 types nothing (SDL X11 sends no text while Ctrl or Alt is held, `SDL_x11events.c:1141`). Super+A types `a` on both; Ctrl+A on neither (SFML's 0x01 is dropped by `dispatchText`) | It is seen: a focused TextInput/TextArea gets `a` on Alt+A in the SFML build only. Not matched in B3 (it would mean synthesising text from key codes in the backend, around SDL's IME path); reported to the coordinator | none yet (probe: `.claude/scratch/dbg_alt.py` in the B3 worktree, not committed) | feat/sdl3-platform |

### feat/sdl3-join

| Difference | Why nothing sees it | Pinned by | Branch |
|---|---|---|---|
| An OGG with loop tags (LOOPSTART and friends): SFML plays it once; the SDL3 backend refuses it as never-ending ("the file never ends"), because SDL_mixer 3.2.6 ignores `MIX_PROP_AUDIO_LOAD_IGNORE_LOOPS_BOOLEAN` | It is seen: such a file loads on SFML and raises on SDL3. No engine asset or test file carries loop tags. Tracked as #772; no fix and no test in the join | none (#772) | feat/sdl3-join |
| SDL_mixer 3.2.6 leaks the FILE and descriptor it opened when `MIX_CreateAudioDecoder(path)` fails to probe a file; `Sdl3Audio.cpp`'s `Decoder` opens the stream itself so it can close it | Nothing: the workaround closes the stream on every path (LSan clean); tracked upstream-side as #771, cited in the code comment | LSan run of the audio tests (B5) | feat/sdl3-join |
| A headless engine on a display holds a GL context from startup, on an unmapped 1x1 X window titled "McRogueFace GL" (B4: `Sdl3Device` makes the context at construction when a display exists, so `caps()` can be answered on any thread; plan 4.1 said "on first draw"). SFML makes its context lazily, on an unnamed window | Only X clients that list unmapped windows see it: `xdotool search` without `--onlyvisible` found it (issue_601's fix). No engine path reads it. A run with no display still makes nothing (#451) | `tests/regression/issue_601_real_pointer_mapping_test.py` (searches mapped windows only) | feat/sdl3-join |
| `read_incomplete_target_test` (T5) cannot fail on SFML: SFML reads a texture's pixels with glGetTexImage (`sf::Texture::copyToImage`), never through its framebuffer, so its backend hook refuses to make an unreadable target and the test checks that refusal | SFML is removed in B10; the SDL3 device is the one that reads through framebuffers | `tests/unit/read_incomplete_target_test.py` | feat/sdl3-join |

### feat/sdl3-packaging

| Difference | Why nothing sees it | Pinned by | Branch |
|---|---|---|---|
| A Linux package's lib/ holds only the DT_NEEDED closure, each library under the name recorded: the SFML package loses the short-name copies the old staging made as links (`libpython3.15.so`, `libtcod.so`, `libsfml-*.so`, `libsfml-*.so.2.6`) and ships `libsfml-*.so.2.6` as the real file instead of `.so.2.6.2` | The loader asks only for DT_NEEDED names; no test, tool or doc in the tree read the other names (grep); `issue_525` and the clean-distro `ldd` and boot pass on both backends | `tests/packaging/issue_525_linux_closure_packaged_test.py` (exactly the closure) | feat/sdl3-packaging |
| The smoke gate's container run now also plays a sound (`--audio-on`) and records every library the loader initialised (`LD_DEBUG=files`), on both backends; for SDL3 it uses SDL's real ALSA driver on ALSA's null PCM, for SFML OpenAL's null driver as before | It is a gate, not engine behaviour. Mutation-checked on debian:13-slim with the SDL3 package: without `libxrandr2` the run fails naming `libXrandr.so.2` (Xvfb brings it: undocumented); without `libxcursor1` it fails on `REQUIRED_LOADS` (SDL runs without Xcursor); without `libasound2t64` no sound plays; without `libpulse0` among the recommended packages `libpulse.so.0` does not load | `tools/smoke_package.py` (run by `tools/release.sh` and the package workflows) | feat/sdl3-packaging |
### feat/sdl3-web

| Difference | Why nothing sees it | Pinned by | Branch |
|---|---|---|---|
| Web `vsync` asks nothing of SDL (stored and read back): SDL's Emscripten driver would turn a swap interval into `emscripten_set_main_loop_timing()`, replacing GameEngine's `framerate_limit` pacing. The shim's vsync does replace it (60 fps with limit 30) | The browser presents the canvas in step with the display whatever the swap interval, so there is no tearing to see; `framerate_limit` keeps working with vsync on (SDL3) | `run_wasm_tests.py::framerate_limit` | feat/sdl3-web |
| Web `waitForFrameLimit()` does not sleep | The main-loop timing GameEngine sets is the limit; `SDL_Delay` would busy-wait the page's only thread | `run_wasm_tests.py::framerate_limit` | feat/sdl3-web |
| The SDL3 web canvas has no alpha channel (`SDL_GL_ALPHA_SIZE` 0; desktop asks for 8) | The shim's canvas had none either; a desktop window ignores its alpha. With one, a translucent pixel would show the page behind the canvas | the web pixel checks (`arc_pixels`, `layer_alpha_pixels`, `shader_pixels`) | feat/sdl3-web |
| SDL3 web reads keys from `#canvas` (`SDL_HINT_EMSCRIPTEN_KEYBOARD_ELEMENT`), not the whole page (SDL's default) | It is seen, as intended: the game gets keys only while the canvas has the focus, which a click gives (both shells focus it on mousedown and on start) | `run_wasm_key_tests.py::editor_keeps_its_keys` | feat/sdl3-web |
| `MCRF_GL` on the web may only be `es` or unset (the context asks for ES 3.0 only; anything else is a DeviceError) | Emscripten's environment is empty unless a page sets it; no shell does | none | feat/sdl3-web |

### feat/window-object

| Difference | Why nothing sees it | Pinned by | Branch |
|---|---|---|---|
| **Decision (B6): when the GL context is made.** Kept as B4 made it: with the device's first surface, which the engine creates in its constructor, so at startup. Windowed, the context is made on the game window (no other X window: measured 0 "McRogueFace GL" windows, 1 engine window on build-sdl3 under Xvfb); headless on a display, on an unmapped 1x1 "McRogueFace GL" window (measured 1); with no display nothing is made (#451). Making it on first render instead was not done: `caps()` must be answerable on any thread (a texture made under `mcrfpy.lock()` asks for `max_texture_size`, `Texture.from_font`, `Shader`, `GlyphCache::pageLimit`), SDL makes windows and contexts only on the device thread, and a thread that does not hold `mcrfpy.lock()` cannot ask the main thread to do it, so the first such query would fail or wait forever. A headless run with no context until something renders needs a context with no window: #767 (EGL offscreen). New in B6: destroying the surface of the window the context lives on moves the context onto the hidden carrier window first (`GLContext::rehome`), so at shutdown a windowed run makes that unmapped window for the moments before exit (read from the code path, `Sdl3Device::destroySurface` -> `GLContext::rehome`, called by `GameEngine::cleanup()` before the window closes; not measured) | Only X clients that list unmapped windows see the headless carrier (section 4, feat/sdl3-join row); the shutdown carrier exists after the game window is closed and before the process exits, when no engine path runs | probe: `.claude/scratch/b6/ctx/probe.sh` and `probe_h.sh` in the B6 worktree (xdotool counts while the engine idles), not committed | feat/window-object |
| `mcrfpy.current_scene` read with no engine (after `GameEngine::cleanup()` sets `McRFPy_API::game` to null) raises `RuntimeError("No game engine initialized")`; it returned None (`api_get_current_scene`, master 2dc2bad1). It is `mcrfpy.window.scene` now, whose getter needs the engine's window | Reachable only after the engine is gone: on the web after a quit (the page's REPL still runs Python), and in code that outlives `cleanup()`. No test or script read None there; `run_wasm_tests.py::quit` now uses the RuntimeError to tell that cleanup ran | `run_wasm_tests.py::quit` | feat/window-object |
| The `current_scene` setter's TypeError text changed: `current_scene must be a Scene object or scene name string` (master) is now `Window.scene / current_scene must be a Scene or a scene name (str), not <type>`, one message for both spellings | Same exception type; no test, doc or script matched the old text (grep of tests/, docs/, src/) | `tests/unit/window_scene_test.py` (same TypeError from both spellings) | feat/window-object |
| The GL context's windows are kept by SDL_WindowID, not pointer (`Sdl3Device` `home_` and each surface's window, `GLContext` `made_on_`/`current_`), resolved when needed (`SDL_GetWindowFromID`, `sdl3::windowWithId`). SDL never reuses a window id (`SDL_GetNextObjectID`, SDL `src/SDL_utils.c:164`). A window closed or freed before its surface is a DeviceError where it used to be read after free; `~Sdl3Device` then skips its GL deletes (the context owns those objects alone, so destroying it frees them) | Only a surface whose window went first is affected, which the engine does only when `destroySurface()` failed or its constructor threw | `tests/regression/issue_731_window_gone_before_surface_test.py` | feat/window-object |
| On the web, destroying the game window's surface no longer moves the GL context (`GLContext::rehome` throws there; `Sdl3Device::destroySurface` marks the device windowless instead). SDL 3.4.22's Emscripten driver binds every SDL window to `#canvas` (`src/video/emscripten/SDL_emscriptenvideo.c:583-587`), sizes that canvas to 1x1 when it makes one (`:602`) and refuses to make a WebGL context current on any window but its own (`SDL_emscriptenopengles.c:156-165`), so the hidden carrier window resized the page canvas and the move failed (the `internal error` above). After a quit the canvas element is 0x0 either way: SDL sizes a destroyed window's canvas to 0x0 (`SDL_emscriptenvideo.c:691-692`), which is the game window closing in `cleanup()` | Only after the game has quit; nothing draws then (`current()` raises if anything tries) | `run_wasm_tests.py::quit` | feat/window-object |

### chore/sdl3-default

| Difference | Why nothing sees it | Pinned by | Branch |
|---|---|---|---|
| **Fixed (B9): every SDL window has the device's one pixel format.** The game window was made with SDL's default GL attributes (`Sdl3Context.h` said the platform applied the device's; it did not), the context was made on it (B6), and at quit `GLContext::rehome()` made the hidden carrier with the device's attributes: another pixel format, on which WGL refuses the context (`internal error: destroying window 0's render surface: ... wglMakeCurrent()`, every Windows quit, 3 of 3 under Wine; GLX accepts it, so Linux never showed it). `applyGLAttributes(es)` is split: `applyPixelFormatAttributes()` (reset, RGBA8, double buffer, no depth/stencil/MSAA/sRGB; the same for core and ES) runs before every `SDL_CreateWindow` with `SDL_WINDOW_OPENGL` (the platform's only create; the #757 re-create and fullscreen keep the window) and before the context's own hidden window; the version attributes are set after it, right before `SDL_GL_CreateContext`. On Linux the game window's visual is now RGBA8 with no depth buffer (was SDL's default) | Nothing draws into the window's depth buffer (the device has none, 3D renders into its own FBO) and screenshots render offscreen: shots core = ES = SFML baseline 358/358 after the fix; window, recreate, clipboard, key and B6 surface tests pass on build-sdl3, build-sdl3-hooks and build-sdl3-asan (the ASan run's only failures are the libX11 leak SFML has too) | The Windows package smoke gate (`tools/smoke_package.py` under Wine), which caught it: 3 of 3 runs pass after the fix | chore/sdl3-default |

### chore/remove-sfml

| Difference | Why nothing sees it | Pinned by | Branch |
|---|---|---|---|
| `mcrf_project` (locate): an engine whose backend has no Windows build (`null`, or a leftover build directory of the removed SFML backend) asking for a Windows package is refused with that reason; it used to be told `make windows MCRF_BACKEND=<backend>`, which the Makefile now rejects | Only a null or stale engine asks; an SDL3 engine finds its sibling as before | `tests/regression/issue_773_backend_sibling_test.py` | chore/remove-sfml |
| The Makefile refuses `MCRF_BACKEND` other than `sdl3` (the null backend is `make null`); CMake accepts `sdl3` or `null`. A build directory configured with `sfml` is reconfigured to sdl3 by the next `make <target>` (every target passes `-DMCRF_BACKEND=sdl3`) | No test configures another backend | `make` itself | chore/remove-sfml |
