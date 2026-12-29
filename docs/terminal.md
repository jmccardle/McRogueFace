# Terminals: `TerminalLayer`

A `TerminalLayer` is a grid layer that behaves as a terminal screen. You feed it the bytes a
program prints, and it draws them as cells on a `Grid`. You feed it keys, text and mouse
events, and it hands you the bytes the program should read. This guide covers drawing a
terminal, choosing its font and size, hosting a program in it, input, scrollback, selection,
drawing from game code, and the limits.

**Experimental.** `TerminalLayer` and the `Texture.from_font` family (`from_font`, `index`,
`glyph`, `is_wide`, `missing`, `clipped`, ...) are not part of the 1.0 API freeze. They can
change in a minor release.

The examples come from the snippet library (`tests/snippets/510_terminal_hello.py` to
`515_terminal_resize.py`), where each one runs as a test. In the examples, `term` is a
`TerminalLayer`, `grid` the `Grid` that shows it, and `scene` a `Scene`. The focus, copy and
paste recipes (sections 6, 7 and 9) are gated by
`tests/integration/terminal_focus_clipboard_recipe_test.py`, and the focused-Grid keyboard
wiring (section 6) by `tests/integration/input_guide_recipes_test.py`. How clicks, the wheel,
keys and the keyboard focus reach a drawable is in [input.md](input.md).

| I want to | Read |
|---|---|
| draw text in a terminal from game code | section 2, then section 10 |
| host a shell or another program | section 5.2 |
| draw a HUD next to a program's output | section 10 |
| use my own font | section 3 |

---

## 1. What a TerminalLayer is

A `TerminalLayer` is a subclass of `TileLayer`. Its cells are not set by you: they are a
terminal screen, emulated by libghostty-vt (the terminal core of the Ghostty terminal).
There are two pipes:

- **Program output in.** `term.write(data)` parses bytes, text and control sequences (colours,
  cursor movement, screen clears) exactly as a terminal would, and updates the screen.
- **Bytes for the program out.** Whatever the terminal has to send to the program goes to
  your `term.on_output` callback: encoded key presses, typed text, mouse reports, pastes, and
  replies to the program's queries (for example "where is the cursor?").

The layer does no I/O of its own. It opens no process and no PTY (a pseudo-terminal, the
operating-system device a terminal program talks to). To run a real program you connect a
PTY to the two pipes in Python (section 5.2).

**The emulator owns the cells.** Every way of changing a cell is terminal input: the
drawing helpers (`print`, `move`, `clear`, `clear_line`), and also the inherited `set`, `fill`,
`fill_rect`, `layer[x, y] = index` and `apply_threshold` / `apply_ranges`, which print a glyph
through the terminal. `edit()` gives a read-only view.

libghostty-vt is linked statically on Linux, Windows and the web build. Nothing extra ships
with a game that uses it.

| Use it for | Example |
|---|---|
| A terminal-style UI drawn by game code | a message log, a status bar, a text-mode game |
| Hosting a real program | a shell, `htop`, an editor, a game's built-in console on a PTY |
| Not for: prose in a graphical UI | use a `Caption`; a terminal is a fixed grid of cells in one font |

---

## 2. Hello, terminal

<!-- snippet: 510_terminal_hello region=hello -->
```python
# 40 columns by 12 rows. With no texture= the layer uses a shared atlas of
# mcrfpy.default_font at 16 px.
term = mcrfpy.TerminalLayer(grid_size=(40, 12))
term.background = mcrfpy.Color(16, 16, 24)

# A Grid of the same size shows the layer. Give it the layer's texture, so that
# one grid cell is one character cell.
grid = mcrfpy.Grid(grid_size=(40, 12), texture=term.texture, pos=(32, 32), layers=[term])
scene.children.append(grid)

# Program output goes in through write(): text and control sequences.
term.write("Hello, \x1b[1;32mterminal\x1b[0m!\r\n")
term.write(b"\x1b[38;5;208morange\x1b[0m \x1b[4munderlined\x1b[0m \x1b[7minverse\x1b[0m\r\n")

# Game code draws with print(): colours and attributes are arguments.
term.print("HP 12/20", pos=(0, 11), fg="green", bold=True)
term.print("Depth 3", pos=(33, 11), fg=(200, 200, 80))
```
<!-- /snippet -->

The constructor is
`TerminalLayer(name=None, z_index=-1, texture=None, grid_size=None, grid=None, scrollback=1000, on_output=None)`.

- `grid_size=(columns, rows)` is the terminal's size in character cells.
- `texture=None` uses a shared font atlas: `mcrfpy.default_font` at 16 pixels, with the
  default characters of `Texture.from_font` (printable ASCII and the box-drawing block). Its
  cells are 10 x 21 pixels. That is enough for ASCII text and line-drawn boxes. It has no
  accented letters, arrows or block elements (`█ ░`): anything else a program prints draws the
  box tile. For a hosted program, build your own atlas (section 3; the PTY recipe in section
  5.2 does).
- A `Grid` left at its default `size` is `grid_size` times the cell size in pixels: a 40 x 10
  terminal with the default atlas is 400 x 210 pixels.

> **Give the Grid the layer's texture.** Write `Grid(..., texture=term.texture, layers=[term])`.
> A Grid's cell size comes from its own `texture`. A Grid made without one has 1 x 1 pixel
> cells until it is first drawn, then takes `mcrfpy.default_texture` (16 x 16 pixel cells) and
> emits a `TextureWarning`. The 10 x 21 characters are then squeezed into 16 x 16 cells.

---

## 3. Fonts: building an atlas

A terminal draws every character from one *font atlas*: a texture holding one tile per
character, all tiles the same size. `Texture.from_font` builds one from a `Font`:

```python
Texture.from_font(font, size, codepoints=[(0x20, 0x7E), (0x2500, 0x257F)], cell=None, bold=None, italic=None)
```

<!-- snippet: 511_terminal_font_atlas region=atlas -->
```python
# Rasterise the glyphs once. Ranges are inclusive (first, last) pairs inside a
# list; single characters are given one by one.
atlas = mcrfpy.Texture.from_font(
    mcrfpy.default_font, 24,
    codepoints=[(0x20, 0x7E), (0xA0, 0xFF), (0x2500, 0x259F), *"←↑→↓♥"])

# The cell comes from the font: every character is one tile of this size.
cell = (atlas.sprite_width, atlas.sprite_height)

# Check coverage before you ship. missing: requested codepoints the font does not
# have (this font lacks U+00AD, the soft hyphen). clipped: glyphs cut off by the cell.
missing = [f"U+{cp:04X}" for cp in atlas.missing]
clipped = [f"U+{cp:04X}" for cp in atlas.clipped]
```
<!-- /snippet -->

<!-- snippet: 511_terminal_font_atlas region=use -->
```python
term = mcrfpy.TerminalLayer(texture=atlas, grid_size=(32, 8))
term.background = mcrfpy.Color(16, 16, 24)
# The grid takes its cell size from the same atlas.
grid = mcrfpy.Grid(grid_size=(32, 8), texture=atlas, pos=(32, 32), layers=[term])
scene.children.append(grid)

term.write("┌──────────────┐\r\n│ café ← ↑ → ↓ │\r\n└──────────────┘\r\n")
term.print(f"cell {cell[0]}x{cell[1]} px", pos=(0, 4))
term.print(f"missing {missing}", pos=(0, 5))
term.print(f"clipped {clipped}", pos=(0, 6))
# A codepoint the atlas does not hold draws the box tile:
term.print("no tile for these: Ω ∑", pos=(0, 7))
```
<!-- /snippet -->

