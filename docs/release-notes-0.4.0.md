# McRogueFace 0.4.0 — release notes

> Changes since the `0.3.6` tag.

## Breaking changes and upgrade notes

| Change | What to do |
|---|---|
| **Key auto-repeat is `InputState.REPEATED`, not another `PRESSED`** (#549). `on_key` receives `(key, PRESSED)` once when a key goes down, `(key, REPEATED)` for each auto-repeat while it is held, and `(key, RELEASED)` when it comes up. `InputState` gains `REPEATED = 2`. The engine tracks held keys from the event stream on every backend (SFML, SDL2/web, headless/automation) and forgets them on focus loss, so a key released while the window was unfocused is not reported as a repeat. The dev-tool hotkeys (console, scene explorer, profiler overlay) fire on the press only. In headless tests a second `automation.keyDown(k)` with no `keyUp(k)` in between is a repeat. | A handler that tests `action == InputState.PRESSED` (or `!= PRESSED: return`) no longer sees repeats: right for hotkeys and menus. Movement or text-editing handlers that relied on a held key repeating must also act on `REPEATED`, e.g. `if action == InputState.RELEASED: return`. The bundled tutorials, templates and the demo game were updated this way. Scene `on_click` and the other mouse callbacks never receive `REPEATED`. |
| **`HeightMap.dig_hill(target_height)` and `dig_bezier(start_height, end_height)` are floor heights** (#553). Every cell within the radius that is above the height is lowered to it, giving a flat-bottomed pit or channel; cells at or below it are untouched, never raised. They used to pass libtcod's signed hill amplitude through, so a positive height did nothing to higher terrain (and raised lower terrain). | Pass the height the floor should be at. Code that relied on a positive height raising terrain should use `add_hill`, or dig into a map filled with 1.0 and `inverse()` it. |
| **`grid.texture = t` sets the cell size to `t`'s sprite size** (#579). Until `cell_size` is assigned, every texture given to a grid, at construction or later, makes `cell_size` that texture's sprite size (a view left at its default size, `grid_size * cell_size`, follows it). Assigning `cell_size` fixes it; `cell_size = None` makes it follow the texture again. This applies to every Grid, not only to terminals. | Code that set a texture with a different sprite size on a grid and relied on the old cell size should assign `cell_size` explicitly. |
| **An uncaught exception in a callback fails the run** (#569). With `mcrfpy.config.exit_on_exception` set (the default), an exception escaping a Timer, animation, input, scene or entity callback stops the frame, and `step()` / `advance()` (and synchronous dispatchers such as `Scene.activate()` and `Grid.step`) re-raise the original exception into your code, with a note naming the callback kind. A windowed run prints it once and exits 1; before, it exited 0. An exception raised outside a frame is printed and the exit status becomes 1. `-c` and `-m` exit 1 on an uncaught exception, as `python3` does (was 255). | Catch exceptions you mean to survive, in the callback or around `step()`. A caught exception changes nothing. To keep the old print-and-continue behaviour, pass `--continue-after-exceptions` or set `mcrfpy.config.exit_on_exception = False`. |
| **Screenshots draw the current state, then capture it** (#568, #554). `automation.screenshot()` and `Window.screenshot()` render the scene into an offscreen target and save that, synchronously, wherever they are called: inside a callback (including that callback's changes so far) or outside, headless or windowed. This replaces 0.3.6's "last complete frame" rule (#529). The window's back buffer is never read, and the profiler overlay and ImGui console are not in the picture. Each shot costs one render; `step()` still never draws. | The `mcrfpy.step(0)` that 0.3.6 needed before a screenshot is no longer needed (it is harmless). Tests that expected a stale frame need new expectations. |
| **`-c` ends the option list** (#603), as `--help` said and `python3` does: every argument after the command is in `sys.argv[1:]`, and `sys.argv[0]` is `'-c'`. Before, the first one was taken as a script path, so `-c code é` gave `sys.argv == ['é']` and an option-like argument was rejected. | Put engine options before `-c`. |
| **`HeightMap.sparse_kernel` / `sparse_kernel_from` raise for a zero-sum kernel** (#561). They take a keyword-only `normalize=True`, which divides each cell by its in-bounds weight sum as before and now raises `ValueError` where that sum is zero (it filled the map with `inf` / `nan`). A non-finite result raises `OverflowError`. A failure leaves the map untouched. | For edge-detect and other zero-sum kernels pass `normalize=False`: the weights are applied as given. |
| **`Grid(layers=[...])` / `GridData(layers=[...])` validate every layer first** (#588), and raise `ValueError` for one layer listed twice or two layers with one name (the second used to evict the first silently). A failed `layer.grid = other` or `add_layer()` changes nothing; it used to leave the layer attached to neither grid. | Give each layer its own name. |

## New: terminals (experimental)

`TerminalLayer` (#550) is a `TileLayer` whose cells are a terminal screen, emulated by
libghostty-vt: program output goes in through `write()`, and the bytes for the program (encoded
keys, mouse reports, replies to its queries) come out through `on_output`. The layer does no I/O
of its own. It, and every `Texture.from_font` member, is **experimental**: not part of the 1.0
freeze. libghostty-vt is linked statically on Linux, Windows and the web, so nothing extra ships.

- **`Texture.from_font(font, size, codepoints=..., cell=None, bold=None, italic=None)`** rasterises
  a font into a tile atlas a `TerminalLayer` draws from (#578). The default cell is the font's
  ascent + descent tall by its widest advance, so nothing between ascender and descender is clipped;
  box drawing and block elements are stretched to the cell so they tile. `missing` and `clipped`
  report the glyphs a font did not convert.
- **Wiring**, the whole of it:
  ```python
  term = mcrfpy.TerminalLayer(grid_size=(80, 24), on_output=send_to_program)
  grid = mcrfpy.Grid(grid_size=(80, 24), texture=term.texture, layers=[term])
  scene.on_key = term.key; scene.on_text = term.text
  term.write(program_output)
  ```
  Each keystroke is sent once (#564). With `on_output` None, `write()` drops the replies and the
  input methods raise `RuntimeError` (#572).
- **Size** is set by `grid_size=`, or by the first Grid a 0x0 layer is attached to. An attached
  layer is never resized: to change it, detach it, `resize(cols, rows)` (the screen and scrollback
  reflow, #576), and attach it to a Grid of the new size; attaching to a Grid of another size raises
  `ValueError` (#588).
- **Scrollback**: `scroll()`, `scroll_offset`, and `scroll_on_input` (input that sends bytes returns
  to the live screen, #573).
- **Selection**: a left drag selects (Shift+drag while the program has mouse reporting on);
  `selected_text()`, `on_select`, `clear_selection()` (#577).
- **Drawing from game code** beside a program: `print(text, pos=...)`, `move`, `clear`,
  `clear_line`; placed drawing keeps the program's cursor, pen and saved cursor (#567).
  `set`, `fill`, `fill_rect` and `layer[x, y] =` take a one-character str as well as a tile
  index: `term.set(pos, ch)` writes `ch` exactly as `print(ch, pos=pos)` does, so it draws the box
  tile while the atlas lacks it and `screen_text()` returns it (#597). The box tile (0) stands for
  no character and raises `ValueError`, as do `-1`, the white tile and an index past the atlas.
- **Mouse**: `mouse(pos)` with no button is motion, reported with the button the layer saw pressed
  and not yet released, so a drag reaches a program in mode 1002 and mode 1003 reports the held
  button (#595). A button with `state=None` is a drag with that button held. A press or release
  needs a button: `mouse(pos, None, InputState.PRESSED)` raises `ValueError` (#596).
- **Keys**: every `Key` encodes or sends nothing; `key()` raises `ValueError` only for an unknown
  modifier name (#598).
- **Program state**: `alt_screen`, `mouse_tracking` and `alternate_scroll` (read-only, #574) say
  what the program has asked for, which is what a wheel handler needs. The layer answers size
  queries (CSI 14t / 16t / 18t, mode 2048, #571), and assigning `.texture` delivers the mode-2048
  report at once (#570).
- **Rendering**: SGR 58 underline colour is kept per cell, and curly, dotted and dashed underlines
  draw distinctly (#565). With the kitty keyboard protocol reporting all keys, text keys send
  their release.
- **Known limits**: no text shaping (combining marks and emoji sequences are kept in the text but
  drawn as their base character, #589); the engine has no clipboard (#592), window-focus (#591) or
  window-resize callback, so paste, copy, focus reports and a terminal that follows the window are
  the embedder's code. The Grid does not see a release outside it (#590): a selection drag
  released there completes late, when the pointer comes back with the button up or at the next
  click; a button the program was told about stays held. Mouse capture is the full fix. Changing the font takes two assignments,
  `term.texture` and `grid.texture` (#594). `scrollback` is approximate: history is trimmed a
  memory page at a time, so the default 1000 can hold as few as about 430 rows at 80 columns; ask
  for more than you need (#599). The bundled font lacks 42 code page 437 characters (the card suits, the
  smiley faces, the triangles, #600); use a font that has them if you need them. Hosting an OS program on a PTY is the embedder's code too (Linux: Python's `pty`); the web
  build has no processes.

The guide is [docs/terminal.md](terminal.md); snippets 510-515 show each part.
`tests/demo/terminal_pty_demo.py` runs `$SHELL` in a layer through Python's `pty` (Linux).
`mcrogueface --version` reports the linked libghostty-vt version.

## Other new features

- **Horizontal mouse wheel** (#548): `MouseButton.SCROLL_LEFT` / `SCROLL_RIGHT`, delivered like
  `SCROLL_UP` / `SCROLL_DOWN` to `on_click`, `on_cell_click` and subclass methods, on desktop and
  web. `automation.scroll(clicks, pos=None, horizontal=False)` injects it.
- **`Texture.from_font`** (#547) builds a tile atlas from any font with a codepoint-to-tile lookup.
  It is listed under terminals above but works with any `TileLayer`.
- **A directory as the script** (#580): `mcrogueface <dir>` and `--exec <dir>` run `<dir>/__main__.py`
  with the directory as `sys.path[0]`, as `python3 <dir>` does. A directory without one, or a file
  that cannot be opened, is a clean error with status 1 (the engine used to abort). A missing
  `--exec` script now stops the run with status 1 instead of carrying on without it.

## Fixes

- **Translucent layers and cached frames are no longer too dark** (#562). `TileLayer` / `ColorLayer`
  chunks, `clip_children` / `cache_subtree` frames and the grid view applied alpha twice: white at
  alpha 128 over blue read (64, 64, 191) instead of (128, 128, 255). They now composite
  premultiplied, on desktop and web. Scenes with translucent tiles or cells will look lighter, as
  they should. Shader draw paths are unchanged (see Known gaps).
- **`HeightMap.dig_hill` / `dig_bezier`** carve to the floor height they are given (#553; see the
  table). `dig_bezier` also digs its start point.
- **Non-ASCII command-line arguments** (#603) are decoded as CPython does (UTF-8 mode, with
  `surrogateescape` for undecodable bytes). An `é` in the arguments used to break interpreter
  startup and then hang. A failed interpreter start now prints CPython's message and exits 1 on
  every path (scripts, `-c`, `-m`, `--exec`, game mode) instead of hanging or crashing.
- **Shift state on X11** (#511): a modifier key's own press reports the modifier as held and its
  release as not held (`mcrfpy.keyboard.shift` read the opposite on X11), matching SDL2 and
  automation.
- A one-shot `Timer` whose callback raised no longer fires again on the next `step()` (#569).
- `grid.texture = t` keeps the grid's cells the size of `t`'s sprites (#579; see the table), so
  swapping a font atlas into a terminal's grid no longer draws the new glyphs into the old cells.

## Tooling, build and CI

- **The Windows build ships FreeType 2.13.3** (#566), built from a pinned submodule, instead of
  SFML's bundled 2.5.5 from 2014. Text, `Font.metrics` and `Texture.from_font` atlases now
  rasterise identically on Linux and Windows (`tests/regression/issue_566_windows_freetype_test.py`
  compares them under Wine), and Windows parses fonts with a current FreeType.
- **libghostty-vt** is a new static build dependency (`tools/build_libghostty.sh`, Zig 0.17.1; the
  web build gets it from `tools/build_deps_wasm.sh`). It is a link input only; nothing extra ships.
  The licenses of the code compiled into it are in `LICENSE.md`.
- **emsdk 5.0.0 is pinned** for web builds (#512): `tools/build_deps_wasm.sh` warns on a mismatch,
  `BUILD_FROM_SOURCE.md` documents it, and the package workflows use it too (they installed 4.0.19).
- **The per-push Forgejo CI builds both web targets** (`wasm-game` and `playground`) and runs the
  web tests in headless Chromium, so a web-only break no longer waits for the release's package
  step. ccache is on for every build job.
- Test hygiene on a fresh clone (#513): `mcrf_project_test` SKIPs, with the reason, when
  `stubs/mcrfpy.pyi` has not been generated; the cookbook color-pulse files use the current layer
  API and run; an uncaught callback exception fails a test (#569).
- Screenshot tests decode only the region they inspect (`tests/regression/_png.py`), and several
  wall-clock deadlines in the suite are hang detectors scaled by `MCRF_TIMEOUT_MULTIPLIER`, not
  speed gates, so the suite holds up on a loaded machine.

## Performance: the Gauntlet

The Gauntlet (`make gauntlet`) ramps each trial's load in ~1.6× steps until a frame misses the 16.67 ms budget and records the highest load that held. It is a windowed stress test on a desktop, not a controlled benchmark: desktop noise moves a trial by one or two steps, so only changes of about 2× mean anything.

Three back-to-back runs of the 0.4.0 code (commit e2eebd3, Debian 13, the same machine as 0.3.6), compared with the 0.2.8 baseline (median of three runs) and 0.3.6's median:

| Trial | Unit | 0.2.8 | 0.3.6 | 0.4.0 runs | 0.4.0 (median) | Ratio vs 0.2.8 |
|---|---|---:|---:|---|---:|---:|
| entity_swarm | entities | 4123 | 4123 | 10555, 4123, 10555 | 10555 | 2.56 |
| animation_storm | animations | 10555 | 10555 | 16888, 10555, 10555 | 10555 | 1.00 |
| grid_titan | grid side | 810 | 810 | 810, 810, 810 | 810 | 1.00 |
| pathfinder_rush | queries / tick | 450 | 281 | 450, 450, 450 | 450 | 1.00 |
| ui_avalanche | UI elements | 1611 | 4123 | 4123, 4123, 6597 | 4123 | 2.56 |
| sightline_siege | FOV entities | 537 | 336 | 537, 537, 537 | 537 | 1.00 |

- **Overall score 1.48, 1.17 and 1.48** against the baseline in the three runs (0.3.6: 1.00).
- **Entity swarms held one to two steps more** in two of three runs; the third run's entity trial reached the trial's hard cap, so its ceiling is not measured.
- **Pathfinding and FOV are back at the baseline**, the step 0.3.6 lost in every run. That is a one-step change, inside the noise, and no change this cycle targeted them.
- **grid_titan stops at its trial maximum** (810) in every run, as in 0.3.6: it measures nothing above that.
- 0.2.8's baseline was recorded on Debian 12; 0.3.6 and 0.4.0 on Debian 13 with newer Mesa.

## Known gaps

- **A failing script can hang or exit 0** (#581). `mcrogueface --headless script.py` (no `--exec`)
  whose top level raises, or that ends without `sys.exit()`, hangs; windowed, a failed `--exec`
  script leaves the window running until it is closed. Headless `--exec` exits 1 as it should: run
  tests that way and end them with `sys.exit()`.
- **`--exec a.py b.py` skips `a.py`** (#604): a positional argument after `--exec` becomes the main
  script and the `--exec` scripts do not run. Give each script its own `--exec`
  (`--exec a.py --exec b.py`).
- **Windows: non-ASCII arguments** arrive in the legacy code page, so they can be garbled in
  `sys.argv` (#605). They no longer crash.
- **Windowed `automation` mouse events** (`mouseDown`, `mouseUp`, `click`, `scroll`) were seen
  arriving at the window centre instead of the given position (#601); headless is correct. Not
  yet reproduced.
- `grid.cell_size` works but is missing from `dir(Grid)`, the reference and the stubs (#602).
- **Screenshots**: a windowed screenshot from a background thread aborts the process (#545). Web
  screenshots are untested; #568 moved the capture off the empty SDL2 readback that #546 found,
  but no web test checks the pixels yet.
- **Shaders still apply alpha and opacity twice**, and an uncached `Frame`'s opacity does not reach
  its children, so a translucent frame looks different with `cache_subtree` on (#563). The shader
  alpha contract is still to be decided.
- Snippet input handlers (`on_key`, `on_click` bodies) are registered but never run by the snippet
  harness (#544). Some scripts under `tests/docs`, `tests/cookbook` and `tests/demo` pass without
  testing anything and are not run by the suite (#555).
- **Terminals**: the limits listed under "New: terminals" above (#589, #590, #591, #592, #594,
  #599, #600).
