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