**`codepoints`** says which characters get a tile. It is either a `str` (every character in
it), or a list whose items are ints, one-character strs, and inclusive `(first, last)` pairs.
A pair may give its ends as ints or as one-character strs: `("a", "f")` is `(0x61, 0x66)`.

> **Two rules that catch people out.**
> A bare pair, `codepoints=(0x20, 0x7E)`, raises `TypeError`: it could mean two characters or
> one range. Put ranges in a list: `codepoints=[(0x20, 0x7E)]`.
> A multi-character str **inside** the list raises `ValueError`. Unpack it: `[*"←↑→↓", (0x20, 0x7E)]`.

**The cell.** By default a tile is as tall as the font's ascent plus descent, and as wide as
the widest advance among the requested characters, rounded up. Nothing between the ascender
and the descender is clipped. Box-drawing and block characters (U+2500 to U+259F), in an
atlas that holds them, are stretched to fill the cell, so lines and blocks join up. Pass `cell=(width, height)` to choose
the size yourself. `atlas.sprite_width` and `atlas.sprite_height` are the cell size.

**The tiles.** Tile 0 is the *box tile*, drawn for any character the atlas does not hold.
Tile 1 is solid white (used for backgrounds and lines). Then come the glyphs in codepoint
order, then the glyphs of the bold and italic faces if you gave `bold=` / `italic=` fonts. A
wide character (East Asian wide or fullwidth) takes two adjacent tiles.

| Member | What it tells you |
|---|---|
| `missing` | requested codepoints the font does not have; they draw the box tile |
| `clipped` | glyphs larger than the cell, cut off |
| `variant_missing`, `variant_clipped` | the same for the bold and italic faces, as `(codepoint, bold, italic)` |
| `variants` | the faces in the atlas: `'regular'`, plus `'bold'` and/or `'italic'` |
| `index(codepoint, bold=False, italic=False)` | the tile of a character; 0 if no face has it |
| `glyph(tile)` | the reverse: `(codepoint, bold, italic)`, or None for the box, white or padding tiles |
| `is_wide(codepoint)` | whether the character takes two cells |
| `box_tile`, `white_tile` | 0 and 1 |

**Coverage.** Code page 437 (the original PC character set) is the baseline: when a font has
these characters, the engine rasterises them correctly into the cell. The engine font
(`mcrfpy.default_font`, McRogueFace Mono) has all 256, none clipped, and `Texture.cp437()` is
the preset that asks for them: the 256 characters in byte order, so `cp437()[b]` is the
character for byte `b` (the PC's glyphs for 0x01-0x1F and 0x7F, such as ☺ ♥ ♪ ▲ ⌂; byte 0x00, a
blank, is U+2007 FIGURE SPACE).

```python
CP437 = mcrfpy.Texture.cp437()
atlas = mcrfpy.Texture.from_font(mcrfpy.default_font, 16, codepoints=CP437)
text = "".join(CP437[b] for b in data)   # bytes written for a PC, as characters
```

With another font, whether it has them is up to the font: check the characters your program
uses with `missing` and `clipped` (`from_font(font, 16, codepoints=CP437).missing`), and ship a
prebuilt texture if the font does not convert cleanly.

Bold-italic is not a face of its own: `index(c, bold=True, italic=True)` gives the bold tile.
When the atlas has no bold or italic face, the layer fakes it: bold is drawn twice, 1 pixel
apart, and italic is sheared.

`from_font` raises:

| Exception | When |
|---|---|
| `RuntimeError` | there is no display (run under a display server, or Xvfb, even with `--headless`) |
| `ValueError` | a glyph is a colour bitmap (colour emoji fonts do not work), or the atlas would exceed the maximum texture size |
| `TypeError` | the bare-pair and wrong-type cases above |

A `TerminalLayer` needs an atlas made by `from_font`. Any other texture, such as
`TerminalLayer(texture=mcrfpy.default_texture)`, raises
`ValueError: a TerminalLayer needs a texture built by Texture.from_font`.

---

## 4. Size, and changing it

A layer gets its size in one of two ways: from `grid_size=` at construction, or, if it has
none (`grid_size` is `(0, 0)`), from the first Grid it is attached to. A `TerminalLayer()`
attached to a 12 x 4 Grid becomes 12 x 4. Until it has a size, `write()` and the drawing
helpers raise `RuntimeError("TerminalLayer has no size yet: give grid_size= or attach it to a Grid")`.

**An attached layer is never resized.** Its size is its Grid's, and a Grid's `grid_size`
never changes. `term.resize()` on an attached layer raises `RuntimeError`. Attaching a layer to
a Grid of another size raises `ValueError` (for example
`Layer size (30, 6) does not match Grid size (12, 4)`) and changes nothing.

To change the number of columns or rows: detach the layer, resize it, and attach it to a new
Grid of the new size.

<!-- snippet: 515_terminal_resize region=resize -->
```python
def resize_terminal(term, old_grid, cols, rows):
    """Give `term` a new size. A grid's size is fixed, so the layer moves to a new Grid."""
    term.grid = None                               # detach: an attached layer is never resized
    term.resize(cols, rows)                        # the screen and the scrollback reflow
    new_grid = mcrfpy.Grid(grid_size=(cols, rows), texture=term.texture,
                           pos=old_grid.pos, layers=[term])
    parent = old_grid.parent                       # a Scene, or a Frame
    parent.children.remove(old_grid)
    parent.children.append(new_grid)
    return new_grid


grid = resize_terminal(term, grid, 24, 10)
# For a hosted program, also tell the PTY (TIOCSWINSZ), so that it redraws.
```
<!-- /snippet -->

`term.resize(cols, rows)` reflows the terminal, as a terminal emulator does when its window
changes size:

- the screen and the scrollback are kept, and lines rewrap to the new width;
- a view scrolled back into history keeps the line at its top, and `scroll_offset` changes to
  match;
- each dimension is 1 to 8192;
- a program that asked for in-band size reports (mode 2048) is sent the new size through
  `on_output` before `resize()` returns.

A program on a PTY learns its size from the PTY, not from the layer. After `resize()`, set
the PTY's size with the `TIOCSWINSZ` ioctl; the kernel then sends the program `SIGWINCH` and
it redraws. "Resizing a hosted program" in section 5.2 does all of it for the PTY recipe.

