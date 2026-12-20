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

## 3. Tests added

| File | What it pins | Branch |
|---|---|---|

### feat/shader-dialect

| File | What it pins | Branch |
|---|---|---|
| `tests/unit/shader_dialect_test.py` | the dialect compiles; `Shader.source` is the user's text; `mcrf_uv` orientation (y 1 at the top); compile-error lines are the user's; every old construct is a ValueError naming it, its line and its replacement; comments and longer identifiers are not | feat/shader-dialect |
| `tests/integration/shaders_guide_recipes_test.py` | every fence of docs/shaders.md runs and its claims hold by pixels | feat/shader-dialect |
| `tests/wasm/run_wasm_tests.py::shader_dialect` | on the web: two dialect shaders draw (tint, `mcrf_uv` ramp) and old constructs are refused by name | feat/shader-dialect |
