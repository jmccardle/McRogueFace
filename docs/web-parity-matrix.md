# Desktop ↔ Web Parity Matrix

**Type:** living documentation (#391)

Desktop and web are one backend (`src/backend/sdl3/`) and one renderer (`src/render/`): the
same C++ for the window, events, drawing, shaders, text and audio. What differs is:

- **The GL.** OpenGL 3.3 core on the desktop (OpenGL ES 3.0 as a fallback, or with
  `MCRF_GL=es`); WebGL 2, which is OpenGL ES 3.0, on the web. The device uses only the common
  subset, and `make shots` holds the desktop's core and ES runs byte-identical.
- **SDL's platform drivers.** X11, Wayland or Windows on the desktop; Emscripten's on the web.
- **The browser.** One thread, one canvas, a preloaded file system, no processes.

A third, **null** backend (`src/backend/null/`, `make null`, #755) has no window,
rasterizer or audio device: anything that draws raises, so it is no parity target.

This matrix is the honest index into **what is actually tested** versus what is merely
claimed. The core rule (from #391): *a row marked ✅ with no test is a claim, not a fact.*
The **Test coverage** column cites a real test file, or says `triage: snippet_diff (date)`,
`unverified`, `manual only` or `n/a`. It never marks a row covered without a test to point at.

## How the web is checked

- **`make test-wasm`** (a gate): `tests/wasm/run_wasm_tests.py`, 30 checks on each web build
  (`build-playground/`, `build-wasm-game/`), and `tests/wasm/run_wasm_key_tests.py`, 13 checks
  of real key presses on the playground, in headless Chromium.
- **`tests/wasm/snippet_diff.py` / `make test-wasm-diff`** (**a triage tool, not a gate**): runs
  every snippet in a web build at the desktop shot's simulated time and sorts the result into
  `identical` / `match` (every channel within 1/255) / `small` (2-8) / `large` / `web-failed` /
  `skipped`. A "match" is accepted as the same picture; anything else is a lead to investigate.
  The desktop shots remain the only byte-exact oracle. Last run (2026-12-21, web playground
  against the desktop shots): 233 identical, 96 match, 9 small, 20 large (each with a
  demonstrated cause in the script's `KNOWN_LARGE`), 0 web-failed, 10 skipped.

---

## Matrix

| Feature | Desktop | Web | Test coverage | Notes / boundary rationale |
|---|---|---|---|---|
| **Audio** | ✅ WAV, OGG Vorbis, FLAC, MP3 | ✅ The same four | desktop: `tests/unit/audio_formats_test.py`, `sound_pitch_live_test.py`, `music_duration_position_test.py`; web: `run_wasm_tests.py::audio_decode` (the four formats load as `SoundBuffer`, `Sound` and `Music` with the file's rate, channels and length, and play/stop); what is heard: manual only | SDL_mixer 3's built-in decoders (stb_vorbis, dr_flac, dr_mp3), the same on every platform. An OGG with loop tags is refused as never-ending (#772). Nothing asserts what is heard. |
| **Input** (Key / MouseButton / modifiers) | ✅ Letter on the key | ✅ Letter on the key | ✅ `tests/unit/input_parity_test.py` (#389), `tests/integration/platform_key_table_x11_test.py` (desktop, every key from a real X keyboard); web: `run_wasm_key_tests.py` (13 checks), `run_wasm_tests.py::key_repeat` | A key is the SDL key code, the character it types in the active layout, through `Sdl3Keys.h` on both. Non-QWERTY layouts on the web are `unverified` (`docs/web-key-test-sheet.md` is the manual sheet). See [Input parity detail](#input-parity). |
| **Mouse wheel** (`on_scroll(pos, delta)`, #730) | ✅ Full | ⚠️ Same code | desktop: `tests/regression/issue_730_scroll_*_test.py`, `issue_548_horizontal_scroll_test.py` (injected); web: `unverified` | Both from `SDL_EVENT_MOUSE_WHEEL`: `delta` in notches as floats, `+y` up, `+x` right, one axis per event (a diagonal turn is two events). The wheel is not a `MouseButton`. |
| **Click routing and mouse capture** (hit-test, bubbling, return rule, per-kind opacity, #730/#590) | ✅ Full | ⚠️ Same code; a plain click verified, routing rules untested on web | desktop: `tests/regression/issue_730_click_bubble_test.py`, `issue_730_click_opacity_test.py`, `issue_730_capture_consumer_test.py`, `issue_730_grid_cell_path_test.py`, `issue_730_scene_pos_hit_test.py`, `issue_730_hover_*_test.py`, `tests/integration/input_guide_recipes_test.py` (injected); web: `tests/wasm/run_wasm_tests.py::widgets` (a real click presses a Button and focuses a text widget); the rest of pointer routing (bubbling, capture, hover, the wheel) `unverified` | The router (`src/InputRouter.cpp`, `PyScene`) and the event translation are shared code. On the web only the widgets check clicks drawables; bubbling, capture and opacity are unchecked there. Guide: [input.md](input.md). |
| **Key routing and drawable focus** (`scene.on_key` first, then `scene.focused` and its ancestors; `on_text`; click-to-focus; #730) | ✅ Full | ⚠️ Same code; scene `on_key` and click-to-focus typing verified, ancestor chain `unverified` | desktop: `tests/regression/issue_730_key_scene_first_test.py`, `issue_730_key_text_focus_test.py`, `issue_730_focus_click_test.py`, `issue_730_focus_state_test.py`, `issue_730_focus_terminal_test.py`, `tests/integration/cookbook_launcher_focus_test.py` (injected); web: `run_wasm_tests.py::cookbook_launcher` (real Enter/Escape through `scene.on_key`), `::widgets` (click-to-focus, then real keys and text reach the focused TextInput / TextArea), `run_wasm_key_tests.py::editor_keeps_its_keys` | On the web, keys are read from `#canvas`: it needs the focus, and the shells focus it on mousedown. No web check covers ancestors of the focused drawable or the text-of-a-consumed-key rule. |
| **Text entry** (`scene.on_text`, `automation.typeText`) (#495) | ✅ `SDL_EVENT_TEXT_INPUT` | ✅ `SDL_EVENT_TEXT_INPUT` | ✅ `tests/unit/scene_on_text_test.py` (delivery, UTF-8/astral code points, ordering, validation), `tests/integration/text_control_chars_test.py` (desktop, a real X keyboard); web: `run_wasm_key_tests.py` (`text_between_press_and_release`, `shift_text_and_modifier`, `control_keys_make_no_text`, ...) | One printable code point per call, as a UTF-8-decoded `str`; an event carrying several (an IME commit) is decoded code point by code point. No text for Backspace, Tab, Enter, Escape or Delete (they are keys, on `on_key`). SDL's X11 driver sends no text while Ctrl or Alt is held; the design of chords is #770. |
| **Modifier state** (`mcrfpy.keyboard.shift/ctrl/alt/system`) (#497) | ✅ From the key event | ✅ From the key event | ✅ `tests/regression/issue_497_keyboard_modifiers_from_events_test.py` (injected events); web: `run_wasm_key_tests.py::modifiers_follow_event`, `::focus_loss_clears_modifiers` | Reports the modifiers of the key event being handled, not a hardware poll, so it agrees with `on_key` under event lag and in headless tests. The value persists until the next key event and is cleared on focus loss. |
| **Dev-tool hotkeys** (`Window.console_key` / `explorer_key`) (#496, #730) | ✅ Configurable, default Grave / F4 | ✅ Same | ✅ `tests/regression/issue_496_dev_hotkeys_test.py` (windowed child); `tests/unit/devtools_console_test.py`; web: `run_wasm_key_tests.py::grave_and_f4_are_the_tools`, `::printable_hotkey_swallows_text`, `::shared_key_rejected` | `None` frees the key for the game; `mcrfpy.set_dev_console(False)` disables the tools and releases Grave/F4. Headless, the tools are off until `set_dev_console(True)`. |
| **Profiler hotkey** (`Window.profiler_key`) (#503) | ✅ Configurable, default F3 | ✅ Same | ✅ `tests/regression/issue_503_profiler_key_test.py` (property contract headless; hotkey behaviour in a windowed child process); web: `run_wasm_key_tests.py::f3_press_release_consistent`, `::profiler_key_none_releases_f3`, `::profiler_key_rebind` | `None` frees F3 for the game. Headless has no overlay, so F3 always reaches `on_key` there. Independent of `set_dev_console`. Shares the no-two-tools-on-one-key rule with `console_key` / `explorer_key`. |
| **Clipboard** (`mcrfpy.clipboard.get()` / `set()`, #592, #680) | ✅ System clipboard | ⚠️ Browser clipboard; `get()` sees outside text only after a paste into the canvas | desktop: `tests/integration/clipboard_system_test.py` (two processes, Xvfb clipboard), `tests/integration/platform_clipboard_x11_test.py`; headless: `tests/unit/clipboard_test.py`; web: `run_wasm_tests.py::clipboard_browser` (Chromium, clipboard permissions granted: `set()` and a TextArea Ctrl+A, Ctrl+C reach `navigator.clipboard`; text written there from outside is what `get()` returns in the `on_key` of the Ctrl+V that pastes it; a paste into another element of the page is not the game's). Firefox and Safari: `unverified` | Desktop: `SDL_SetClipboardText` / `SDL_GetClipboardText`. Web: SDL 3.4.22's Emscripten driver has no clipboard, so SDL keeps the text in a string inside the page, and the sdl3 backend joins that store to the browser's clipboard (`Sdl3Platform.cpp`, #680). `set()` stores the text and starts `navigator.clipboard.writeText()`; the engine runs input in the next frame, inside the page's transient user activation, so a copy from a key or click is allowed. The write settles later, so a refusal cannot be `set()`'s result: it is printed on stderr (`mcrfpy.clipboard: the browser refused ...`), every time, and the text stays in the page. A page with no `navigator.clipboard` (not a secure context: plain `http://` on a host other than localhost) warns once and keeps the text in the page. `get()` is synchronous and never calls `navigator.clipboard.readText()` (async, asks for permission): it returns the page's store, which a paste (Ctrl+V, Cmd+V, Shift+Insert) with the canvas focused fills from the DOM `paste` event before the frame that delivers the key, so a Ctrl+V handler reads the pasted text. Without a paste gesture, `get()` does not see text copied outside the page (a game's own paste button cannot read it). The canvas must have the focus for the paste to be the game's; SDL prevents the default action of Ctrl+key presses, so the backend leaves the paste chords' default (the `paste` event) alone. Headless (`--headless`) uses an in-process store that starts empty, so tests never touch a desktop clipboard. |
| **Window focus callbacks** (`window.on_focus` / `on_unfocus` / `focused`, #591, #815, #821) | ✅ SDL focus events | ✅ The canvas's focus (`#canvas` has the keys): a click on another page element is a focus loss | `tests/unit/window_focus_test.py` (injected events), `tests/regression/issue_815_focus_releases_held_keys_test.py`, `issue_821_focus_loss_release_focused_test.py`, `tests/integration/focus_loss_release_x11_test.py` (a real X focus change); web: `run_wasm_key_tests.py::focus_loss_releases_held_keys` (a real click on another element: held key RELEASED, `on_unfocus`, `focused` False; a click on the canvas: `on_focus`), `::focus_loss_release_sees_unfocused` (canvas blur and window blur: the release reads `focused` False) | Each callback takes no arguments and fires once per change of focus; a focus event that changes nothing calls nothing. Every key still held gets its RELEASED before `on_unfocus`, with `focused` already False (#821). Headless starts focused; `automation.loseFocus()` / `gainFocus()` inject the events. |
| **Frame pacing** (`Window.framerate_limit`, `Window.vsync`) | ✅ Both | ⚠️ `framerate_limit` paces; `vsync` is stored and has no effect | desktop: `tests/integration/framerate_limit_test.py`, `window_recreate_test.py`; web: `run_wasm_tests.py::framerate_limit` | The browser presents in step with the display, so a page has no swap interval to set. On the desktop a swap interval the driver refuses reads back False, with one warning. |
| **GL selection** | ✅ OpenGL 3.3 core, else OpenGL ES 3.0 (one warning); `MCRF_GL=core\|es` forces one | ✅ OpenGL ES 3.0 (WebGL 2) only; `MCRF_GL` may only be `es` | `make shots` (every snippet on core and on ES, byte-identical) | The device code is the ES 3.0 subset of GL 3.3 (`src/backend/sdl3/Sdl3GL.h`), so the desktop's ES run is the web's GL without a browser. |
| **Dynamic assets** (filesystem) | ✅ Filesystem | ⚠️ Preloaded only | `unverified` (build-time invariant) | All assets are bundled into the Emscripten virtual FS at build time via `--preload-file`; no runtime disk loading. Use absolute VFS paths (`/assets/…`, `/scripts/…`). Not a bug — a platform constraint. |
| **venv / pip / console scripts** (#505, #517) | ✅ `mcrogueface -m venv`, pip, console scripts | ❌ n/a by design | ✅ `tests/integration/venv_pip_end_to_end_test.py` (desktop only) | Packages are preloaded into the virtual filesystem at build time; there is no process to launch through a venv. See [python-environments.md](python-environments.md). |
| **Developer tools** (console, editor, scene explorer) (#730) | ✅ Native, on the engine overlay | ✅ Same code | ✅ `tests/unit/devtools_console_test.py`, `devtools_explorer_test.py`, `devtools_native_test.py` (hooks), `tests/integration/devtools_overlay_absence_test.py`, `devtools_launcher_test.py`; web: `run_wasm_tests.py::dev_console` | Built from the engine widgets ([devtools.md](devtools.md)). The shell.html REPL panel stays on web and runs through the same `PyExec` (`run_wasm_tests.py::repl_semantics`). |
| **Threading** | ✅ Full | ⚠️ Single-threaded | `unverified` | Browser JS execution is single-threaded; no pthreads in this build config. Game logic is single-threaded on both, so no divergence is *expected*, but nothing asserts it. |
| **Web build boots / Python runs / UI constructs / error recovery** | n/a (native) | ✅ Works | ✅ `tests/wasm/run_wasm_tests.py` (#239) | Headless-Chromium (Playwright) suite drives the real JS interop surface (`runPython`, `resetGame`, `getPythonState`, `clearPythonError`, `getPythonGlobalsCount`). Asserts eval, stdout capture, `import mcrfpy`, `Frame` construction, syntax/runtime-error recovery, global persistence, reset (and, #715, that a raising `game.py` makes the reset return 1, not 0). A page-level JS error fails the run even if every Python assertion passes. |
| **Default game (cookbook launcher, #720)** | ✅ Works | ✅ Works (keyboard and mouse; no quit hint) | ✅ `tests/wasm/run_wasm_tests.py::cookbook_launcher` (real Enter/Escape, then every entry); desktop `tests/integration/cookbook_launcher_test.py` | Recipes preload one file each from `tests/snippets/`. Entries that need a PTY or process are not listed. |
| **Shaders** (custom `mcrfpy.Shader`) | ✅ One dialect | ✅ One dialect | ✅ `tests/unit/shader_dialect_test.py`, `tests/integration/shaders_guide_recipes_test.py`; web: `run_wasm_tests.py::shader_dialect` (a tint and an `mcrf_uv` ramp by canvas pixels; old constructs refused), `::shader_pixels` (a user uniform, a sampled texture, a compile error naming the user's line) | One source on both: the engine dialect (`mcrf_texture`, `mcrf_uv`, `mcrf_color`, `mcrf_out`; [shaders.md](shaders.md)), the common subset of GLSL 3.30 and GLSL ES 3.00, fragment shaders only. Each context prepends its own prologue; old-dialect constructs are refused with a `ValueError`, never translated. A compile error is a `ValueError` with the GL log on both (the web build compiles with `-fexceptions`, #769). |
| **Render targets** (`cache_subtree`, `clip_children`, shader intermediates, grid chunks) | ✅ Full | ✅ Same device code | desktop: the snippet shots; web: `run_wasm_tests.py::layer_alpha_pixels`, `::screenshot_file`; triage: snippet_diff (2026-12-21): `010_frame_clip_children`, `108_cache_subtree`, `241_Frame` and the grid snippets at integer zoom identical or within 1/255 | A render target is stored bottom-up by GL and read and sampled top-left first, by the same device code on both. |
| **Pixel-perfect scaling** | ✅ Reference | ✅ Same device code | web: `run_wasm_tests.py::zoomed_resize`; triage: snippet_diff (2026-12-21): fractional zoom and scale (`027`, `082`, `258`, `271`, `406`) differ only in pixels whose texel seam passes through or near the pixel centre (rasterizer precision; 0.0003 more zoom makes 082 and 406 identical) | Every texture and target samples NEAREST (font glyph pages LINEAR) with clamp to edge, on both. The grid camera's blit origins are `int`-truncated in shared code (`UIGridView.cpp`). |
| **Grid layer offset** (`ColorLayer` / `TileLayer` / `TerminalLayer` `.offset`, #701) | ✅ Full | ✅ Same code | desktop: `tests/unit/grid_layer_offset_test.py` (pixels at integer and fractional offsets, zoom 2, camera rotation, the uncached fallback path, no chunk repaint); web: `unverified` | Shared code only (`GridLayer::visibleChunks` and the chunk composite position in `GridLayers.cpp` / `TerminalLayer.cpp`); no backend code. A fractional offset composites a chunk at a fractional pixel position, sampled NEAREST like fractional zoom (row above). |
| **Text rendering** (kerning + UTF-8) | ✅ Engine text (`src/render/text/`) | ✅ The same engine text | ✅ UTF-8: `tests/regression/issue_477_utf8_text_test.py` (desktop), `run_wasm_tests.py::utf8_text` (web); triage: snippet_diff (2026-12-21), the caption snippets identical or within 1/255 | Text is UTF-8 everywhere regardless of locale (#477); layout, kerning, glyph pages and bounds are the engine's port of SFML 2.6 `sf::Font`/`sf::Text`. A character the font lacks draws as its .notdef box. |
| **Caption baseline** (`Caption.baseline`, #478) | ✅ Baseline at the FreeType ascent | ✅ Same code | ✅ desktop pixels: `tests/regression/issue_478_caption_baseline_test.py`, `issue_478_em_top_reference_test.py`; web: `run_wasm_tests.py::text_baseline` | The ascent is FreeType's `face->size->metrics.ascender` after `FT_Set_Pixel_Sizes(face, 0, font_size)`. |
| **Arc** (`mcrfpy.Arc`) (#542) | ✅ Full | ✅ Full | ✅ `run_wasm_tests.py::arc_pixels` | Reads the real WebGL canvas (Playwright element screenshot of the composited frame) and asserts exact pixels on four 10 px arcs over mid-grey: a scene child, a white alpha-128 arc (alpha-blended value 178; additive would give 228), an arc inside a Frame at a non-zero position, and an arc with `rotation` 90 about its own centre. Anti-aliased edge pixels are not asserted. |
| **TerminalLayer** (libghostty-vt, #550) and `Texture.from_font` (#578) | ✅ Full | ✅ The layer works (same C++ against the static wasm libghostty-vt); no PTY, no processes, no threads | ✅ `run_wasm_tests.py::terminal_layer` (screen text, a DSR reply through `on_output`, key encoding, cell colours, transparent default background, from an atlas `Texture.from_font` built from a preloaded font); desktop: `tests/unit/terminal_layer*_test.py`, `tests/unit/texture_from_font_test.py`, `tests/regression/issue_57*_test.py`, `tests/integration/terminal_guide_recipes_test.py`, `tests/integration/terminal_pty_test.py` (Linux) | Experimental, not part of the 1.0 freeze. Beyond that one 6x2 scene, the web build is `unverified`: selection, scrollback, `resize()`, mouse reporting, larger atlases and bold/italic faces. On the web the "program" is Python in the page (snippet 512's shape) or bytes the embedder brings in (a WebSocket); fonts must be preloaded assets. Hosting an OS program on a PTY is desktop-only (below). Guide: [terminal.md](terminal.md). |
| **Widgets** (`Theme`, `Button`, `TextInput`, `TextArea`, `Panel`, `ScrollView`, `TreeView`, `TreeNode`, #730) | ✅ Full (experimental) | ⚠️ Button, TextInput, TextArea verified; the rest launched only | desktop: `tests/integration/widgets_guide_recipes_test.py`, `tests/unit/{theme,button,tooltip,textinput,textarea_log,textarea_edit,textarea_syntax,panel,scrollview,treenode,treeview,draggable,widget_icons}_test.py`; web: `run_wasm_tests.py::widgets` (a Button, a TextInput and a TextArea each draw inside their box, a real browser click presses the Button, a click then End / Ctrl+End and typed keys edit each text widget) and `::cookbook_launcher` (runs the `demo_native_widgets` entry for a few frames without raising). Panel, ScrollView, TreeView, tooltips, selection and the clipboard on the web: `unverified` | Experimental, not part of the 1.0 freeze. Text widgets and trees are a `TerminalLayer` in a `GridView` (the row above); labels are engine text. Copy, cut and paste use `mcrfpy.clipboard`, so on the web they use the browser's clipboard (Clipboard row; a TextArea's Ctrl+C and Ctrl+V: `run_wasm_tests.py::clipboard_browser`). Guide: [widgets.md](widgets.md). |
| **ParticleEmitter** (2D, #107) | ✅ First slice (experimental) | ⚠️ Same code | desktop: `tests/unit/particle_emitter_test.py` (counts, cap, expiry, burst, determinism, validation, pixels); web: `unverified` | Experimental. CPU simulation on the simulation clock (integer RNG plus float `+ - * /`); one triangle list per emitter. 3D (`Viewport3D`) emitters are not implemented. |
| **3D: `Viewport3D` rendering** (mesh layers, terrain, voxels, entities, billboards; lighting, fog, clip planes, vertex snap, dither) | ✅ Full (experimental) | ✅ Same code and shader source | desktop: `tests/unit/*3d*`, `*voxel*`, `billboard_test.py`, `viewport3d_test.py`, `model3d_test.py`, the 3D regression tests, `tests/integration/guide_3d_*`; web: `run_wasm_tests.py::viewport3d_pixels`; triage: snippet_diff `520`-`533`: the 2026-12-21 run found `520`-`531` identical or within 1/255, but for isolated edge and texel-seam pixels in 521, 524, 528, 530, 531 (rasterizer precision); `532`-`533` (bones, #799) have not yet been diffed on web | One shader source (`Shader3D.cpp`: `#version 330 core`, or `#version 300 es` on an ES context), VAOs; the FBO's texture is composited by the device with `Origin::BottomLeft`. Guide: [3D_SYSTEM_GUIDE.md](3D_SYSTEM_GUIDE.md). |
| **3D: glTF models** (`Model3D(path)`, skeletal animation) | ✅ `.glb` / `.gltf` from disk | ⚠️ Preloaded files only (as all assets) | desktop: `tests/unit/model3d_test.py`, `animated_model_test.py`, `sample_models_test.py`, `guide_3d_recipes_test.py` (524, pixels); web: triage only (snippet 524) | The loader ignores node transforms, materials and textures on both (guide section 6). |
| **Window styles** (`Window.borderless`, `transparent`, `always_on_top`, `skip_taskbar`, `focusable`, `pos`, `work_area`; `mcrfpy.capabilities`, #732) | ✅ Per platform: X11 needs a window manager for on-top / skip-taskbar and a compositing manager for transparency; native Wayland cannot place, raise above or refuse focus | ❌ Every request raises `RuntimeError` with `capabilities.why()` (the canvas belongs to the page) | desktop: `tests/unit/window_style_headless_test.py`, `tests/integration/window_style_x11_test.py`, `window_style_wm_test.py`, `windows_guide_recipes_test.py`; web: `unverified` | Getters report what the platform applied. Guide: [windows.md](windows.md). |
| **Multi-window** | ⚠️ #732 | ❌ One canvas | n/a | A browser tab hosts a single canvas and GL context. |
| **Free-threading** (no-GIL Python) | ⚠️ Planned (#336) | ❌ Impossible | n/a (desktop-only) | Requires a free-threaded CPython build and OS threads; the web build is single-threaded JS. |
| **numpy** (zero-copy buffers) | ⚠️ Planned (#337) | ❌ Out of scope | n/a (desktop-only) | numpy interop targets the native CPython extension ABI; not part of the web build. |

Legend: ✅ full/covered · ⚠️ partial/constrained/planned · ❌ absent or broken ·
`triage: snippet_diff (date)` = compared with the desktop shots by `tests/wasm/snippet_diff.py`
on that date, not gated · `unverified` = no test exists · `manual only` = validated by hand in
a browser, not automated · `n/a` = the surface does not exist on that platform.

---

## Input parity

`tests/unit/input_parity_test.py` (#389) locks the Python-facing input enums and checks, from
the source, the parts of the SDL translation a desktop run cannot reach the way the web does:

- **Enum values** — `mcrfpy.Key` has exactly 101 members in SFML 2.6's order (A=0…Z=25,
  Num0-9, Escape=36 … Pause=100, plus `UNKNOWN=-1`); `mcrfpy.MouseButton` has the 5 physical
  buttons (Left=0…XButton2=4) and nothing else: the wheel is `on_scroll(pos, delta)` (#730);
  `mcrfpy.InputState` is `PRESSED=0`/`RELEASED=1`/`REPEATED=2` (#549). `EngineTypes.h`'s
  static_asserts and `tests/integration/platform_key_table_x11_test.py` (every key from a real X
  keyboard) pin the same values.
- **Keys** — `Sdl3Keys.h` maps SDL key codes to `mcrf::Key`; anything else is `Key::Unknown`
  (-1), i.e. `mcrfpy.Key.UNKNOWN`, a delivered member, not a silent zero.
- **Mouse buttons** — `buttonFrom()` maps SDL's left, right, middle, X1 and X2 to the five
  buttons; an unknown SDL button is dropped, never made a LEFT click.
- **Modifiers (#497)** — key events carry shift, ctrl, alt and system from SDL's modifier state.
- **Text entry (#495)** — `SDL_EVENT_TEXT_INPUT` is decoded code point by code point;
  `GameEngine::dispatchText` drops C0/DEL/C1, which are keys.
- **IntEnum `__ne__` gotcha** — `!=` behaves for same-enum and cross-type (string) compares;
  int's inherited `__ne__` once broke string-name comparisons (#306).

---

## Desktop-only by design

These are not web gaps to be closed — they are platform boundaries:

- **Multi-window (#732)** — the web build renders into a single browser canvas backed by
  one WebGL context. Multiple OS-level windows have no browser analogue.
- **Free-threading (#336)** — no-GIL Python needs a free-threaded CPython build and real
  OS threads. The Emscripten build runs single-threaded on the browser's JS event loop.
- **numpy (#337)** — numpy binds against the native CPython C-extension ABI and is out of
  scope for the web build; it is a desktop-only (native-interpreter) capability.
- **Hosting an OS program in a `TerminalLayer` (#550)** — a PTY needs processes; the browser has
  none (and no `pty` module). The layer itself works on the web; its program is Python in the
  page or bytes from a connection the embedder supplies. (On Windows a PTY means ConPTY, through
  the embedder's own code: not provided, not tested.)

Marking these ❌ on web is correct and permanent; they carry `n/a` for test coverage
because there is no cross-platform behaviour to compare.

---

## Known web divergences (open work)

- **Alt/Ctrl chords and text** (#770): on Linux, SDL's X11 driver sends no text while Ctrl or
  Alt is held; the web and Windows are `unverified`. The design of chords is open.
- **Browser clipboard** (#680): `clipboard.get()` sees text copied outside the page only after
  the user pastes it into the canvas (`get()` is synchronous; reading the browser's clipboard is
  not). Firefox and Safari are `unverified`.
- **Keys need the canvas focused**: keys are read from `#canvas`; the shells focus it on
  mousedown, and a page that embeds the canvas must do the same.
- **Snippet diff**: the 9 `small` entries of the 2026-12-21 run (`131_combat_melee`,
  `194_ui_menu_3`, `277`-`282` (tutorial parts 7-11 and 13), `510_terminal_hello`; largest
  channel difference 2 or 3) have no demonstrated cause yet; every `large` one has its cause
  in `KNOWN_LARGE`.
- **Web shader and 3D pixels are triaged, not gated**, beyond the pixel checks
  `run_wasm_tests.py` makes (`shader_dialect`, `shader_pixels`, `viewport3d_pixels`,
  `arc_pixels`, `layer_alpha_pixels`).

The divergences between the old SFML desktop renderer and the SDL2 web layer, which #347
catalogued, went with both renderers; the catalogue is in the issue.

For rendering *performance*, the native profiling rig is a proxy (`docs/wasm-profiling.md`):
the C++ source is identical on desktop and web, so algorithmic cost transfers.

---

## How coverage is verified

**Input parity:**

```bash
./build/mcrogueface --headless --exec tests/unit/input_parity_test.py
```

Runs in the normal desktop test suite (`cd tests && python3 run_tests.py`).

**WASM smoke suite and key tests (a gate):**

```bash
source ~/emsdk/emsdk_env.sh
make test-wasm-setup   # one-time: Playwright venv in .venv-wasmtest/
make playground        # build build-playground/ if needed
make wasm-game         # build build-wasm-game/ if needed
make test-wasm         # serves each build + runs the headless-Chromium suite
```

Exit `0` = all passed, `1` = a test failed, `2` = harness/setup error. See
`tests/wasm/README.md`.

**Web-vs-desktop snippet diff (triage, not a gate):**

```bash
.venv-wasmtest/bin/python tests/wasm/snippet_diff.py \
    --build-dir build-playground --desktop-build build      # whole corpus, ~15 min
make test-wasm-diff [SNIPPETS="1 6 8"] [WASM_DIFF_BUILD=...] [WASM_DIFF_DESKTOP=...]
```

Categories and exit status are in `tests/wasm/README.md`.
