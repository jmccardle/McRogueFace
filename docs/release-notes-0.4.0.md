# McRogueFace 0.4.0 — release notes (in progress)

> Changes since the `0.3.6` tag.

## Breaking changes and upgrade notes

| Change | What to do |
|---|---|
| **Key auto-repeat is `InputState.REPEATED`, not another `PRESSED`** (#549). `on_key` receives `(key, PRESSED)` once when a key goes down, `(key, REPEATED)` for each auto-repeat while it is held, and `(key, RELEASED)` when it comes up. `InputState` gains `REPEATED = 2`. The engine tracks held keys from the event stream on every backend (SFML, SDL2/web, headless/automation) and forgets them on focus loss, so a key released while the window was unfocused is not reported as a repeat. The dev-tool hotkeys (console, scene explorer, profiler overlay) fire on the press only. In headless tests a second `automation.keyDown(k)` with no `keyUp(k)` in between is a repeat. | A handler that tests `action == InputState.PRESSED` (or `!= PRESSED: return`) no longer sees repeats: right for hotkeys and menus. Movement or text-editing handlers that relied on a held key repeating must also act on `REPEATED`, e.g. `if action == InputState.RELEASED: return`. The bundled tutorials, templates and the demo game were updated this way. Scene `on_click` and the other mouse callbacks never receive `REPEATED`. |
| **`HeightMap.dig_hill(target_height)` and `dig_bezier(start_height, end_height)` are floor heights** (#553). Every cell within the radius that is above the height is lowered to it, giving a flat-bottomed pit or channel; cells at or below it are untouched, never raised. They used to pass libtcod's signed hill amplitude through, so a positive height did nothing to higher terrain (and raised lower terrain). | Pass the height the floor should be at. Code that relied on a positive height raising terrain should use `add_hill`, or dig into a map filled with 1.0 and `inverse()` it. |
| **`grid.texture = t` sets the cell size to `t`'s sprite size** (#579). Until `cell_size` is assigned, every texture given to a grid, at construction or later, makes `cell_size` that texture's sprite size (a view left at its default size, `grid_size * cell_size`, follows it). Assigning `cell_size` fixes it; `cell_size = None` makes it follow the texture again. This applies to every Grid, not only to terminals. | Code that set a texture with a different sprite size on a grid and relied on the old cell size should assign `cell_size` explicitly. |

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
- **Known limits**: no text shaping (combining marks and emoji sequences are kept in the text but
  drawn as their base character, #589); the engine has no clipboard (#592), window-focus (#591) or
  window-resize callback, so paste, copy, focus reports and a terminal that follows the window are
  the embedder's code. The Grid does not see a release outside it (#590): a selection drag
  released there completes late, when the pointer comes back with the button up or at the next
  click; a button the program was told about stays held. Mouse capture is the full fix. Changing the font takes two assignments,
  `term.texture` and `grid.texture` (#594). `scrollback` is approximate: history is trimmed a
  memory page at a time, so the default 1000 can hold as few as about 430 rows at 80 columns; ask
  for more than you need. The bundled font lacks 42 code page 437 characters (the card suits, the
  smiley faces, the triangles); use a font that has them if you need them. Hosting an OS program on a PTY is the embedder's code too (Linux: Python's `pty`); the web
  build has no processes.

The guide is [docs/terminal.md](terminal.md); snippets 510-515 show each part.
