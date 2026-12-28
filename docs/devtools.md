# Developer tools: the console, the code editor and the scene explorer

McRogueFace has three developer tools, drawn over the game in the game's own window:

- the **console**, a Python prompt that runs in your game's `__main__`;
- the **code editor**, for running more than a line at once;
- the **scene explorer**, a tree of every scene, its drawables and its grids' entities.

They are built from the engine's own widgets ([widgets.md](widgets.md)) and work the same on
the desktop and on the web. They are never part of your game: they are not in `scene.children`,
`mcrfpy.find()` or `mcrfpy.find_all()`, not in `automation.screenshot()` or
`window.screenshot()`, and they create no `Timer`, animation or scene.

## Opening and closing

| Key (default) | Property | Opens |
|---|---|---|
| `` ` `` (Grave) | `mcrfpy.window.console_key` | the console |
| F4 | `mcrfpy.window.explorer_key` | the scene explorer |

The key cycles: a closed tool opens with the keyboard focus; an open tool that does not have the
focus takes it; a tool that has the focus closes. Each panel also has a close button (✕) and a
minimize button; right-click a title bar to minimize. Drag the title bar to move a panel and the
corner grip (◢) to resize it. When the window shrinks, a panel left partly outside it is moved
back in, and shrunk if it no longer fits (never below its title bar and one row); a tool opened
again after the window shrank is fitted the same way.

A closed tool keeps its state: the console's output and history, the editor's text, the
explorer's expanded rows. Nothing is saved between runs.

Set a hotkey to `None` to give the key to your game, or to another key to move it. Two tools
cannot share a key (`ValueError`).

## Enabling and disabling

```text
mcrfpy.set_dev_console(False)   # every tool closes; Grave and F4 reach the game
mcrfpy.set_dev_console(True)    # the hotkeys open the tools again
```

If your game never calls it, the tools are enabled whenever there is a window (desktop and web)
and disabled under `--headless`. A headless test that drives the tools calls
`mcrfpy.set_dev_console(True)` first. Call `set_dev_console(False)` to ship a game without them.

## Keys and focus

While a tool has the keyboard focus it takes **every** key and text event: letters, F-keys,
arrows, modifiers, and the releases of keys you were already holding. Your `scene.on_key`,
`scene.on_text` and focused drawable see none of them, and `mcrfpy.keyboard` holds nothing, so
typing into the console never moves your player. Two things still work while a tool is focused:
the tools' hotkeys, and **Esc**, which gives the keyboard back to the game and leaves the tool
open.

A mouse press anywhere outside the tools also gives the keyboard back, and that press still
reaches your scene whether the scene uses it or not. Clicks and the mouse wheel on a tool never
reach the scene.

Under the cookbook launcher, Esc and F1 belong to the focused tool first; with no tool focused
they are the launcher's, as usual.

## The console

Type a line and press Enter. It runs in `__main__`, the module your game's main script runs as,
so your game's globals are there:

```text
>>> player.x
12
>>> player.x = 20
>>> def heal(n):
...     player.hp += n
...
>>> heal(5)
```

- An incomplete statement (`def`, `if`, a line ending in `:`) continues on a `... ` prompt; an
  empty line runs the block. An expression's value is printed and kept in `_`.
- Every line runs exactly once. An error prints a traceback and the game goes on.
- Up and Down recall earlier lines (1000 are kept). Tab inserts four spaces. Ctrl+C (Cmd+C on
  macOS) with nothing selected drops the line and any open block. PageUp and PageDown scroll the
  output, as does the wheel; running a line jumps back to the bottom.
- `print()` and anything written to `sys.stdout` or `sys.stderr` during the line is shown; stderr
  in red. Tracebacks are coloured. Output that other threads write later appears too.
- Drag across the output to select it; Ctrl+C copies the selection.
- `sys.exit()` typed at the console ends the game as it would from your script.

The title-bar buttons:

| Button | Does |
|---|---|
| ⊖ ⊕ | smaller / larger text in every tool (8 to 32 pixels; the size is in the console's title) |
| ◐ / ○ | colours on / off (the `NO_COLOR` environment variable starts it off) |
| ⎘ | copy the selection, or all the output |
| ⌫ | clear the output |
| ✎→ | put the selection, or all the output, in the code editor |
| ✎ | open / close the code editor |
| ≡ | open / close the scene explorer |

Things to know:

- A long-running line freezes the game until it returns; there is no KeyboardInterrupt.
- The console never ends the run. When a line makes one of your game's callbacks raise (for
  example `scene.activate()` running your `on_enter`, or setting a `TextArea`'s `text` running its
  `on_change`), the traceback is printed in the log and the game goes on, even with the default
  `exit_on_exception`. Only while the line runs: a `Timer` the line created raises later, from
  the game loop, and that still ends the run. `sys.exit()`, typed or raised by such a callback,
  still exits.
- `mcrfpy.step()` typed at the console raises `RuntimeError`: frames do not nest.
- Under the cookbook launcher, `__main__` is the launcher's module, not the running entry's.

## The code editor

Opened with the console's ✎ (or ✎→). Write any amount of Python and press Ctrl+Enter (Cmd+Enter
on macOS) or ▶ to run it: it is echoed into the console line by line, run once in `__main__`
(as one expression if it is one, as statements otherwise), and its output goes to the console.
The text stays, so you can edit and run it again.

- Python syntax colours are on; ¶ turns them off and on.
- ⌫ clears the text; Ctrl+Z brings it back (so does it after ✎→).
- Tab and Shift+Tab indent and dedent; Enter keeps the indentation.

The editor is shown only while the console is: closing the console hides it, and opening the
console brings it back if it was open.

## The scene explorer

A tree of every scene, sorted by name, with the current scene in bold. Under each scene are its
drawables (a Frame's children, a Panel's parts, a Grid's children and then its entities). The
row's detail shows child and entity counts; • marks an object your Python code holds.

- Click a row, or use Up/Down, Home/End, PageUp/PageDown, to select it: the pane below describes
  it. For an object your code holds, that is its `repr()` (an exception from your `__repr__` is
  shown as text); otherwise its type, address, position and size.
- The check box (click it, or press Space) shows and hides a drawable (`visible`).
- Right / Left expand and collapse; keypad `*` expands everything below.
- Enter or a right click on a scene makes it the current scene at once. On a drawable or an
  entity it binds the object in `__main__` as `_x` and prints `_x = <repr>` in the console, so
  you can inspect and change it there.
- ↻ re-reads the tree and re-describes the selected row. With ☑ on (the default), the tree is
  also re-read twice a second while the explorer is open; ☐ turns that off.

The explorer never runs your code except for that `repr()` on selection and the `_x` binding.

## Not yet

These are tracked as follow-up issues: scrollbars on the output and the tree; a multi-line paste
into the console (it becomes one line today); Tab completion; saving positions, text size and
history between runs; a Python API to open the tools or write to the console.