**Changing the font takes two assignments** (#594). `term.texture = new_atlas` re-maps the layer's
cells to the new atlas. `grid.texture = new_atlas` changes the Grid's cell size. Do both.

With only the first, the larger characters are drawn scaled into the old cells. The Grid's
cell size, `grid.cell_size`, follows `grid.texture` until you assign it yourself;
assigning None makes it follow again. A Grid left at its default
size grows with its cells: a 40 x 10 grid going from a 10 x 21 to a 15 x 31 atlas becomes
600 x 310 pixels.

| You want | Do this |
|---|---|
| Bigger characters | build a larger atlas, then `term.texture = atlas` and `grid.texture = atlas` |
| More columns or rows | detach, `term.resize(cols, rows)`, attach to a new Grid (above); tell the PTY |
| The same terminal drawn larger or smaller on screen | `grid.zoom` (and a Grid `size` to match, so that all of it is visible) |

`Grid.resize(w, h)` is the widget's size in **pixels**, not cells: `grid.resize(20, 5)` leaves
`grid_size` at whatever it was, and changes how much of the terminal is visible. `grid.zoom`
scales the drawing and also leaves the cells as they are. Neither tells the program anything.

---

## 5. Hosting a program

### 5.1 The two pipes

`term.write(data)` takes bytes, any bytes-like object, or a str (sent as UTF-8). If the data
contains queries (cursor position, device attributes, the size queries), their replies go to
`on_output` before `write()` returns.

`term.on_output` is called with one `bytes` argument. It receives those replies, and the
bytes produced by `key()`, `text()`, `mouse()`, `paste()` and `focus()`.

The program does not have to be a process. Here it is a Python object: it reads what the
terminal sends and writes its answers back. This shape works on every platform, the web build
included.

<!-- snippet: 512_terminal_program region=program -->
```python
# A stand-in for a real program: it receives the bytes a PTY would deliver to
# the program's stdin, and answers by writing to the terminal.
class Shell:
    def __init__(self, term):
        self.term = term
        self.line = b""
        term.write("type something, then Enter\r\n> ")

    def feed(self, data):
        for byte in data:
            if byte == 0x0D:                       # Enter arrives as CR
                reply = self.line.decode().upper()
                self.term.write(f"\r\n{reply}\r\n> ")
                self.line = b""
            elif byte == 0x7F:                     # Backspace arrives as DEL
                if self.line:
                    self.line = self.line[:-1]
                    self.term.write("\b \b")
            elif byte >= 0x20:
                self.line += bytes([byte])
                self.term.write(bytes([byte]))     # echo


shell = Shell(term)
```
<!-- /snippet -->

<!-- snippet: 512_terminal_program region=wiring -->
```python
# Bytes for the program: encoded keys, typed text, and replies to its queries.
term.on_output = shell.feed
# The keyboard, all of it. The layer sends each keystroke once.
scene.on_key = term.key
scene.on_text = term.text
```
<!-- /snippet -->

Rules for `on_output`:

| Situation | What happens |
|---|---|
| `on_output` is None, program output contains a query | `write()` drops the reply silently. A display that only shows output needs no `on_output`. |
| `on_output` is None, you call `key`, `text`, `mouse`, `paste` or `focus` | `RuntimeError("on_output is None: TerminalLayer input has nowhere to go")`, checked first, whatever the event. Mouse selection goes through `mouse()`, so it also needs `on_output`. |
| `on_output` raises | the exception propagates out of the call that produced the bytes (`write()`, `key()`, ...). The bytes are not delivered again. |
| `on_output` calls `term.write()` | allowed (the example above does it). Replies produced by that write are delivered after the callback returns, in order. |
| `on_output` cannot deliver everything now (a PTY that is full) | keep the rest and send it later; the layer does not resend. The PTY recipe's `to_child` does this. |

### 5.2 A real program on a PTY

On Linux, Python's standard library supplies the PTY. The pattern:

1. `pty.fork()`. The child sets `TERM=xterm-256color`, sets the PTY's size with the
   `TIOCSWINSZ` ioctl, and `exec`s the program.
2. The parent makes its end of the PTY non-blocking.
3. `on_output` writes to the PTY: the program's input. Whatever the PTY does not accept yet
   waits in a buffer.
4. A 16 ms `Timer` sends what is buffered, reads everything available and calls
   `term.write()`: the program's output.
5. End of file, or `OSError` (`EIO` on Linux), means the program exited.

This is `tests/demo/terminal_pty_demo.py` with its screenshot code removed. It is not a
snippet (snippets must run on the web build); `tests/integration/terminal_pty_test.py` tests
the same pattern. Save it as `term.py` and run `./mcrogueface term.py` for your shell, or
`./mcrogueface term.py -- htop` for another program.

```python
import fcntl
import os
import pty
import struct
import sys
import termios

import mcrfpy

if not sys.platform.startswith("linux"):
    print("this recipe needs Linux (pty.fork)")
    sys.exit(1)

COLS, ROWS = 100, 30
argv = sys.argv[sys.argv.index("--") + 1:] if "--" in sys.argv else [os.environ.get("SHELL", "/bin/sh")]

tex = mcrfpy.Texture.from_font(mcrfpy.default_font, 16,
                               codepoints=[(0x20, 0x7E), (0xA0, 0x17F), (0x2190, 0x21FF),
                                           (0x2500, 0x259F), (0x25A0, 0x25FF)])
WIDTH, HEIGHT = COLS * tex.sprite_width, ROWS * tex.sprite_height
WINSIZE = struct.pack("HHHH", ROWS, COLS, WIDTH, HEIGHT)

# --- the PTY (Python side) -------------------------------------------------------------------
pid, fd = pty.fork()
if pid == 0:  # child: become the program, attached to the PTY's slave side
    os.environ["TERM"] = "xterm-256color"
    os.environ.pop("COLUMNS", None)   # the program asks the PTY for its size
    os.environ.pop("LINES", None)
    try:
        fcntl.ioctl(0, termios.TIOCSWINSZ, WINSIZE)   # before the program starts
        os.execvp(argv[0], argv)
    finally:
        os._exit(127)
os.set_blocking(fd, False)

outbox = bytearray()   # input the PTY has not accepted yet


def flush_outbox():
    while outbox:
        try:
            sent = os.write(fd, outbox)   # may accept only part of it
        except BlockingIOError:
            return                        # the PTY is full: try again next tick
        del outbox[:sent]


def to_child(data):
    outbox.extend(data)
    flush_outbox()


# --- the terminal (engine side) ----------------------------------------------------------------
term = mcrfpy.TerminalLayer(texture=tex, grid_size=(COLS, ROWS), on_output=to_child)
term.background = mcrfpy.Color(16, 16, 24)
scene = mcrfpy.Scene("terminal")
grid = mcrfpy.Grid(grid_size=(COLS, ROWS), texture=tex, pos=(0, 0), layers=[term])
scene.children.append(grid)

window = mcrfpy.Window.get()
window.resolution = (WIDTH, HEIGHT)
window.game_resolution = (WIDTH, HEIGHT)   # one terminal pixel is one window pixel
window.console_key = None                  # `, F4 and F3 go to the program
window.explorer_key = None
window.profiler_key = None

scene.on_key = term.key
scene.on_text = term.text
term.on_select = print


def to_cell(pos):
    """Pixel position from a Grid mouse callback -> terminal cell, with fractions.
    Follows the grid's position (also inside a Frame), its zoom and its camera."""
    origin = grid.global_position
    x = (pos.x - origin.x - grid.w / 2) / grid.zoom + grid.center.x
    y = (pos.y - origin.y - grid.h / 2) / grid.zoom + grid.center.y
    return (x / term.texture.sprite_width, y / term.texture.sprite_height)


def on_scroll(pos, delta):
    if term.mouse_tracking:                        # the program asked for the mouse
        term.scroll(to_cell(pos), delta)
    elif delta.y and term.alt_screen and term.alternate_scroll:
        term.key(mcrfpy.Key.UP if delta.y > 0 else mcrfpy.Key.DOWN)
    elif delta.y:                                  # scroll the history
        term.scroll_history(3 if delta.y > 0 else -3)
    return True   # handled: the wheel goes no further


def on_click(pos, button, state):
    # Buttons: reported to the program if it asked, otherwise a left drag selects.
    term.mouse(to_cell(pos), button, state)
    return True   # handled: the press captures the mouse, so the drag's release comes here


def on_move(pos):
    term.mouse(to_cell(pos))


grid.on_scroll = on_scroll
grid.on_click = on_click
grid.on_move = on_move


def pump(timer, runtime):
    flush_outbox()
    while True:
        try:
            data = os.read(fd, 65536)
        except BlockingIOError:
            break
        except OSError:  # EIO: the program exited and the PTY closed
            data = b""
        if not data:  # the program ended: stop reading, reap it, quit
            timer.stop()
            os.waitpid(pid, 0)
            mcrfpy.exit()
            return
        term.write(data)
    if term.title:
        window.title = term.title


mcrfpy.Timer("pty", pump, 16)
scene.activate()
```

Notes on the listing:

- **Window size.** Set `game_resolution` to the terminal's pixel size too, or the engine
  scales the frame to the window and the glyphs blur.
- **The PTY's size.** The child sets it before `exec`, so the program never starts at the
  wrong size. It also removes `COLUMNS` and `LINES` from its environment: curses programs
  prefer those variables to the PTY's size, and would then ignore a later resize.
- **Input the PTY cannot take yet.** `os.write` on a non-blocking PTY can accept only part of
  the data, for example of a large `paste()`. `to_child` keeps the rest in `outbox`, and
  `pump` sends it first on every tick. Without that, the end of a large paste is lost.
- **Output.** Read in 64 KiB chunks and loop until `BlockingIOError`, as `pump` does: a burst
  of output is then parsed in one tick and drawn once.
- **Mouse and selection.** The mouse wiring is the one from section 7; `term.on_select = print`
  prints each selection. A game would copy with `term.on_select = mcrfpy.clipboard.set`
  (section 9).

**Developer hotkeys.** The engine's developer tools take their hotkeys before the scene sees
them. By default the console takes `` ` `` (backtick), the explorer F4 and the profiler F3. A
shell needs the backtick. A full-screen terminal switches all three off, as above:
`window.console_key = window.explorer_key = window.profiler_key = None`.

#### Resizing a hosted program

To give the program another number of columns and rows, move the layer to a new Grid with
`resize_terminal` (section 4), then do what the new Grid and the PTY need. The mouse
callbacks belong to the Grid, not the layer, so they must be assigned to the new Grid again.
`to_cell` reads the global `grid`, so the function rebinds it.

```python
def resize_hosted(cols, rows):
    """resize_terminal (section 4) for the program on the PTY."""
    global grid
    grid = resize_terminal(term, grid, cols, rows)
    grid.on_scroll = on_scroll
    grid.on_click = on_click                       # mouse callbacks belong to the Grid
    grid.on_move = on_move
    width, height = cols * tex.sprite_width, rows * tex.sprite_height
    window.resolution = window.game_resolution = (width, height)
    fcntl.ioctl(fd, termios.TIOCSWINSZ, struct.pack("HHHH", rows, cols, width, height))
```

`resize_hosted(60, 20)` makes the window 600 x 420 pixels, and the program's `stty size`
prints `20 60`.

### 5.3 Reading on a background thread

A background thread may read the PTY instead of the `Timer`. The engine's general rule
applies: the read happens outside the frame lock, and only the `term.write()` goes inside
`with mcrfpy.lock():`. In the recipe above, replace `pump` and its `Timer` with:

```python
def reader():
    while True:
        select.select([fd], [], [])                # wait for output, outside the lock
        try:
            data = os.read(fd, 65536)
        except BlockingIOError:
            continue
        except OSError:                            # EIO: the program exited
            return
        if not data:
            return
        with mcrfpy.lock():                        # only the write goes inside
            term.write(data)


threading.Thread(target=reader, daemon=True).start()
mcrfpy.Timer("flush", lambda timer, runtime: flush_outbox(), 16)
```

This needs `import select` and `import threading`. A `Timer` still sends the buffered input,
since `to_child` can leave some behind. When `reader` returns, the program has exited: decide
what your game does then (the `Timer` version calls `mcrfpy.exit()`). See
[frame-lock.md](frame-lock.md) for the rules and what breaking them costs.

---

## 6. Keyboard

The complete wiring is two lines, `scene.on_key = term.key` and `scene.on_text = term.text`
(section 5.1 shows them in context).

`scene.on_key` receives `(key, state)`, which is the signature of `term.key(key, state=InputState.PRESSED, mods=None)`.
With `mods=None`, `key()` uses the modifiers held during the key event being handled. Pass a
str such as `"ctrl+shift"`, or an iterable of `"shift"`, `"ctrl"`, `"alt"`, `"super"`, to send a
key by hand.

**Each keystroke is sent once.** A key that types a character (a letter, digit, punctuation
or space) is sent by `text()`, from `on_text`, except when it is a Ctrl, Alt or Super
combination, or when the program has asked the Kitty keyboard protocol to report all keys.
Then `key()` sends it, and `text()` drops the text of that keystroke. AltGr (Ctrl+Alt typing
a character, on many keyboard layouts) is sent as the text it types.

| Call | Sends (default modes) |
|---|---|
| `term.key(mcrfpy.Key.UP)` | `ESC [ A` (`ESC O A` once the program turns on application cursor keys) |
| `term.key(mcrfpy.Key.ENTER)` | `\r` |
| `term.key(mcrfpy.Key.BACKSPACE)` | `0x7F` |
| `term.key(mcrfpy.Key.C, mods="ctrl")` | `0x03` |
| `term.text("hi")` | `hi` |

States and edge cases:

| Input | Result |
|---|---|
| `InputState.REPEATED` | encoded like a press: held keys repeat |
| `InputState.RELEASED` | nothing, unless the program asked for release events |
| `Key.UNKNOWN` (a dead key, a key the backend cannot name) | nothing |
| a modifier key alone (Shift, Ctrl, Alt, Super) | nothing |
| an unknown name in `mods` | `ValueError` |
| `text()` with a control character | `ValueError`: send keys with `key()` |

The keys reach `key()` only if nothing takes them first: see "Developer hotkeys" in section 5.2.

**Keeping some keys for yourself.** A terminal usually keeps a few keys: Shift+PageUp to
scroll the history, a paste hotkey. Handle them in your own `on_key` and pass the rest to
`term.key(key, state)`. Called from your handler, `key()` still uses the modifiers held during
the event, and still leaves typed characters to `text()`, so nothing is sent twice.
`mcrfpy.keyboard` tells you which modifiers are held. `mcrfpy.clipboard.get()` reads the
clipboard (section 9):

```python
def on_key(key, state):
    kb = mcrfpy.keyboard
    if kb.shift and key in (mcrfpy.Key.PAGE_UP, mcrfpy.Key.PAGE_DOWN):
        if state != mcrfpy.InputState.RELEASED:
            term.scroll_history(ROWS if key == mcrfpy.Key.PAGE_UP else -ROWS)
        return True
    if kb.ctrl and kb.shift and key == mcrfpy.Key.V:
        if state == mcrfpy.InputState.PRESSED:
            term.paste(mcrfpy.clipboard.get())
        return True
    term.key(key, state)          # everything else goes to the program
    return True


scene.on_key = on_key
```

`return True` consumes the key (#730): `scene.on_key` runs before any focused drawable, and a key
it does not consume goes on to the focused one ([input.md](input.md), section 7). With nothing
focused it makes no difference.

**Keys through a focused Grid.** The keyboard can reach the terminal through the Grid instead of
the scene. A focused drawable gets the keys and text that the scene's `on_key` and `on_text` do
not consume:

<!-- recipe: terminal_focus -->
```python
grid.on_key = term.key
grid.on_text = term.text
grid.focus()
```

Each keystroke is still sent once. The focus lasts until something else takes it: a press on a
drawable that takes no keys (one without `on_key` or `on_text`) **clears the focus**, and keys
then stop reaching the terminal. A press on the Grid focuses it again if the Grid also has an
`on_click`, such as the mouse wiring of section 7; otherwise call `grid.focus()` yourself. This
wiring suits a game with several terminals, or a terminal beside other widgets; the scene wiring
suits a terminal that owns the keyboard.

**Use one wiring, not both.** `term.key` and `term.text` return None, so as `scene.on_key` and
`scene.on_text` they consume nothing: with the Grid focused as well, every key is sent twice. The
guide's recipes are run by `tests/integration/input_guide_recipes_test.py`.

---

## 7. Mouse, wheel, focus and paste

### Mouse

`term.mouse(pos, button=None, state=None, mods=None)` reports a mouse event to the program.

- `pos` is a **cell** position, an `(x, y)` tuple or a `Vector`. Fractions address pixels inside the cell (the SGR
  pixel format reports them). A position outside the layer reports the nearest edge cell.
- `button` is a `MouseButton` or None.
- `state` is `PRESSED` or `RELEASED` for a press or release. None for motion. The layer
  remembers which buttons are held, so motion during a drag is reported with that button.
  `PRESSED` or `RELEASED` with `button` None raises `ValueError`.
- Nothing is sent while the program has mouse reporting off. Then a left drag selects text
  instead (section 9).

`term.scroll(pos, delta, mods=None)` reports the wheel. Its arguments are those of a drawable's
`on_scroll(pos, delta)` (#730), with `pos` a cell as for `mouse()`: `delta` is in notches, `+y`
up and `+x` right, and one wheel press (buttons 4 to 7) is sent per whole notch. Fractions of a
notch (a touchpad's) are kept, per axis, and added to the next call. Nothing is sent while
reporting is off, and the wheel never selects and is never swallowed (#573).

Nothing is wired for you. The Grid's mouse callbacks give **pixel** positions, so you convert
them. `grid.on_click(pos, button, state)` delivers presses and releases, `grid.on_move(pos)`
motion and `grid.on_scroll(pos, delta)` the wheel. Use these rather than `grid.on_cell_click`,
which gives whole cells: selection needs the position inside the cell.
A layer drawn with an `offset` (#701) is shifted by it on screen, so subtract it from the
cell `to_cell()` returns: `(x - term.offset.x, y - term.offset.y)`.

A press the Grid's `on_click` consumes (by returning `True`, #730) gives the Grid the **mouse
capture** (`mcrfpy.mouse.capture`, #590): until that button is released, its release and every motion reach `grid.on_click` and
`grid.on_move` wherever the pointer is, off the Grid included. Off the Grid the position converts
to a cell outside the layer, which `mouse()` reports as the nearest edge cell, so a drag past the
edge stops at the edge and the program always gets the release of a press it was sent.

**The wheel.** Nothing is bound to it. What it should do depends on the program, and three
read-only properties tell you which case you are in:

| Condition | The wheel should |
|---|---|
| `term.mouse_tracking` (the program asked for mouse events: modes 1000, 1002, 1003) | be forwarded with `scroll()` |
| `term.alt_screen and term.alternate_scroll` (a full-screen program, alternate scroll on) | send Up / Down keys with `key()` |
| otherwise | scroll the history: `term.scroll_history(3)` / `term.scroll_history(-3)` |

`alternate_scroll` is True by default. `mouse_tracking` does not count X10 mode (mode 9),
which does not report the wheel.

<!-- snippet: 513_terminal_mouse region=mouse -->
```python
def to_cell(pos):
    """Pixel position from a Grid mouse callback -> terminal cell, with fractions.
    Follows the grid's position (also inside a Frame), its zoom and its camera."""
    origin = grid.global_position
    x = (pos.x - origin.x - grid.w / 2) / grid.zoom + grid.center.x
    y = (pos.y - origin.y - grid.h / 2) / grid.zoom + grid.center.y
    return (x / term.texture.sprite_width, y / term.texture.sprite_height)


def on_scroll(pos, delta):
    if term.mouse_tracking:                        # the program asked for the mouse
        term.scroll(to_cell(pos), delta)
    elif delta.y and term.alt_screen and term.alternate_scroll:
        term.key(mcrfpy.Key.UP if delta.y > 0 else mcrfpy.Key.DOWN)
    elif delta.y:                                  # scroll the history
        term.scroll_history(3 if delta.y > 0 else -3)
    return True   # handled: the wheel goes no further


def on_click(pos, button, state):
    # Buttons: reported to the program if it asked, otherwise a left drag selects.
    term.mouse(to_cell(pos), button, state)
    return True   # handled: the press captures the mouse, so the drag's release comes here


def on_move(pos):
    term.mouse(to_cell(pos))


grid.on_scroll = on_scroll
grid.on_click = on_click
grid.on_move = on_move
```
<!-- /snippet -->

`to_cell` follows the grid's position (`global_position`, so a Grid inside a Frame works), its
`zoom` and its camera (`center`). `on_move` passes plain motion: during a drag the layer
reports the held button itself, which is what a program in button-event mode (mode 1002:
tmux, vim, mc, htop) needs.

### Focus

`term.focus(gained)` reports focus gained (`ESC [ I`) or lost (`ESC [ O`) to the program, and
only if it turned focus reporting on (mode 1004). The window's focus events reach the terminal
this way:

```python
mcrfpy.window.on_focus = lambda: term.focus(True)
mcrfpy.window.on_unfocus = lambda: term.focus(False)
```

`window.on_focus` and `window.on_unfocus` each take a callable with no arguments, or None, and
fire once per change of focus. `window.focused` is a read-only bool. A program that turned
mode 1004 on gets `ESC [ I` and `ESC [ O`.

A `TerminalLayer` is not a drawable and has no keyboard focus of its own. If a game has several
terminals, or the terminal is focused only while the player has clicked into it, wire each
terminal's keys through its Grid (section 6) and report the Grid's keyboard focus instead of, or
as well as, the window's: `grid.on_focus = lambda: term.focus(True)` and
`grid.on_unfocus = lambda: term.focus(False)` ([input.md](input.md), section 7).

### Paste

`term.paste(text, allow_unsafe=False)` sends text as a paste. If the program turned on
bracketed paste (mode 2004), the text is wrapped in the paste markers, so the program knows it
was pasted. Otherwise line breaks are sent as Enter.

Text that could run commands is refused: a line break while bracketed paste is off, or a
paste-end sequence inside the text. `paste()` then raises `ValueError` and sends nothing. Pass
`allow_unsafe=True` to send it anyway.

Control characters other than tab and line breaks are sent as spaces, with or without
`allow_unsafe`: `paste("a\x1b[Ab")` sends `a [Ab`. A carriage return counts as a line break.

For example, `term.paste("git status")` is sent as typed, and `term.paste("make\nmake install")`
raises `ValueError` unless the program has bracketed paste on.

`paste()` takes a string. `mcrfpy.clipboard.get()` reads the clipboard (see the hotkey in
section 6).

---

## 8. Scrollback

Lines that scroll off the top of the screen go into the *scrollback*, the history you can
scroll back through.

- `scrollback=` (constructor) is the number of lines asked for. It is approximate: history is
  trimmed a memory page at a time, and a page is about 570 rows at 80 columns (more when
  narrower). The layer holds at most `scrollback` rows or one page, whichever is larger, and
  up to one page fewer just after a trim: the default 1000 holds between about 430 and 1000
  rows at 80 columns. Ask for more than you need. `scrollback=0` keeps none.
- `term.scrollback_rows` is the number of rows held now.
- `term.scroll_history(rows)`: positive goes back into history, negative toward the live
  screen, clamped at both ends. (`term.scroll(pos, delta)` is the wheel, section 7.)
- `term.scroll_offset` is how far back the view is; 0 is the live screen. It is settable.
- While scrolled back, new output leaves the view where it is (`scroll_offset` grows by the
  lines added below it).
- `screen_text()` and `cursor` describe what is shown. `cursor` is None while the cursor is
  scrolled out of view.
- The alternate screen (used by full-screen programs) has no history: `scroll_history()` does nothing
  there, and does not raise.

**`scroll_on_input`** (default True) returns a scrolled-back view to the live screen when you
type to the program. Only input that sends bytes to the program does this:

| Returns the view to live (sets `scroll_offset` to 0) | Does not |
|---|---|
| a key press or repeat that sends bytes | a modifier key alone (it sends nothing) |
| `text()` | key releases, mouse motion, `focus()` |
| a `paste()` that is sent | wheel steps |
| | the layer's own drawing: `print()`, `move()`, `clear()`, `set()`, `fill()`, ... |
| | `scroll_history()` and assigning `scroll_offset` |
| | new program output |

A mouse button press while the program has mouse reporting on and the view is scrolled back
is swallowed: it is not sent and the view stays where it is (its release and the motion with
it are swallowed too). With `scroll_on_input = False`, nothing returns the view and nothing is
swallowed.

---

## 9. Selecting and copying

Selection works on the terminal's cells through `mouse()`, so the mouse wiring of section 7
is all it needs (with `on_output` set).

- A left-button drag selects when the program has mouse reporting off.
- With reporting on, a Shift + left-button drag selects, and the program is sent none of it.
- A cell joins the selection once the pointer passes its middle.
- The drag works on what is shown, so scrolled-back history is selectable.
- A Shift + left press extends the selection there is to the pressed cell (a drag from there
  keeps extending it); with no selection it starts one, as a plain press does. With reporting
  on, a Shift press is already the selection override, so it extends the same way.
- A drag past the edge of the layer stops at the edge. There is no autoscroll, and no
  double-click word selection or triple-click line selection: nothing depends on how fast you
  click.
- Selected cells are drawn with foreground and background swapped.

<!-- snippet: 513_terminal_mouse region=select -->
```python
def on_select(text):
    # The engine does not write the system clipboard: hand the text to your own code.
    status.text = f"selected: {text!r}"


term.on_select = on_select
```
<!-- /snippet -->

`term.on_select(text)` is called when a drag that selected something ends, with the selected
text. It runs inside the `mouse()` call that delivered the release; an exception from it
propagates out of that call, and the selection stays. A click without a drag selects nothing
and calls nothing.

`term.selected_text()` returns the selection as text: a soft-wrapped line comes out as one
line, rows end in newlines, trailing blanks are removed. It returns `''` for a selection of
blank cells and None when nothing is selected. It is read from the cells at the time of the
call. `term.clear_selection()` removes the selection.

| Keeps the selection | Clears it |
|---|---|
| output elsewhere on the screen | a press of any mouse button except the wheel |
| `scroll_history()`: the selection moves into history with its rows | input typed to the program (a key that sends bytes, `text()`, `paste()`) |
| `resize()`: it reflows with its rows | `clear_selection()` |
| output that rewrites selected cells (they stay selected, with the new text) | a full terminal reset (RIS) |
| | a switch to or from the alternate screen |

**Copying.** `on_select` receives the selected text as a `str`, so the clipboard's `set` can be
the callback itself:

```python
term.on_select = mcrfpy.clipboard.set
```

`mcrfpy.clipboard` is the system clipboard on desktop, an in-process store when run with
`--headless`, and the browser's clipboard on the web, where `get()` sees text copied outside the
page once the user pastes it into the canvas (see [web-parity-matrix.md](web-parity-matrix.md)).

**A drag released outside the Grid** ends there (#590): the Grid holds the mouse capture from
the press (section 7), so the release reaches `mouse()`, at the nearest edge cell, and
`on_select` is called with the text as for any release.

If the window never receives the release (some platforms drop it when the pointer leaves the
window), the engine delivers it to the Grid itself: at the next press of that button (before the
press, at the last position it knew) or when the window loses focus. `mouse()` keeps one rule of
its own, for a caller that drops releases: a left press during a drag ends the drag where the
layer last saw it, as a release there would have, before the press is handled.

---

## 10. Drawing from Python

Game code can draw into the terminal next to a program's output: a status line, a HUD, a
border.

`term.print(text, pos=None, fg=None, bg=None, bold=False, italic=False, underline=False, blink=False, inverse=False, strike=False, faint=False)`
draws text in one of two ways:

| | At the cursor (`pos=None`) | Placed (`pos=(x, y)`) |
|---|---|---|
| Where | at the terminal's cursor, which moves past the text | at the cell `pos` |
| Wraps and scrolls | yes, as program output does | never: each line is clipped at the right edge |
| Afterwards | the cursor is after the text | the cursor and everything else are as they were |

Colours (`fg`, `bg`) are a `Color`, an `(r, g, b)` tuple, a colour name such as `"green"`, or a
palette index 0 to 255, or a `"#rrggbb"` string. A tuple or `Color` with an alpha other than
255 raises `ValueError`. Attributes apply to that text only. Text may hold newlines and tabs;
any other control character raises `ValueError` (send raw sequences with `write()`).

The other drawing calls:

| Call | Does |
|---|---|
| `term.move(pos)` | moves the cursor |
| `term.clear()` | resets attributes, erases the screen, cursor home |
| `term.clear_line(y=None)` | erases one line; cursor and attributes kept |
| `term.set(pos, ch)`, `term[x, y] = ch` | writes one character at a cell |
| `term.fill(ch)`, `term.fill_rect(pos, size, ch)` | writes one character over the layer or a rectangle |

`move()`, `clear_line(y)` and `at()` raise `IndexError` for a cell outside the layer.

`set`, `fill`, `fill_rect` and `layer[x, y] =` take **a one-character str**, `term.set(pos, "#")`,
or a tile index of the atlas. A str is written exactly as `print(ch, pos=pos)` writes it: a
character the atlas lacks draws the box tile, `screen_text()` and `selected_text()` return the
character, and an atlas that has it shows it once swapped in. A wide character takes two cells
and raises `ValueError` at the last column; a str that is not one character (use `print()` for
text), a control character or a zero-width one raises `ValueError` too. A tile index writes the
character of that glyph, in its face (a bold tile prints bold). A terminal cell holds a
character, so unlike on a `TileLayer`, `-1` raises `ValueError`, and so do the white tile (1),
an index past the atlas and the box tile (0), which stands for no particular character. So
`term.set(pos, term.texture.index(ch))` works only for a character the atlas has (`index()`
returns 0 for one it lacks); `term.set(pos, ch)` works for any.

<!-- snippet: 514_terminal_hud region=hud -->
```python
# Placed drawing: print(pos=), set(), fill_rect() and clear_line() write at
# absolute cells and leave the program's cursor, colours and modes as they were.
term.fill_rect((0, 11), (40, 1), "─")
term.print(" HP 12/20 ", pos=(2, 11), fg="black", bg="green")
term.print(" Depth 3 ", pos=(28, 11), inverse=True)
term.set((39, 0), "#")
term[38, 0] = "#"                               # the same, as an item assignment

# The program carries on where it was:
term.write("ls\r\n")
```
<!-- /snippet -->

**Placed drawing does not disturb the program.** `print(pos=)`, `set`, `fill`, `fill_rect`,
`apply_*` and `clear_line` save and restore everything a program relies on: the cursor, the
pen (colours and attributes), character sets, origin, insert and autowrap modes, margins, an
open hyperlink, the character that REP repeats, and the program's own saved cursor (ESC 7 /
CSI s). They use no sequence the program uses.

**It never splits a program's sequence.** If the program's last `write()` stopped in the
middle of a control sequence, your drawing waits and is applied as soon as that sequence
completes in a later `write()`. Reads show it only from then.

**A placed cell lasts until the program overwrites it or scrolls it away.** On a screen whose
program keeps printing (a shell), a HUD scrolls off with the text. Redraw it after each
output, or put it on a second layer or a `Frame` over the Grid.

### Reading the screen

<!-- snippet: 514_terminal_hud region=read -->
```python
row0 = term.screen_text().split("\n")[0]       # the text of the top row
tile = term.at(39, 0)                           # the tile a cell shows
codepoint, bold, italic = term.texture.glyph(tile)
cursor = term.cursor                            # (x, y); None while scrolled out of view
```
<!-- /snippet -->

| Member | Returns |
|---|---|
| `screen_text()` | the text shown, one line per row, trailing blanks removed |
| `at(pos)`, `term[x, y]` | the tile index a cell shows; -1 for no text; the right half of a wide glyph is index + 1 |
| `cursor` | `(x, y)`, or None while the cursor is scrolled out of view. Still a position while the program hides the cursor (`cursor_visible` False). |
| `cursor_style` | `'block'`, `'bar'`, `'underline'` or `'block_hollow'`, as the program asked |
| `cursor_visible` | whether the program shows the cursor |
| `title` | the window title the program set (OSC 0 / OSC 2) |
| `edit()` | a context manager giving a read-only `(rows, cols)` int32 view of the tile indices; writing through it fails (`TypeError` from a memoryview, `BufferError` from a consumer that asks for a writable buffer) |

---

## 11. Colours, cursor, blink

| Member | Meaning |
|---|---|
| `ignore_colors` | False (default). True draws every cell in the default colours; the cells keep their own (SGR, palette, truecolour), so False brings them back, output written meanwhile included. Inverse, the selection swap and faint still apply. |
| `background` | None (default): cells with the default background draw nothing, so what is under the layer shows. A `Color`: drawn for those cells, and reported to a program that asks (OSC 11). Explicit background colours always draw. |
| `palette` | the 256-colour palette in use, as 256 `Color`s; assign 256 colours to replace it, None to restore the built-in one |
| `show_cursor` | whether the layer draws the cursor at all (default True) |
| `blink_interval` | seconds per blink phase on the engine clock (default 0.5); None draws blinking text and cursor steady |

The layer draws underline in five styles (single, double, curly, dotted, dashed, in the SGR 58
underline colour if the program set one), strike-through, overline, inverse, faint and blink,
and reverse video for the whole screen (DECSCNM).

---

## 12. What the terminal answers

A program learns about its terminal by sending queries and reading the replies. The layer
answers these through `on_output`, and honours these modes:

| Feature | Sequences | Reply or effect (default atlas, 40 x 10 terminal) | Test |
|---|---|---|---|
| Cursor position | `CSI 6n` | `ESC [ row ; col R` | `tests/unit/terminal_layer_test.py` |
| Device attributes | `CSI c`; `CSI > c` | `ESC [ ? 62 ; 22 c`; `ESC [ > 1 ; 0 ; 0 c` | `CSI c`: `terminal_layer_test.py`; `CSI > c`: not in a test |
| Size in cells and pixels | `CSI 14t`, `16t`, `18t`, `19t` | `CSI 18t` gives `ESC [ 8 ; 10 ; 40 t`; `CSI 14t` gives `ESC [ 4 ; 210 ; 400 t` | `tests/regression/issue_571_terminal_size_query_test.py` |
| In-band size reports | mode 2048 | the size at once, and again after `resize()` or a new `texture` | `issue_571_*`, `issue_576_terminal_resize_test.py`, `issue_570_terminal_texture_flush_test.py` |
| Colour queries | OSC 10, 11, 12 | default foreground, `background`, cursor colour | `terminal_layer_test.py` |
| Palette | OSC 4 | palette entries set and queried | `terminal_layer_test.py` |
| Window title | OSC 2; OSC 0 | `title`, at most 1024 bytes kept | OSC 2: `terminal_layer_test.py`; OSC 0: not in a test |
| Mouse reporting | modes 1000, 1002, 1003 | `mouse_tracking`; `mouse()` sends reports | `issue_574_terminal_mode_props_test.py`, `issue_573_scroll_on_input_test.py` |
| Mouse formats | X10 (default), 1005, 1006, 1015, 1016 | `mouse()` sends in the chosen format | 1006, 1015: `terminal_layer_test.py`; X10, 1005, 1016: not in a test |
| Focus reports | mode 1004 | `focus()` sends `ESC [ I` / `ESC [ O` | `terminal_layer_test.py` |
| Bracketed paste | mode 2004 | `paste()` wraps the text in `ESC [ 200 ~` ... `ESC [ 201 ~` | `terminal_layer_test.py` |
| Alternate screen | modes 1049; 47, 1047 | `alt_screen` | 1049: `issue_574_*`; 47, 1047: not in a test |
| Alternate scroll | mode 1007 | `alternate_scroll` | `issue_574_terminal_mode_props_test.py` |
| Application cursor keys | mode 1 | `Key.UP` sends `ESC O A` | `terminal_layer_test.py` |
| Kitty keyboard protocol | `CSI > flags u`, including "report all keys" | `key()` and `text()` encode for it | `issue_564_terminal_key_text_wiring_test.py`, `issue_565_terminal_protocol_items_test.py` |
| Synchronized output | mode 2026 | reads show the frame held on screen until the program ends the hold, or after 1 second of engine time | `terminal_layer_test.py`, `terminal_layer_render_test.py` |

Every reply above was also checked by hand on the 0.4.0 development build; "not in a test"
means only that.

The Kitty graphics protocol is switched off, and the layer does not claim sixel graphics: a
program cannot draw images in it.

---

## 13. Performance

- The layer draws one vertex array per 64 x 64-cell chunk, all from the one atlas. The cursor
  is drawn over the cached chunks.
- `write()` only parses. Cells are copied from the emulator lazily: when the layer is drawn,
  and before a read (`screen_text()`, `at()`, ...). Many writes between two frames cost one
  copy.
- An idle terminal costs nothing to draw, and blinking costs nothing while nothing blinks.
- `term.chunk_repaints` counts the chunk textures the layer has repainted, for checking that
  output repaints only what changed.
- Read a PTY in 64 KiB chunks until `BlockingIOError` each tick (section 5.2).

To measure on your machine, run the benchmark (parse throughput in MB/s, and the frame cost
of scrolling, of a one-cell change, of an idle terminal and of panning):

```bash
cd build && xvfb-run -a -s "-noreset" ./mcrogueface --headless --exec ../tests/benchmarks/terminal_layer_bench.py
```

Headless, `mcrfpy.step()` does not render; a screenshot does. The benchmark takes screenshots
to time rendering.

---

## 14. Limits

- **No text shaping.** A cell draws its base character. Combining marks, emoji ZWJ sequences
  and other grapheme clusters are kept by the emulator (`screen_text()` returns `e` followed by
  U+0301 intact) but are not composed on screen. There are no ligatures (#589).
- **No colour glyphs and no images.** `from_font` rejects colour bitmap glyphs, so colour
  emoji fonts do not work. The Kitty graphics protocol is off and sixel is not offered. A
  character the atlas lacks draws the box tile.
- **Selection:** no autoscroll while dragging, no word or line selection.
- **On the web, `clipboard.get()` sees outside text only after a paste** (#680). Text copied in
  another tab or app reaches `get()` when the user pastes it (Ctrl+V, Cmd+V) into the canvas; a
  paste button of your own cannot read it.
- **A terminal has no focus of its own** (#591). The window's focus, or its Grid's keyboard focus
  (#730), reaches `focus()` only through the callbacks you wire (section 7).
- **No window-resize callback.** A terminal does not follow the window by itself; to change its
  size, call your own resize code (section 4).
- **Changing the font takes two assignments** (#594): `term.texture` and `grid.texture`
  (section 4).
- **`codepoints` items are checked one by one** (#593): a multi-character str inside the list
  raises `ValueError` instead of being taken as its characters (section 3).
- **`scrollback` is approximate, and can hold fewer rows than asked** (#599). History is
  trimmed a page at a time: the default 1000 can hold as few as about 430 rows at 80 columns
  (section 8). You cannot bound history to an exact number of lines.

---

## 15. Platforms

| | Linux | Windows | Web (WebAssembly) |
|---|---|---|---|
| `TerminalLayer` | yes | yes, the same code (libghostty-vt linked statically) | yes: screen text, query replies, key encoding, cell colours and the transparent default background are tested; selection, scrollback, resize and other atlases are not yet tested there |
| `Texture.from_font` | yes, needs a display | yes, needs a display | the default atlas is tested; fonts must be preloaded assets |
| Hosting an OS program on a PTY | yes (section 5.2) | not provided: Python has no `pty` module on Windows, so a console program needs ConPTY through your own code; there is no recipe and no test | no: no processes, no PTY |
| Reading on a background thread | yes | yes | no: single-threaded |

On the web, `mcrfpy.clipboard.set()` writes the browser's clipboard (a refusal is printed on
stderr, since the browser answers later), and a paste into the canvas puts the pasted text where
`get()` reads it before your Ctrl+V handler runs. `get()` never asks the browser, so there is no
permission prompt; text copied outside the page is not seen until it is pasted. `window.on_focus` and `window.on_unfocus` use
the same events on the web; that path is not yet tested there.

On the web, the "program" is Python running in the page (the shape of section 5.1), or bytes
from a WebSocket that your page supplies.

---

## 16. API at a glance

Full signatures and docstrings are in the generated [API reference](API_REFERENCE_DYNAMIC.md).

| Topic | `TerminalLayer` members |
|---|---|
| Construction | `TerminalLayer(name, z_index, texture, grid_size, grid, scrollback, on_output)`, `name`, `z_index`, `visible`, `grid`, `grid_size`, `texture` |
| Program output and size | `write`, `on_output`, `resize` |
| Input | `key`, `text`, `mouse`, `scroll`, `paste`, `focus` |
| Program modes (read-only) | `mouse_tracking`, `alt_screen`, `alternate_scroll`, `title` |
| Scrollback | `scroll_history`, `scroll_offset`, `scroll_on_input`, `scrollback`, `scrollback_rows` |
| Selection | `on_select`, `selected_text`, `clear_selection` |
| Drawing | `print`, `move`, `clear`, `clear_line`, `set`, `fill`, `fill_rect`, `apply_threshold`, `apply_ranges`, `layer[x, y] = index` |
| Reading | `screen_text`, `at`, `layer[x, y]`, `edit`, `cursor`, `cursor_style`, `cursor_visible` |
| Appearance | `background`, `palette`, `show_cursor`, `blink_interval`, `ignore_colors` |
| Performance | `chunk_repaints` |

Related engine APIs the guide uses: `mcrfpy.window.on_focus`, `mcrfpy.window.on_unfocus`,
`mcrfpy.window.focused` (section 7); `mcrfpy.clipboard.get()`, `mcrfpy.clipboard.set(text)`
(sections 6 and 9).

| Topic | `Texture` members |
|---|---|
| Building | `from_font`, `sprite_width`, `sprite_height` |
| Coverage | `missing`, `clipped`, `variant_missing`, `variant_clipped`, `variants` |
| Tiles | `index`, `glyph`, `is_wide`, `box_tile`, `white_tile` |
| Metrics | `ascent`, `underline_position`, `underline_thickness`, `strikethrough_position`, `strikethrough_thickness` |

### From C++

Everything above is also reachable from C++ without Python, which is how the native widgets
([widgets.md](widgets.md)) and the engine's console use terminals: `TerminalLayer` has native
sinks (`output_sink`, `select_sink`, `error_sink`), input methods (`keyInput`, `textInput`,
`mouseInput`) and `setIgnoreColors`; `mcrf::TerminalWriter` (`src/TerminalWriter.h`) builds
styled output without escape strings; `mcrf::buildFontAtlas` (`src/FontAtlas.h`) makes the
atlas. A Python `on_output` or `on_select`, when set, takes precedence over the native sink.
From Python nothing changes: a layer with no `on_output` still refuses input (section 5).

### History

The terminal system was built in these issues: #550 (TerminalLayer), #564 (keyboard wiring),
#565 (protocol items), #567 (the program's saved cursor), #570 (texture flushes size reports),
#571 (size queries), #572 (input needs `on_output`), #573 (`scroll_on_input`), #574 (mode
properties and the wheel), #575 and #576 (sizing and resize), #577 (selection), #578
(`from_font` cell), #579 (`cell_size` follows `grid.texture`), #588 (attach is atomic),
#595 (motion reports the held button), #596 (`mouse()` checks its arguments), #597 (`set()`
takes a character), #598 (no unreachable key error), #600 (the engine font has all of code
page 437; `Texture.cp437()`), #590 (mouse capture: a drag released outside the Grid
completes), #651 (a layer in a grid is collected like any drawable: no leak through `on_output`).

Open: #589 (text shaping), #593 (multi-character strs
in `codepoints`), #594 (font change takes two assignments), #599 (scrollback below the number
asked for).
