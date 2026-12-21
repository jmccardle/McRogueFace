# Desktop ↔ Web Parity Matrix

**Issue:** #391 · **Branch:** `feat/387-web-parity-sprint` · **Type:** living documentation

McRogueFace renders and runs through two swappable backends selected at compile time in
`src/Common.h`:

- **Desktop** — real **SFML 2.6** (desktop OpenGL, GLSL 1.20), plus the full C Python
  runtime and filesystem.
- **Web** — a hand-written **SDL2 + OpenGL ES 2 / WebGL** backend
  (`src/platform/SDL2Renderer.cpp`) that mimics the SFML API through type stubs in
  `src/platform/SDL2Types.h`, compiled with Emscripten to WebAssembly.

A third, **null** backend (`src/backend/null/`, `make null`, #755) has no window,
rasterizer or audio device: anything that draws raises, so it is no parity target. Game, UI, and binding code is written **once** against the SFML-shaped API,
so any place the web backend silently diverges from real SFML is a parity bug that only
surfaces when something is rendered and eye-balled in a browser.

This matrix is the honest index into **what is actually tested** versus what is merely
claimed. The core rule (from #391): *a row marked ✅ with no test is a claim, not a fact.*
The **Test coverage** column cites a real test file, or says `unverified`, `manual only`,
or `planned: #388`. It never marks a row covered without a test to point at.

---

## Matrix

| Feature | Desktop (SFML) | Web (SDL2/WebGL) | Test coverage | Notes / boundary rationale |
|---|---|---|---|---|
| **Audio** | ✅ Full | ✅ Full | desktop file loading (OGG, FLAC, MP3 through `Sound` and `Music`): `tests/unit/audio_formats_test.py`; web, SDL3 build (#731): `run_wasm_tests.py::audio_decode` (WAV, OGG, FLAC, MP3 load as `SoundBuffer`, `Sound` and `Music` with the file's rate, channels and length, and play/stop); what is heard: manual only | SDL3 build: SDL_mixer 3's built-in decoders, all four formats. Shim build: SDL2_mixer via `-sUSE_SDL_MIXER=2`; `SoundBuffer`/`Sound`/`Music` work. MP3 + procedural audio confirmed in-browser (Feb 2026), correcting the old "Stubbed on web" claim. Shim build: decodes WAV (resampled to 44100 Hz) and OGG, no FLAC or MP3, and a `Music` reports duration 0 (`audio_decode` prints this as a known shim gap). Nothing asserts what is heard on either backend. |
| **Input** (Key / MouseButton / modifiers) | ✅ Full | ✅ Full | ✅ `tests/unit/input_parity_test.py` (#389) + source audit | Enum inventory, integer values, contiguity, and IntEnum `__ne__` are asserted; SDL→SFML translation coverage is source-audited in the same file (every exposed key/button/modifier is mapped). See [Input parity detail](#input-parity-the-one-fully-covered-row). |
| **Mouse wheel** (`on_scroll(pos, delta)`, #730) | ✅ Full | ⚠️ Wired | desktop: `tests/regression/issue_730_scroll_*_test.py`, `issue_548_horizontal_scroll_test.py` (injected); web: `unverified` | `delta` is in notches as floats, `+y` up, `+x` right, one axis per event (a diagonal turn is two events on both backends). SFML gives float deltas; the SDL2 backend reads `SDL_MOUSEWHEEL`'s `preciseX`/`preciseY` (review S10), so a touchpad's fractions reach `on_scroll` on the web too, but nothing on the web asserts it. The wheel is not a `MouseButton`. |
| **Click routing and mouse capture** (hit-test, bubbling, return rule, per-kind opacity, #730/#590) | ✅ Full | ⚠️ Shared code; a plain click verified, routing rules untested on web | desktop: `tests/regression/issue_730_click_bubble_test.py`, `issue_730_click_opacity_test.py`, `issue_730_capture_consumer_test.py`, `issue_730_grid_cell_path_test.py`, `issue_730_scene_pos_hit_test.py`, `issue_730_hover_*_test.py`, `tests/integration/input_guide_recipes_test.py` (injected); web: `tests/wasm/run_wasm_tests.py::widgets` (a real click presses a Button and focuses a text widget); the rest of pointer routing (bubbling, capture, hover, the wheel) `unverified` | The router (`src/InputRouter.cpp`, `PyScene`) is backend-independent; only the SDL→SFML event translation differs, and the button half of it is source-audited by `input_parity_test.py`. On the web only the widgets check clicks drawables (each the topmost under the pointer); bubbling, capture and opacity are unchecked there. Guide: [input.md](input.md). |
| **Key routing and drawable focus** (`scene.on_key` first, then `scene.focused` and its ancestors; `on_text`; click-to-focus; #730) | ✅ Full | ⚠️ Shared code; scene `on_key` and click-to-focus typing verified, ancestor chain `unverified` | desktop: `tests/regression/issue_730_key_scene_first_test.py`, `issue_730_key_text_focus_test.py`, `issue_730_focus_click_test.py`, `issue_730_focus_state_test.py`, `issue_730_focus_terminal_test.py`, `tests/integration/cookbook_launcher_focus_test.py` (injected); web: `tests/wasm/run_wasm_tests.py::cookbook_launcher` (real Enter/Escape through `scene.on_key`), `::widgets` (click-to-focus, then real keys and text reach the focused TextInput / TextArea) | Routing is engine code shared by both backends (`GameEngine` key/text dispatch). On the web, real key events are proven to reach `scene.on_key` and be consumed (the launcher's Esc); the widgets check focuses a TextInput and a TextArea by clicking and types into them; no web check covers ancestors of the focused drawable or the text-of-a-consumed-key rule. |
| **Text entry** (`scene.on_text`, `automation.typeText`) (#495) | ✅ Full (`sf::Event::TextEntered`) | ✅ Full (`SDL_TEXTINPUT`) | ✅ `tests/unit/scene_on_text_test.py` (delivery, UTF-8/astral code points, ordering, validation) + `input_parity_test.py` source audit of the SDL translation | One printable code point per call, as a UTF-8-decoded `str`. SDL's `SDL_TEXTINPUT` carries a whole string (IME commit, compose result); the pump now decodes **every** code point and queues the rest (it used to take the first byte only). SFML reports control characters (Backspace, Tab, Enter, Escape, DEL) as text and SDL never does, so the engine drops them on both: they are keys, delivered to `on_key`. The web path itself is not run by CI; the translation is source-audited and the engine side is shared code the desktop test runs. |
| **Modifier state** (`mcrfpy.keyboard.shift/ctrl/alt/system`) (#497) | ✅ From the key event | ✅ From the key event (`KMOD_*`) | ✅ `tests/regression/issue_497_keyboard_modifiers_from_events_test.py` (injected events) + `input_parity_test.py` audit that SDL key events carry all four flags | Reports the modifiers of the key event being handled, not a hardware poll, so it agrees with `on_key` under event lag and in headless tests. The value persists until the next key event and is cleared on focus loss. A modifier key's *own* press/release carries whatever the backend reports for it (injected events: pressed counts, released does not). |
| **Dev-tool hotkeys** (`Window.console_key` / `explorer_key`) (#496, #730) | ✅ Configurable, default Grave / F4 | ✅ Same | ✅ `tests/regression/issue_496_dev_hotkeys_test.py` (windowed child); `tests/unit/devtools_console_test.py`; web: `run_wasm_key_tests.py::grave_and_f4_are_the_tools` | `None` frees the key for the game; `mcrfpy.set_dev_console(False)` disables the tools and releases Grave/F4. Headless, the tools are off until `set_dev_console(True)`. |
| **Profiler hotkey** (`Window.profiler_key`) (#503) | ✅ Configurable, default F3 | ⚠️ Configurable, default F3; same `GameEngine::filterDevInput` path, not run on web (SDL2 build not exercised) | ✅ `tests/regression/issue_503_profiler_key_test.py` (property contract headless; hotkey behaviour in a windowed child process) | `None` frees F3 for the game. Headless has no overlay, so F3 always reaches `on_key` there (it used to be swallowed). Independent of `set_dev_console`. Shares the no-two-tools-on-one-key rule with `console_key` / `explorer_key`. |
| **Clipboard** (`mcrfpy.clipboard.get()` / `set()`, #592) | ✅ System clipboard (`sf::Clipboard`) | ⚠️ Page-local only | desktop: `tests/integration/clipboard_system_test.py` (two processes, Xvfb clipboard); headless: `tests/unit/clipboard_test.py`; web: `unverified` | SDL 2.32's Emscripten driver has no clipboard, so `SDL_SetClipboardText` / `SDL_GetClipboardText` use a string held inside SDL: no browser clipboard, no permission prompt, nothing async. Text set on the web cannot be pasted into another tab or app, and text copied outside the page is not seen by `get()`. Headless (`--headless`) uses an in-process store that starts empty, so tests never touch a desktop clipboard. |
| **Window focus callbacks** (`window.on_focus` / `on_unfocus` / `focused`, #591) | ✅ `sf::Event::GainedFocus` / `LostFocus` | ✅ SDL2 translates `SDL_WINDOWEVENT_FOCUS_GAINED` / `FOCUS_LOST` to the same events | `tests/unit/window_focus_test.py` (injected events); web: `unverified` | Each callback takes no arguments and fires once per change of focus; a focus event that changes nothing calls nothing. Headless starts focused; `automation.loseFocus()` / `gainFocus()` inject the events. The web path is not run by CI. |
| **Dynamic assets** (filesystem) | ✅ Filesystem | ⚠️ Preloaded only | `unverified` (build-time invariant) | All assets are bundled into the Emscripten virtual FS at build time via `--preload-file`; no runtime disk loading. Use absolute VFS paths (`/assets/…`, `/scripts/…`). Not a bug — a platform constraint. |
| **venv / pip / console scripts** (#505, #517) | ✅ `mcrogueface -m venv`, pip, console scripts | ❌ n/a by design | ✅ `tests/integration/venv_pip_end_to_end_test.py` (desktop only) | Packages are preloaded into the virtual filesystem at build time; there is no process to launch through a venv. See [python-environments.md](python-environments.md). |
| **Developer tools** (console, editor, scene explorer) (#730) | ✅ Native, on the engine overlay | ✅ Same code | ✅ `tests/unit/devtools_console_test.py`, `devtools_explorer_test.py`, `devtools_native_test.py` (hooks), `tests/integration/devtools_overlay_absence_test.py`, `devtools_launcher_test.py`; web: `run_wasm_tests.py::dev_console` | Built from the engine widgets ([devtools.md](devtools.md)); Dear ImGui is gone. The shell.html REPL panel stays on web and runs through the same `PyExec` (`run_wasm_tests.py::repl_semantics`). |
| **Threading** | ✅ Full | ⚠️ Single-threaded | `unverified` | Browser JS execution is single-threaded; no pthreads in this build config. Game logic is single-threaded on both backends, so no divergence is *expected*, but nothing asserts it. |
| **Web build boots / Python runs / UI constructs / error recovery** | n/a (native) | ✅ Works | ✅ `tests/wasm/run_wasm_tests.py` (#239) | Headless-Chromium (Playwright) smoke suite drives the real JS interop surface (`runPython`, `resetGame`, `getPythonState`, `clearPythonError`, `getPythonGlobalsCount`). Asserts eval, stdout capture, `import mcrfpy`, `Frame` construction, syntax/runtime-error recovery, global persistence, reset (and, #715, that a raising `game.py` makes the reset return 1, not 0). A page-level JS error fails the run even if every Python assertion passes. |
| **Default game (cookbook launcher, #720)** | ✅ Works | ✅ Works (keyboard and mouse; no quit hint) | ✅ `tests/wasm/run_wasm_tests.py::cookbook_launcher` (real Enter/Escape, then every entry); desktop `tests/integration/cookbook_launcher_test.py` | Recipes preload one file each from `tests/snippets/`. Entries that need a PTY or process are not listed. Per-entry pixel parity with desktop is unverified. |
| **Shaders** (custom `mcrfpy.Shader`) | ✅ Full | ⚠️ One dialect (#731); a compile error is a `ValueError` (#769: the web build compiles with `-fexceptions`) | ✅ `run_wasm_tests.py::shader_dialect` (a tint and an `mcrf_uv` ramp by canvas pixels; old constructs refused) and `::shader_pixels` (a user uniform, a sampled texture, a compile error naming the user's line); the rest planned: #388 | **Was the headline gap (silent drop); #390 wired it.** `Sprite::draw`/`Shape::draw`/`VertexArray::draw` now read `states.shader` and pass the user program to `drawTriangles` as a `programOverride`. Since #731 desktop and web take one source, the engine dialect (`mcrf_texture`, `mcrf_uv`, `mcrf_color`, `mcrf_out`; [shaders.md](shaders.md)): each device prepends its own prologue, and old-dialect constructs are refused with a `ValueError` on both, never translated. Only a real-GL screenshot diff proves pixel correctness. See #347 §1a, done in #390, verified by #388. |
| **Shader GLSL dialect** (ES precision / version) | ✅ GLSL 1.20 | ⚠️ ES preamble injected (#390) | planned: #388 | `Shader::loadFromMemory` now prepends `#ifdef GL_ES\nprecision mediump float;\n#endif` when the fragment source declares no `precision`, so ES-valid shaders that omit it compile (validated in-browser: a `precision`-less fragment compiles green). Full desktop→ES translation (legacy `varying`/`attribute` rewriting) is still out of scope. See #347 §1b/§1c, done in #390. |
| **Shader types** (Vertex / Geometry) | ⚠️ Vertex only in theory | ❌ Fragment only (rejected loudly) | `manual` (#390) | Geometry shaders don't exist in GL ES 2 / WebGL 1. As of #390, web `loadFromMemory` **rejects** non-`Fragment` types with a clear `err()` message (surfaced to Python) instead of a silent `false`; a broken fragment now raises `ValueError` with the real GL InfoLog (validated in-browser). Python only ever constructs fragment shaders. See #347 §2a/§2b, done in #390. |
| **RenderTexture / FBO round-trip** | ✅ Hidden by SFML | ⚠️ Manual Y-flip | `tests/wasm/snippet_diff.py` (triage, not a gate; SDL3 web vs SDL3 desktop, 2026-12-21): `010_frame_clip_children`, `108_cache_subtree`, `241_Frame` and the grid snippets identical or within 1/255; a shader in the chain is still planned: #388 | Web `RenderTexture` wraps a bottom-up GL FBO (`flippedY_=true`, `SDL2Renderer.cpp:1217`); `Sprite::draw` inverts V to compensate (`:1887-1890`). Correct in the common case, but nested FBOs (grid chunk-cache → `cache_subtree` frame → shader intermediate) risk a 1-px vertical shift or full mirror. Needs a cross-backend diff of multi-level compositing. See #347 §3a, feeds #388/#390. |
| **Pixel-perfect scaling & text AA** | ✅ Reference | ⚠️ Likely-parity | `tests/wasm/snippet_diff.py` (triage, not a gate; SDL3 web vs SDL3 desktop, 2026-12-21): fractional zoom and scale (`027`, `082`, `258`, `271`, `406`) differ only in pixels whose texel seam passes through or near the pixel centre (rasterizer precision; 0.0003 more zoom makes 082 and 406 identical) | Texture filtering defaults match (`GL_NEAREST`, `setSmooth`→`GL_LINEAR`, `CLAMP_TO_EDGE`) so sprite AA should not drift (#347 §3b, low risk). Grid camera uses `int`-truncated blit origins in **shared** code (`UIGridView.cpp:288-289`), but fractional `zoom` × the FBO flip (above) can land a NEAREST-sampled half-pixel on either side of a texel edge. Verify grid output at non-integer zoom / fractional `center_camera`. See #347 §3c. |
| **Text rendering** (kerning + UTF-8) | ✅ engine text (`src/render/text/`, #755 S7): kerning, UTF-8 (#477) | ✅ the same engine text: UTF-8 ✅ (#477), kerning (#755 S7, pixel-unverified) | ✅ UTF-8: `tests/regression/issue_477_utf8_text_test.py` (desktop), `tests/wasm/run_wasm_tests.py::utf8_text` (web); kerning: `tests/wasm/snippet_diff.py` (triage, not a gate; SDL3 web vs SDL3 desktop, 2026-12-21), the caption snippets identical or within 1/255 | **UTF-8 (#477):** text is UTF-8 on every backend, regardless of locale. Before #477 *both* backends were wrong: SFML widened each byte to a code point through the C++ locale (`"╔"` drew as `â•”`), and the SDL2 loops iterated bytes. Now `src/Utf8.h` is the one conversion point (`from_utf8`/`to_utf8` at the SFML boundary, `utf8::next_codepoint` in the SDL2 glyph loops), SDL2 loads non-ASCII glyphs on demand, and a character the font lacks draws as its .notdef box on both backends. **Kerning (#755 S7):** both backends now lay text out with the engine's own text (`src/render/text/`, a port of SFML 2.6 `sf::Font`/`sf::Text`), so the web has the desktop's kerning, glyph pages and bounds; the shim's from-scratch atlas renderer (raw `xadvance`, no kerning) is no longer used for drawn text. Not yet compared pixel for pixel on the web. See #347 §3d, feeds #390. |
| **Caption baseline** (`Caption.baseline`, #478) | ✅ `sf::Text` baseline at `font_size`, corrected by a text-local shift; ascent from FreeType on the font file | ✅ SDL2 Text baseline at the atlas ascent, corrected by the same shift; ascent from the same FreeType face | ✅ desktop pixels: `tests/regression/issue_478_caption_baseline_test.py`, `issue_478_em_top_reference_test.py`; web layout: `tests/wasm/run_wasm_tests.py::text_baseline` (bounds, not pixels: #388) | Both backends read the ascent as FreeType's `face->size->metrics.ascender` after `FT_Set_Pixel_Sizes(face, 0, font_size)`. Before #478 they *disagreed*: desktop put the baseline at `pos.y + font_size`, web at `pos.y + ascent`. Bounds still differ in kind: desktop reports ink bounds, web the line box. |
| **Arc** (`mcrfpy.Arc`, via `RenderTarget::draw(const Vertex*, ...)` with `TriangleStrip`) (#542) | ✅ `sf::VertexArray` triangle strip | ✅ Draws since #539 (was an empty stub: arcs were invisible on web before) | ✅ `tests/wasm/run_wasm_tests.py::arc_pixels` (#542), triangle-strip path only; the `Triangles` and `TriangleFan` paths of that function are **not** covered | Reads the real WebGL canvas (Playwright element screenshot of the composited frame, so no `preserveDrawingBuffer` needed) and asserts exact pixels on four 10 px arcs over mid-grey: a scene child, a white alpha-128 arc (alpha-blended value 178 derived from the blend equation; additive would give 228), an arc inside a Frame at a non-zero position, and an arc with `rotation` 90 about its own centre. Per arc: colour along the band and just inside both ends; background 7 px inside and outside the band edges (on diagonals and axes, so an offset or a thickness change fails) and at the centre; background 5 degrees before the start and past the end. Anti-aliased edge pixels are not asserted. Python-side mutations (thickness, centre offset, angles, frame position, rotation, alpha) and stubbing the vertex draw out each fail it. The test sizes the viewport to 1024x768 because the engine letterboxes its scene into the canvas. **Manual, not automated:** a by-eye look at the capture, and the same checks passing on the desktop build for the same scene. |
| **TerminalLayer** (libghostty-vt, #550) and `Texture.from_font` (#578) | ✅ Full | ✅ The layer works (same C++ against the static wasm libghostty-vt); no PTY, no processes, no threads | ✅ `tests/wasm/run_wasm_tests.py::terminal_layer` (screen text, a DSR reply through `on_output`, key encoding, cell colours, transparent default background, from an atlas `Texture.from_font` built from a preloaded font); desktop: `tests/unit/terminal_layer*_test.py`, `tests/unit/texture_from_font_test.py`, `tests/regression/issue_57*_test.py`, `tests/integration/terminal_guide_recipes_test.py`, `tests/integration/terminal_pty_test.py` (Linux) | Experimental, not part of the 1.0 freeze. Beyond that one 6x2 scene, the web build is `unverified`: selection, scrollback, `resize()`, mouse reporting, larger atlases and bold/italic faces. On the web the "program" is Python in the page (snippet 512's shape) or bytes the embedder brings in (a WebSocket); fonts must be preloaded assets. Hosting an OS program on a PTY is desktop-only (below). Guide: [terminal.md](terminal.md). |
| **Widgets** (`Theme`, `Button`, `TextInput`, `TextArea`, `Panel`, `ScrollView`, `TreeView`, `TreeNode`, #730) | ✅ Full (experimental) | ⚠️ Button, TextInput, TextArea verified; the rest launched only | desktop: `tests/integration/widgets_guide_recipes_test.py` (every guide recipe, driven by injected input, pixels from screenshots), `tests/unit/{theme,button,tooltip,textinput,textarea_log,textarea_edit,textarea_syntax,panel,scrollview,treenode,treeview,draggable,widget_icons}_test.py`; web: `tests/wasm/run_wasm_tests.py::widgets` (one scene: a Button, a TextInput and a TextArea each draw inside their box, a real browser click presses the Button, a click then End / Ctrl+End and typed keys edit each text widget) and `::cookbook_launcher` (runs the `demo_native_widgets` entry for a few frames without raising; no pixels or input). Panel, ScrollView, TreeView, tooltips, selection and the clipboard on the web: `unverified` | Experimental, not part of the 1.0 freeze. Pure engine code over drawables the web backend already draws: text widgets and trees are a `TerminalLayer` in a `GridView` (the row above), labels are engine text (`TextLayout`, #755 S7), the same on both backends. Text widgets and trees build a font atlas when they are made, which on desktop needs a display (#451); on the web the atlas comes from the preloaded engine font. Copy, cut and paste use `mcrfpy.clipboard`, so on the web they are page-local (Clipboard row). Tooltips time on the engine clock, not wall time. Guide: [widgets.md](widgets.md). |
| **ParticleEmitter** (2D, #107) | ✅ First slice (experimental) | ⚠️ Unverified. Uses only what the SDL2 backend already implements: one `sf::Triangles` vertex array per emitter and `BlendAlpha` / `BlendAdd`; the simulation is integer RNG plus float `+ - * /`, so it should match desktop bit for bit | desktop only: `tests/unit/particle_emitter_test.py` (counts, cap, expiry, burst, determinism, validation, pixels); `tests/demo/standalone/particle_emitter_demo.py`. Web: `unverified` | Experimental, not part of the 1.0 freeze. CPU simulation on the simulation clock; no GPU path. 3D (`Viewport3D`) emitters are not implemented. |
| **3D: `Viewport3D` rendering** (mesh layers, terrain, voxels, entities, billboards; lighting, fog, clip planes, vertex snap, dither) | ✅ GLSL 1.50 core shaders (`Shader3D.cpp`); FBO rendered straight into the blit texture (#612) | ⚠️ Same C++ with the GLSL ES 2 variants in `Shader3D.cpp` (`#ifdef __EMSCRIPTEN__`) and an SDL2-specific blit flip (`setFlippedY`, `Viewport3D.cpp`) | desktop: `tests/unit/*3d*`, `*voxel*`, `billboard_test.py`, `viewport3d_test.py`, `model3d_test.py`, the 3D regression tests `tests/regression/issue_{582,585,606,608,612,614,616}_*`, `tests/integration/guide_3d_*`; web: `unverified` | Experimental, not part of the 1.0 freeze. The 2026-12 Viewport3D batch (lighting #586, colours and billboard opacity #614, clip planes #615, the debug cube's removal #616, GPU-resident blit #612, entity pitch/roll) was built and tested on desktop only. No web run has checked that the ES shaders compile with the new uniforms, that the FBO-to-texture path and its flip are right on WebGL, or any pixel. Guide: [3D_SYSTEM_GUIDE.md](3D_SYSTEM_GUIDE.md). |
| **3D: screenshots** (`automation.screenshot()` of a `Viewport3D`, #585/#606) | ✅ Headless and windowed | `unverified` | desktop: `tests/regression/issue_585_*`, `issue_606_*`; web: `tests/wasm/snippet_diff.py` (triage, not a gate; SDL3 web vs SDL3 desktop, 2026-12-21): `520`-`531` identical or within 1/255, but for isolated edge and texel-seam pixels in 521, 524, 528, 530, 531 (rasterizer precision) | Web screenshots are not part of the WASM smoke suite for any drawable (#388 is the planned diff harness). |
| **3D: glTF models** (`Model3D(path)`, skeletal animation) | ✅ `.glb` / `.gltf` from disk | ⚠️ Preloaded files only (as all assets) | desktop: `tests/unit/model3d_test.py`, `animated_model_test.py`, `sample_models_test.py`, `guide_3d_recipes_test.py` (524, pixels), on the tracked `assets/models/*.glb`; web: `unverified` | The loader ignores node transforms, materials and textures on both backends (guide section 6). |
| **Multi-window** | ⚠️ Planned (#62) | ❌ Impossible | n/a (desktop-only) | A browser tab hosts a single canvas/GL context; multiple OS windows are not a web concept. Desktop-only by design. |
| **Free-threading** (no-GIL Python) | ⚠️ Planned (#336) | ❌ Impossible | n/a (desktop-only) | Requires a free-threaded CPython build and OS threads; the web build is single-threaded JS. Desktop-only by design. |
| **numpy** (zero-copy buffers) | ⚠️ Planned (#337) | ❌ Out of scope | n/a (desktop-only) | numpy interop targets the native CPython extension ABI; not part of the web build. Desktop-only / out of scope. |

Legend: ✅ full/covered · ⚠️ partial/constrained/planned · ❌ absent or broken ·
`planned: #388` = a screenshot diff is what would prove it, and #388 is not landed yet ·
`unverified` = no test exists · `manual only` = validated by hand in a browser, not
automated · `n/a` = the surface does not exist on that backend.

---

## Input parity — the one fully-covered row

`tests/unit/input_parity_test.py` (#389) is the only row backed by an executable
cross-backend assertion. It proves, from the running desktop/headless build:

- **Enum inventory parity** — `mcrfpy.Key` has exactly the 101 SFML-ordered members
  (A=0…Z=25, Num0-9, Escape=36 … Pause=100, plus `UNKNOWN=-1`); `mcrfpy.MouseButton`
  has the 5 physical buttons (Left=0…XButton2=4) and nothing else: the wheel is
  `on_scroll(pos, delta)` (#730); `mcrfpy.InputState` is `PRESSED=0`/`RELEASED=1`/`REPEATED=2` (#549).
- **Value uniqueness & contiguity** — real key values are unique and contiguous
  `0..KeyCount-1`, `UNKNOWN` is the only negative. This contiguous range is exactly what
  the SDL stub `enum Key` and `sdlScancodeToSfKey()` enumerate, so every value has an SDL
  source mapping.
- **IntEnum `__ne__` gotcha** — `!=` behaves for same-enum and cross-type (string)
  compares; int's inherited `__ne__` previously broke string-name comparisons (#306).

The same file records the **source audit** (verified 2026-07-19) proving the SDL→SFML
translation is complete: `sdlScancodeToSfKey()` / `sfKeyToSdlScancode()`
(`SDL2Renderer.cpp:825-1042`) map every exposed key in both directions;
`sdlButtonToSfButton()` (`:1044-1052`) maps all 5 buttons; modifiers (`:783-786`) carry
all four flags. It also flags two non-blocking follow-ups for #390: a dead
`SDL_SCANCODE_TO_SF_KEY[]` placeholder array and a `sdlButtonToSfButton` default that
fabricates a `LEFT` click for unknown ids (Fail-Early violation). The third,
the `SDL_TEXTINPUT` single-byte UTF-8 truncation, was fixed in #495 and is now guarded by
`test_text_entry_audit`.

---

## Desktop-only by design

These are not web gaps to be closed — they are platform boundaries:

- **Multi-window (#62)** — the web build renders into a single browser canvas backed by
  one WebGL context. Multiple OS-level windows have no browser analogue. This stays a
  desktop-only feature.
- **Free-threading (#336)** — no-GIL Python needs a free-threaded CPython build and real
  OS threads. The Emscripten build runs single-threaded on the browser's JS event loop.
- **numpy (#337)** — numpy binds against the native CPython C-extension ABI and is out of
  scope for the web build; it is a desktop-only (native-interpreter) capability.
- **Hosting an OS program in a `TerminalLayer` (#550)** — a PTY needs processes; the browser has
  none (and no `pty` module). The layer itself works on the web; its program is Python in the
  page or bytes from a connection the embedder supplies. (On Windows a PTY means ConPTY, through
  the embedder's own code: not provided, not tested.)

Marking these ❌ on web is correct and permanent; they carry `n/a` for test coverage
because there is no cross-backend behaviour to compare.

---

## Known web divergences (open work)

The rendering rows above are the substance of the parity risk. They trace to two issues:

- **#347 — Renderer parity investigation** (`docs/renderer-parity-investigation.md`): the
  authoritative, source-cited catalog of every divergence. Headline findings: custom
  shaders silently dropped (§1a), no ES `precision` guard (§1b), FBO Y-flip round-trip
  risk (§3a), grid integer-truncation × fractional zoom (§3c), and text with no kerning /
  byte-wise UTF-8 (§3d). §4 establishes that **headless CI cannot observe any of §1–§3** —
  shader construction raises under `--headless` — so these can only be regression-guarded
  by rendering on real GL/WebGL contexts and diffing images.
- **#390 — SDL hardening**: the code fixes / fail-early guards that follow from #347.
  **Landed:** custom-program draw path (`states.shader` → `drawTriangles` programOverride,
  replacing the silent drop); `#ifdef GL_ES` precision-preamble injection; loud rejection of
  unsupported shader types with the real GL InfoLog surfaced to Python; built-in shader
  compile failure is now fatal (no blank-canvas limp-on); `SDL_TEXTINPUT` full-UTF-8
  codepoint decode + `sdlButtonToSfButton` Fail-Early sentinel (no fabricated LEFT clicks).
  **Still open:** SDL2 text kerning + codepoint-wise glyph iteration; nested-FBO Y-flip
  audit; full desktop→ES GLSL translation. Pixel correctness of the now-wired shader path is
  verified only once #388 lands.

Also open: browser clipboard bridging (`navigator.clipboard`, DOM paste events) is not
implemented, so `mcrfpy.clipboard` is page-local on the web (#592).

The validator for all of these is **#388 — the cross-backend screenshot-diff harness**,
which is **planned, not landed**. Until it lands, every rendering row's coverage is
`planned: #388` (or `unverified`), never ✅. For rendering *performance* specifically, the
native profiling rig is a proxy (`docs/wasm-profiling.md`): the C++ source is identical on
both backends, so algorithmic cost transfers — but pixel *correctness* does not, and only
#388 can prove it.

---

## How coverage is verified

The three real (or planned) entry points behind this matrix:

**Input parity (landed):**

```bash
./build/mcrogueface --headless --exec tests/unit/input_parity_test.py
```

Runs in the normal desktop test suite (`cd tests && python3 run_tests.py`).

**WASM boot / interop smoke suite (landed):**

```bash
source ~/emsdk/emsdk_env.sh
make test-wasm-setup   # one-time: Playwright venv in .venv-wasmtest/
make playground        # build build-playground/ if needed
make test-wasm         # serves the build + runs the headless-Chromium suite
```

Exit `0` = all passed, `1` = a test failed, `2` = harness/setup error. See
`tests/wasm/README.md`.

**Cross-backend screenshot diff (planned — #388):**

The only mechanism that can prove the shader, RenderTexture, pixel-scaling, and text rows.
It renders the same scene on desktop-SFML and web-SDL2 real contexts and diffs the images.
Not yet implemented — do not mark any rendering row ✅ until it lands and the specific
scene (shadered frame, nested-FBO grid at fractional zoom, kerning/UTF-8 text block) is
diffed green.
