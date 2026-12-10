# McRogueFace 0.5.0 — release notes

> Changes since the `0.4.0` tag.

0.5.0 is mostly a 3D release: `Viewport3D` and its classes are now testable, capturable, and
written as the 2D API plus one axis. It also brings a new engine font (McRogueFace Mono, with all of
code page 437), mouse capture, window focus callbacks, a clipboard, one shader alpha contract, and
fixes to the command line. 3D (`Viewport3D`, `Entity3D`, `Model3D`, voxels) is still
**experimental** and not covered by the 1.0 freeze, so its API changed a lot. Those changes are listed
in their own table below.

## Breaking changes and upgrade notes

| Change | What to do |
|---|---|
| **The engine font is McRogueFace Mono; `assets/JetbrainsMono.ttf` is gone** (#600, #648). The bundled font is `assets/McRogueFaceMono-Regular.ttf`, a renamed subset of JuliaMono v0.63.2 (OFL, licence shipped beside it) that covers all of code page 437. The engine finds it next to the executable, not in the working directory. `mcrfpy.default_font` and a `Caption` with no font raise `OSError` naming the path when it cannot be loaded (it used to return a dead font, and `Caption` then failed with "the font has no ascent"). Text metrics changed with the font: lines are a little shorter, and a `Texture.from_font` cell can be a different size. | A game that loads `mcrfpy.Font("assets/JetbrainsMono.ttf")` by name now raises `OSError`. Use `mcrfpy.default_font`, or load `assets/McRogueFaceMono-Regular.ttf`. For a project made before 0.5.0, run `mcrf_project init` again: it copies the font and its licence into the project. `mcrf_project dist` now refuses to package a project that lacks them. Re-check pixel references and layouts that depend on text size. |
| **Shaders: premultiplied colour in and out, `gl_Color = (o, o, o, o)`** (#563). A user shader samples premultiplied colour, receives the drawable's opacity as `gl_Color = (o, o, o, o)`, and must return premultiplied colour, which is composited once. This applies to Frame, Sprite, Caption and Grid. Before, translucent content got its alpha applied twice, and opacity was applied both inside the texture and on the composite. | Multiply your shader's result by `gl_Color` (`gl_FragColor = c * gl_Color;`). A shader that ignores `gl_Color` no longer has opacity applied for it. A shader that scales only `c.a` now turns additive, so fade all four channels instead. The `mcrfpy.Shader` docstring and the cookbook shaders show the pattern. |
| **Opacity reaches what it used to miss** (#563). An uncached `Frame` with `opacity < 1` now fades its children as a group, as a `cache_subtree` / `clip_children` frame already did: overlapping children fade as one image, and nested opacity multiplies. A **GridView's `opacity`** is now applied. It was ignored before, with or without a shader. | Scenes that set opacity on a plain Frame or on a Grid now look faded where they did not before. To keep the old look, set opacity on the frame's children, not on the frame, or set the Grid's opacity back to 1. |
| **Mouse capture** (#590). A press that a drawable's `on_click` takes (the property, a subclass method, or a grid's cells) captures the mouse for that drawable until every button it took is released. During capture, every press and release goes to that drawable's `on_click`, wherever it happens, and every motion goes to its `on_move`. Other drawables still get their hover callbacks; the wheel is not captured. A release the window never received is delivered at the next press of that button or when the window loses focus. `mcrfpy.mouse.capture` reports the holder (read-only). | Drag handlers now get their release even outside the drawable, so the "release outside, never completes" workarounds can go. An `on_click` that expected only events over its own bounds must check the position itself. While a button is held on one drawable, a click on another one goes to the holder. |
| **Grid layers no longer keep their grid alive** (#651). A layer's wrapper holds its `grid` weakly, as an entity does (#437). While a grid holds a layer, the grid keeps the layer's Python wrapper alive. Dropping every reference to a grid frees it even while you still hold one of its layers, and that layer's `.grid` becomes `None`. This removes an uncollectable cycle: a `TerminalLayer` whose `on_output` refers back to it. | Keep a reference to the Grid (or the GridData) for as long as you need it, not only to its layers. |
| **Automation and `mcrfpy.mouse.pos` use game coordinates** (#601). Windowed, injected `click` / `mouseDown` / `mouseUp` / `scroll` events land where they are sent. Before, they landed under the hardware cursor (the window centre under Xvfb). `mcrfpy.mouse.pos` and `automation.position()` report the pointer from the last mouse event in game coordinates, also when `Window.game_resolution` differs from the window size. They are `(0, 0)` before the first mouse event, and they no longer poll the hardware. Shader `mouse` uniforms follow the same pointer. | Code that read `mouse.pos` as window pixels, or expected it to update without a mouse event, should treat it as game coordinates from the event stream. |
| **A headless script that returns ends the run** (#677). `mcrogueface --headless script.py` (or `--exec`) that falls off the end without `sys.exit()` now exits 0 when nothing is pending, as `python` does. It used to hang (script form) or exit 1 (`--exec`, #350). It exits 1, naming them, if timers or animations are still pending. Running non-daemon threads are joined first, and one of them may drive `step()`. | Tests that relied on "no `sys.exit()` means failure" must exit 1 themselves. To keep a headless game loop running, pass `--run-forever`. |
| **`--exec` cannot be combined with a script argument** (#676). `mcrogueface --exec a.py b.py` made `b.py` the main script and silently skipped `a.py`. It now exits 1 with a message, and neither script runs. `--` ends the option list where the parser meets it. | Give each script its own `--exec` (`--exec a.py --exec b.py`). `--attach` (#604) will replace this. |
| **Bounds for Circle, Arc, Line and Caption** (#668, #689). `global_bounds` is `bounds` moved by the parent chain, so the two agree when there is no parent. Before, `global_bounds` re-anchored the box at the position, which is the centre for Circle and Arc, the midpoint for Line, and before the first glyph's bearing for Caption. A **Line's bounds include its thickness**, so an axis-aligned line has a height. Hover now tests these bounds too. | Code that used `global_bounds` as "the box starting at `pos`" for these four types should read it as the drawn box. Aligning a Line now places the drawn edge, not the centreline, at the margin. |
| **`Texture(path, 0, 0)` raises `ValueError`** (#690). Every way of making a texture from a sprite size needs at least 1x1 and no more than the image size. Before, a 0 size killed the process with a division by zero; the docstring said 0 meant the whole image. | Pass the image's size for a single-sprite texture. |

### 3D (experimental) API changes

| Change | What to do |
|---|---|
| **Angles are degrees** (#657). `Viewport3D.orbit_camera(angle)` and `Billboard.theta` / `phi` take degrees, like `Entity3D.rotation`. `orbit_camera` orbits the current target and stays behind a heading, as `follow()` does. | Convert radians with `math.degrees()`. |
| **Mesh layers are objects** (#645). `vp.add_layer(name, z_index=0)` returns a `mcrfpy.MeshLayer` (get-or-create; an explicit `z_index` moves an existing layer). `MeshLayer(name=, z_index=, viewport=)` can be built standalone and attached with `vp.add_layer(layer)`. `vp.layer(name)`, `vp.layers` (sorted by `z_index`) and `vp.remove_layer(name_or_layer)` work as on Grid. `get_layer`, `layer_count`, and the dict with a raw `layer_ptr` are gone. | Replace `vp.get_layer(name)` with `vp.layer(name)`, and `vp.layer_count` with `len(vp.layers)`. Use the returned object's attributes and methods instead of dict keys. |
| **`add_mesh` returns a `MeshInstance`** (#620), not an int. The handle has writable `pos`, `rotation`, `pitch`, `roll`, `scale`, `color`, `visible`, and `remove()`. The id is stable. A removed or cleared instance raises `ValueError`. | Keep the handle to move, recolour, hide or remove the mesh later. |
| **Entity3D walks and skeletal animation run on the simulation clock** (#634, #635). They advance with timers and animations, every frame and every `step()`, whether the viewport is drawn or not. A screenshot no longer advances them. `Entity3D.move_speed` is seconds per one-cell step (default 0.2, the old fixed 5 cells/s). `follow_path(path)` **replaces** the queued steps; `follow_path(path, append=True)` queues behind them. `follow_path` checks every step against the viewport's grid. | In headless tests, call `mcrfpy.step()` to move entities; drawing no longer moves them. Code that called `follow_path` repeatedly to extend a walk must pass `append=True`. |
| **Navigation has Grid's signatures** (#659, #636). `Viewport3D.find_path` returns an `AStarPath` or `None`, not a list. `compute_fov(pos, radius=0, light_walls=True, algorithm=FOV.BASIC)` returns `None` (read it back with `is_in_fov`), not a list, and its default radius is now 0. `get_dijkstra_map` is new. A cell `(x, z)` is read as `(x, y)`. Paths and maps honour `VoxelPoint.cost`, `set_slope_cost` and material `path_cost`; cost 0 is impassable. Costs must be 0 or in `[0.01, 1e6]`. | Iterate the `AStarPath` (or `list(path)`). Replace the visible-list return with `is_in_fov((x, z))`. `Entity3D.path_to` still returns a list. |
| **Voxel nav projection** (#637, #670). A column blocks sight only where an opaque voxel is at eye level, not because it has a floor. A column's floor is its highest standing surface at or below a reference: a roof is no longer the floor of the room under it. `VoxelGrid.project_column` and `Viewport3D.project_voxel_to_nav` take `reference=` to pick a storey. | Re-check FOV and walkability in voxel maps. Pass `reference=` for multi-storey levels. |
| **Fail-early refusals** (#625, #638, #609, #607, #582). `apply_threshold` / `apply_heightmap` raise `ValueError` on a size mismatch for a grid that already has a size (a 0x0 grid still takes the map's size). `apply_terrain_colors` raises on a wrong-sized map or a layer with no terrain, and `build_terrain` raises on a heightmap under 2x2. Zero, negative or non-finite scale, non-finite positions or angles, `fov` outside (0, 180), `near_clip >= far_clip`, and an out-of-range `Billboard.sprite_index` raise. | Size the grid first, or copy the map into a correctly sized one with `copy_from(..., pos=)`. |
| **A Viewport3D draws only what was put in it** (#616). The built-in spinning debug cube is gone; an empty viewport is `bg_color`. **`Entity3D`'s default colour is white** (it was orange), because `color` now tints the model (#614). | Remove `add_layer("empty")` workarounds. Set `color` if you relied on the orange placeholder. |
| `EntityCollection3D.pop()` no longer takes its index by keyword, as in 2D (#658). `Entity3D(viewport=vp)` now attaches the entity (#647); it used to be ignored. | Pass the index positionally. Drop a separate `vp.entities.append(e)` after `viewport=`. |

## New: 3D

The guide is [docs/3D_SYSTEM_GUIDE.md](3D_SYSTEM_GUIDE.md), rewritten against the live API. Its code
is snippets 520-530, checked against the guide character for character and run by the suite.
[docs/2d-3d-parity.md](2d-3d-parity.md) is the matrix of where 3D matches 2D and where it does not yet.

- **Capture and headless** (#585, #606, #583): `automation.screenshot()` and `--screenshot` include
  3D, headless and windowed, and the two produce identical bytes. GL starts on first need. The
  viewport draws its framebuffer texture directly, with no per-frame CPU readback (#612). The web
  build draws 3D in WebGL; a browser pixel test checks it.
- **Camera and light**: `near_clip` / `far_clip` (#607); `light_dir`, `light_color`,
  `ambient_color` (#586); `enable_fog` and `enable_affine` now do what they say;
  `screen_to_world` returns `None` only on a miss (#642).
- **Transforms**: pitch and roll on `Entity3D`, `VoxelGrid` and `add_mesh` (#610). `add_mesh` takes
  `color=` and per-axis `scale=` (#609). `Entity3D.children` / `parent` / `to_world` form a transform
  hierarchy, and culling uses each entity's own world bounds (#653, #628).
- **Models from code**: `Model3D.from_mesh(vertices, faces, ...)` (#621), `Model3D.cylinder` /
  `cone` (#622), `Model3D.texture` (#652), and unlit faces with `Entity3D.unlit` (#654).
- **Mesh layers**: `MeshLayer.texture`, `sprite_sheet_layout`, `apply_texture_ranges` and
  `place_blocking_auto` (#671, in part).
- **Navigation**: Grid's pathfinding, Dijkstra and FOV, with costs (#659, #636). One test body runs
  against a Grid and a Viewport3D and checks they give identical answers.
- **Collections**: `viewport.entities` and `entity.children` have the full 2D sequence protocol (#658).
- **Drawable members**: `Viewport3D.parent`, `bounds`, `global_bounds`, hover callbacks (#633).
- **Rendering fixes**: `Billboard.sprite_index` selects its cell (#582); `Billboard.opacity` and
  `Entity3D.color` reach the pixels (#614); billboards draw back to front (#641); a model-less entity
  draws its own colour (#608); normals are correct under non-uniform scale; `Model3D.sphere()` is no
  longer inside out; a rotated or scaled entity no longer orbits the world origin.

## Other new features

- **`mcrfpy.keyboard[key]` and `keyboard.pressed`** (#613): is a key held right now? It is tracked
  from the keys the game received. Keys taken by the console or a dev hotkey do not count.
- **Window focus** (#591): `window.on_focus`, `window.on_unfocus`, `window.focused`;
  `automation.gainFocus()` / `loseFocus()` inject focus changes.
- **Clipboard** (#592): `mcrfpy.clipboard.get()` / `set(text)`. Headless, the clipboard lives in the
  process and starts empty, so tests never touch the desktop's clipboard. On the web, the text stays
  inside the page (#680).
- **Terminals** wire these up: `on_focus` / `on_unfocus` drive `term.focus()`;
  `term.on_select = mcrfpy.clipboard.set` copies; Ctrl+Shift+V pastes. Mouse capture (above) finishes
  a selection drag released outside the Grid. See [docs/terminal.md](terminal.md).
- **`Texture.cp437()`** (#600): the code page 437 preset for `Texture.from_font`. With the engine font,
  all 256 characters are present, and none is clipped.
- **`Texture.pixels()`, `copy()`, `tinted(color)`** (#515): RGBA8 bytes, an independent copy, and a
  per-channel multiply.
- **Per-view texture and cell size** (#454, #602, #455): `GridView.view_texture`, `view_cell_size`
  and the read-only `render_cell_size` let two views of one GridData (a minimap, say) draw at
  different sizes and with different textures. `grid.texture` and `grid.cell_size` are still the
  GridData's, so existing code is unchanged. `cell_size` is now a real property, listed in `dir()`,
  the reference and the stubs. See [docs/grid-cell-sizes.md](grid-cell-sizes.md).
- **`--screenshot [path]`** (#584): draws what the startup scripts set up, saves it, and exits 0 (or 1
  if it could not write the file). It works headless and windowed, and after `-c`, `-m` and `-i`.

## Fixes

- **A script that raises at top level fails the run** (#581): it prints
  `mcrogueface: --exec script failed: <path>`, runs no later script and no frame, and exits 1. This
  covers windowed `--exec`, main scripts and `scripts/game.py`.
- **Windows command-line arguments are read as UTF-16 and passed on as UTF-8** (#605): `é` and
  `日本語` reach `sys.argv` intact.
- `del grid.entities[3:1]` (and on `frame.children`) segfaulted; an empty backwards slice is now a
  no-op. Assigning to a reversed slice no longer duplicates members (#667).
- Hover tests each drawable's real bounds, so Circle, Arc, Line and Caption hover in the right
  place (#689).
- `import mcrfpy` fails, with the real reason, when any part of the module fails to initialise. It
  used to drop enum classes or the automation submodule silently (#672).
- The ImGui console font is found next to the engine. A windowed debug build started from another
  directory aborted (#650).
- Windowed startup on a multi-monitor X11 desktop no longer stalls about 0.8 s in RandR (#673):
  1.05 s became 0.18 s on a 4-monitor setup.
- The Windows package ships exactly the DLLs the engine imports (#675). 0.4.0's zip carried an
  unused `libutf8proc.dll`.
- `api/manifest.json` stamps `mcrfpy.keyboard`, `mouse`, `window` and `config` with their real
  versions (#649).

## Tooling, build and CI

- **SFML moves to upstream 2.6.x** (2.6.2 plus later fixes) in a pinned fork that carries our RandR
  patch. `imgui-sfml` is pinned to a fork with a one-line `toUtf8` fix. `tools/build_deps.sh` stamps
  `__lib/` with the SFML commit it built from and rebuilds when the pin changes. It no longer stages
  the previous version's libraries after a version bump.
- **The engine font is built reproducibly** by `tools/build_font.py` from a pinned JuliaMono release:
  sha256-checked input, a pinned fontTools version, and a fixed output hash. fontTools is needed only
  by maintainers.
- **Stubs are generated, complete and typed** (#611). The hand-maintained `stubs/mcrfpy/` package,
  which shadowed the generated `stubs/mcrfpy.pyi` and had no 3D classes, is gone.
  `tools/generate_stubs_v2.py` fails when a public name or a returned type is not declared.
- **CI** runs the full suite, the debug build, lint and the web build with browser tests on every
  branch push. It publishes JUnit results. ASan, TSan and Valgrind run on demand. A first TSan run of
  the suite reported no engine races.
- `src/3d/shaders/*.glsl`, unused copies of the embedded shaders, are deleted (#615).

## Known issues

- **The 0.5.0 Linux, Windows and WASM packages were built locally, not by GitHub Actions.** Zig 0.17.1
  crashes on GitHub's runners while it builds libghostty-vt. We are investigating.
- **`--exec` with a script argument is refused**, not supported (#676, above). `--attach` (#604) is
  the planned replacement.
- **3D, still experimental**: an Entity3D's ground height is sampled at the cell corner, so entities
  float or sink on slopes (#639). An Entity3D with no model always draws its placeholder cube, so
  there is no invisible group node for children (#655). `VoxelPoint.entities` always returns `[]`
  (#697). A chain of about 100,000 nested Entity3D children segfaults (#695). Billboards are
  addressed by a shifting index (#671). The glTF loader ignores node transforms, materials and
  textures (#640). The 3D guide and snippet 525 still describe the old voxel floor rule (#693). A
  `cache_subtree` frame that holds a visible Viewport3D re-renders every frame.
- **Bounds, `click_at` and drawing disagree** on rotation, the Circle origin and Caption alignment
  (#692).
- **Two views of one GridData at different cell sizes** repaint each other's layer chunks every
  frame (#698). `Texture.hsl_shift` drops display bounds and font-atlas tables from its result (#691).
- **Screenshots**: a windowed screenshot from a background thread aborts (#545). Web screenshots are
  still not checked by pixels (#546).
- **Web**: `mcrfpy.clipboard` does not reach the browser's clipboard (#680), and window focus
  callbacks are untested there.
- **Terminals**: no text shaping (#589); changing the font takes two assignments (#594); scrollback
  is approximate (#599).
- Snippet input handlers are not executed by the snippet harness (#544). Some scripts under
  `tests/docs`, `tests/cookbook` and `tests/demo` pass without testing anything (#555, #541).
