# Widgets: buttons, text, panels, scrolling and trees

McRogueFace 0.7 has native widgets (issue #730): `Button`, `TextInput`, `TextArea`, `Panel`,
`ScrollView` and `TreeView`, with `TreeNode` for the trees and `Theme` for their looks. They
are drawables like `Frame` or `Caption`: you put them in a scene's `children` or a Frame's,
move and hide them the same way, and their input follows the rules of [input.md](input.md).
The engine's own console and explorer are built from the same classes.

The widgets are **experimental** in 0.7: their API can still change before 1.0.

Every code block in this guide runs: `tests/integration/widgets_guide_recipes_test.py`
executes each one, then drives it with `mcrfpy.automation` the way a player would and checks
what the text says.

| I want to | Read |
|---|---|
| change the colours or font of every widget, or of one | section 1 |
| a clickable icon, an on/off switch, a tooltip | section 2 |
| a one-line text field, a command line | section 3 |
| show program output, a chat log | section 4 |
| an editor, Python syntax colours | section 5 |
| a window that can be moved, minimized and closed | section 6 |
| a panel that stays inside the window, lays out its content on resize | section 6 |
| a list longer than the screen | section 7 |
| a tree: files, an inventory, a scene graph | section 8 |
| turn a click position into a widget's own coordinates | section 9 |

Text widgets and trees draw their text with a font atlas built when they are made, and the
desktop build needs a display to build one (as for any drawing, #451): a test that makes them
runs under Xvfb, as the test suite does.

---

## 1. Theme

Colours, metrics and the font of every widget come from a `Theme`. **`mcrfpy.theme` is the
global one**: every widget without a theme of its own reads it, and so does the engine's
console. It is **read live**: a change shows on the next frame, in widgets that already exist.
A widget made with `theme=` reads that theme instead, also live; `font=` and `font_size=` on
a widget override the theme's for that widget only.

<!-- recipe: theme -->
```python
scene = mcrfpy.Scene("theme_demo")
mcrfpy.current_scene = scene

mcrfpy.theme.button_bg = (40, 40, 120)          # every button that has no theme of its own

danger = mcrfpy.Theme(button_bg=(150, 30, 30), button_bg_hover=(190, 40, 40))
save = mcrfpy.Button(pos=(20, 20), size=(80, 32), icon="Save")
delete = mcrfpy.Button(pos=(120, 20), size=(80, 32), icon="Del", theme=danger)
scene.children.extend([save, delete])
```

`save` is blue and `delete` red. Setting `mcrfpy.theme.button_bg` again recolours `save` at
the next frame; `delete` follows only `danger`.

`Theme()` starts from the defaults (a dark scheme); keyword arguments set fields by name, and
an unknown name is a `TypeError`. `theme.copy()` makes an independent copy,
`theme.update(other)` sets every field from another theme (to restore a copy) and
`theme.reset()` puts the defaults back. `mcrfpy.theme` itself cannot be replaced, only
changed: keep a `copy()` to undo your changes.

The fields (each documented in `help(mcrfpy.Theme)`, all writable):

| Field | What it colours or sets |
|---|---|
| `font`, `font_size` | the text of every widget (`None`: `mcrfpy.default_font`; 16 px) |
| `padding`, `outline_thickness` | space inside panels, buttons and text fields; outline width (px) |
| `caret_blink`, `tooltip_delay` | seconds per caret blink phase (0: steady); seconds of hover before a tooltip |
| `text`, `text_muted`, `error`, `accent` | plain text; placeholders and tree details; errors; highlights |
| `selection_bg`, `caret` | selected text; the caret |
| `panel_bg`, `panel_outline`, `panel_outline_focused` | a Panel's body and outline |
| `title_bg`, `title_bg_focused`, `title_text`, `title_text_focused` | a Panel's title bar |
| `input_bg`, `input_bg_focused`, `input_outline`, `input_outline_focused` | text fields (TextInput, TextArea, TreeView) |
| `button_bg`, `button_bg_hover`, `button_bg_pressed`, `button_bg_toggled` | a Button's background in each state |
| `button_icon`, `button_icon_toggled` | a Button's icon |
| `tooltip_bg`, `tooltip_text` | tooltips |
| `scrollbar`, `scrollbar_thumb` | ScrollView bars |
| `tree_row_selected_bg`, `tree_row_selected_bg_unfocused`, `tree_row_hover_bg` | TreeView rows |
| `tree_expander`, `tree_guide`, `tree_python_marker` | TreeView arrows, guide lines, the marker of rows backed by a Python object |
| `syntax_keyword`, `syntax_keyword_constant`, `syntax_soft_keyword`, `syntax_builtin`, `syntax_definition`, `syntax_string`, `syntax_number`, `syntax_comment`, `syntax_op`, `syntax_prompt` | Python syntax colours (section 5) |
| `ansi` | 16 colours: palette 0-15 of the text widgets' terminals (`ESC[31m` and friends) |

`panel_bg` and `input_bg` are translucent by default, so the game shows through.

---

## 2. Button

A `Button` draws an icon (usually one glyph) centred on a box. A left press and release over
it calls `on_press()`. With `toggle=True` the press first flips `toggled` and calls
`on_toggle(toggled)`; `toggled_icon` is drawn while it is on. Setting `toggled` from code does
not call `on_toggle`. `tooltip` is shown after `theme.tooltip_delay` seconds (0.5) of hover,
below the pointer, above everything in the scene; it is not in `children`.

<!-- recipe: button -->
```python
scene = mcrfpy.Scene("toolbar")
mcrfpy.current_scene = scene
log = []

sound = mcrfpy.Button(pos=(20, 20), icon="\u25d0", toggled_icon="\u25cb", toggle=True,
                      tooltip="Sound on/off", on_toggle=lambda on: log.append(("muted", on)))
run = mcrfpy.Button(pos=(60, 20), icon="\u25b6", tooltip="Run",
                    on_press=lambda: log.append("run"))
command = mcrfpy.TextInput(pos=(100, 20), size=(300, 28))
scene.children.extend([sound, run, command])
```

`size` left out fits the icon plus `theme.padding`. Hovering `sound` for half a second shows
"Sound on/off" (`sound.tooltip_shown` is then `True`); moving off, pressing or scrolling hides
it. **A press on a Button leaves the keyboard focus where it is**: with the text field focused,
clicking `run` presses it and you keep typing in the field. Nothing depends on how fast you
click.

The button's own `on_click` runs before its handling: a truthy return for the press means it
does nothing with that click. On a `draggable` button the drag takes the left button: it is
moved, not pressed.

The engine's icons are glyphs of its font (`assets/McRogueFaceMono-Regular.ttf`), so they need
no image: close `\u2715`, minimize `\u2212`, restore `\u2750`, copy `\u2398`, paste `\u2397`,
run `\u25b6`, submit `\u23ce`, clear `\u232b`, colour `\u25d0` / `\u25cb`, lock `\u25a3` /
`\u25a2`, smaller / larger `\u2296` / `\u2295`.

---

## 3. TextInput

A `TextInput` is one line of editable text. A click places the caret and focuses it; drag or
Shift+click selects; Left/Right (Ctrl: by word), Home/End, Backspace/Delete (Ctrl: by word),
Ctrl+A/C/X/V, Ctrl+Z and Ctrl+Y / Ctrl+Shift+Z edit (Cmd instead of Ctrl on macOS). **Enter
calls `on_submit(text)`: a truthy return accepts** the line (it is recorded in the history and
the field clears); a falsy one refuses it and the text stays. Up and Down recall the last
`history` accepted lines. Tab and Escape are never the field's, so your scene can use them.

<!-- recipe: text_input -->
```python
scene = mcrfpy.Scene("prompt")
mcrfpy.current_scene = scene
commands = []


def run_command(line):
    if not line.strip():
        return False             # refused: nothing happens, the text stays
    commands.append(line)
    return True                  # accepted: recorded in the history, the field clears


prompt = mcrfpy.TextInput(pos=(20, 700), size=(600, 28), placeholder="type a command",
                          history=20, on_submit=run_command)
scene.children.append(prompt)
```

`text` reads and sets the line; `cursor` is the caret's column and `selection` the selected
`(start, end)`, both in code points; `on_change()` runs after every change of the text.
`placeholder` is drawn in `theme.text_muted` while the field is empty. Your own `on_key` /
`on_text` on the field run before its editing: a truthy return means it does nothing with
that key or text.

---

## 4. TextArea as a log

`TextArea(log=True)` is a scrollback: `write()` appends output. It is drawn by a terminal, so
ANSI escape sequences work (colours, bold, cursor motion, clears), a lone `\n` starts a new
line, long lines wrap and re-wrap when the width changes, and old lines scroll into a history
of `scrollback` lines. The player drags to select, Shift+clicks to extend, presses Ctrl+A to
select everything and Ctrl+C to copy; the wheel and PageUp/PageDown scroll the history.
`log` is fixed when the widget is made.

<!-- recipe: log -->
```python
scene = mcrfpy.Scene("messages")
mcrfpy.current_scene = scene
messages = mcrfpy.TextArea(log=True, pos=(20, 20), size=(500, 200))
scene.children.append(messages)

messages.write("You enter the crypt.\n")
messages.write("The \x1b[31mskeleton\x1b[0m hits you for \x1b[1m3\x1b[0m damage.\n")
```

`messages.text` is everything written, as plain text (escape sequences removed); it is
read-only, and `clear()` empties the log. `scroll` is how many rows the view is scrolled back
(0: the newest output). While the view is at the bottom, new output scrolls it along
(`follow_tail`); output that arrives while the player has scrolled back never moves the view.
`color=False` draws every cell in `theme.text`, keeping the colours, so `True` brings them
back. Palette colours 0-15 come from `theme.ansi`; 24-bit colours (`ESC[38;2;r;g;bm`) stay as
written.

---

## 5. TextArea as an editor

`TextArea()` (the default, `log=False`) is an editor. The keys are those of a TextInput, plus
Up/Down, PageUp/PageDown, Ctrl+Home/End (the document), Enter (keeps the indentation),
Tab / Shift+Tab (indent / dedent by four) and **Ctrl+Enter, which calls `on_submit(text)`**.
`text` is the whole document, lines separated by `\n`; `cursor` is `(line, col)` and
`selection` `((line, col), (line, col))`; `wrap=False` scrolls long lines sideways instead of
wrapping them; `editable=False` makes it read-only (selecting and copying still work).

`syntax="python"` colours the text as Python with the `theme.syntax_*` colours, and Enter after
a `:` indents four more. The colours are those of the Python REPL (`_colorize`): the same tags,
and keywords and the names being defined drawn bold, as `_colorize` draws them (the bold is
fixed by the renderer, not a theme field).

<!-- recipe: editor -->
```python
scene = mcrfpy.Scene("editor")
mcrfpy.current_scene = scene
ran = []


def run_source(source):
    ran.append(source)
    return True


editor = mcrfpy.TextArea(pos=(20, 20), size=(600, 300), syntax="python",
                         text="def greet(name):\n    return 'hi ' + name\n",
                         on_submit=run_source)
scene.children.append(editor)
```

`TextArea.highlight(text, syntax="python")` returns the colouring the editor draws, as
`(start, end, tag)` spans in code points, without making a widget: use it to colour text
elsewhere, or in tests.

<!-- recipe: highlight -->
```python
spans = mcrfpy.TextArea.highlight("if x: return None  # done")
tags = [tag for start, end, tag in spans]
```

`tags` is `['keyword', 'op', 'keyword', 'keyword_constant', 'comment']`.

---

## 6. Panel

A `Panel` is a window with a title bar. Put drawables in **`panel.content`**, an ordinary
`Frame` below the title bar that clips its children and follows the panel's size.

- **Any left press inside the panel raises it** above its siblings (its `z_index` goes above
  theirs), even a press that a child takes for itself (the child still gets it).
  `raise_on_press=False` turns that off; `bring_to_front()` does it from code.
- **A left press on the title bar** (or the body background) **focuses the panel**; with
  `focus_target` set, the keyboard goes on to that drawable (a TextArea, a TreeView), and keys
  it does not take bubble up to the panel. **A left drag on the title bar moves the panel.**
- **A right click on the title bar minimizes or restores it** (`minimized`, `on_minimize`).
  Minimized, only the title bar is drawn and hit, `size` reports it and `expanded_size` keeps
  the size to restore. A right click on the body is not the panel's: it passes on.
- **The close button** calls `on_close()`; unless that returns `True`, the panel hides
  (`visible = False`). `close()` does the same from code.
- **`resizable=True`** shows a grip (◢) in the bottom-right corner; a left drag on it resizes
  the panel, live. The top-left corner stays, the size stops at the title bar plus one row
  (and, on the engine overlay, at the window's edge), and `content` follows. The grip sits
  above the content, so it works even when a child fills the body; it is hidden while the
  panel is minimized.

There is no double-click anywhere: nothing depends on how fast you click. The title bar is
drawn in `title_bg_focused` while the panel or something in it has the focus
(`panel.focus_within`), else in `title_bg`. `buttons` adds your own title-bar buttons, left of
minimize and close; `closable` and `minimizable` show or hide those two.

<!-- recipe: panel -->
```python
scene = mcrfpy.Scene("windows")
mcrfpy.current_scene = scene

notes = mcrfpy.Panel(pos=(100, 100), size=(400, 260), title="Notes", resizable=True)
editor = mcrfpy.TextArea(pos=(4, 4), size=(390, 200), parent=notes.content)
notes.focus_target = editor      # a click on the panel sends the keyboard to the editor
clear = mcrfpy.Button(icon="\u232b", tooltip="Clear", on_press=editor.clear)
notes.buttons = (clear,)
scene.children.append(notes)

inventory = mcrfpy.Panel(pos=(450, 150), size=(300, 300), title="Inventory",
                         on_close=lambda: print("inventory closed"))
scene.children.append(inventory)
```

`inventory` starts on top of `notes`. Clicking anywhere in `notes` raises it; a click on its
title bar also lets you type into `editor` straight away; dragging the title bar moves the
window; a right click there folds it to its title bar and another unfolds it. The close button
of `inventory` prints and hides it. Dragging the grip in the corner of `notes` resizes it.

### Keeping a panel inside, and laying out its content

**`on_resize(size)`** is called after every change of a panel's size: a drag of the grip, an
assignment of `size`, `w`, `h` or `expanded_size`, or a re-fit (below). `size` is a `Vector`, the
panel's whole size, title bar included (the expanded size, also while minimized). It is called
once per change: never for the size the panel was made with, for an assignment of the size it
already has, or for minimizing and restoring (`on_minimize` reports those). Like the input
callbacks it can be a property or a method of a `Panel` subclass, which is the natural place to
lay out what is in `content`.

**`keep_inside=True`** keeps a panel inside its container: the box `align` uses, so its
parent's own box or, for a panel directly in a scene, the game resolution. When that is
resized (`frame.size = ...`, `mcrfpy.window.game_resolution = ...`), a panel that ended up
partly outside is moved back in, then shrunk if it is larger, never below its minimum size (the
title bar and one row); when even that does not fit, its top-left corner stays visible at the
container's top-left. A re-fit never grows a panel back. Turning `keep_inside` on re-fits at
once, and the panel's own drags, by the title bar and by the grip, stop at the container's
edges. The default is `False`: a game panel stays where you put it. A parent that is rotated
(#812) turns the panel with it; the re-fit happens in the parent's own, unrotated box.

The developer tools' panels always re-fit inside the window when it is resized, and when they
are opened again after the window shrank.

<!-- recipe: panel_refit -->
```python
scene = mcrfpy.Scene("sidebar")
mcrfpy.current_scene = scene

class Sidebar(mcrfpy.Panel):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.body = mcrfpy.Frame(pos=(4, 4), size=(1, 1), fill_color=(40, 40, 60),
                                 parent=self.content)
        self.on_resize(self.size)     # lay out the starting size too: it is not a change

    def on_resize(self, size):
        # the content is the body below the title bar
        self.body.size = (size.x - 8, size.y - self.title_height - 8)

side = Sidebar(pos=(600, 100), size=(300, 400), title="Log", resizable=True,
               keep_inside=True)
scene.children.append(side)
```

Dragging the grip of `side` grows `body` with it, but not past the right edge of the game
resolution. Making the game resolution smaller moves the panel back inside it, and shrinks it
(and `body`) when it no longer fits.

---

## 7. ScrollView

A `ScrollView` is a `Frame` whose children are scrolled and clipped: add children as to a
Frame, at their positions in the content. The wheel scrolls them and, when the view cannot
scroll further that way, **passes the wheel on**, so nested views chain. The scrollbars' thumbs
can be dragged (`scrollbars`: `"auto"`, where the content overflows, `"always"` or `"never"`).
`scroll` is the offset in pixels, writable and clamped to `[0, max_scroll]`; `content_size` is
the children's extent; `scroll_to(drawable)` scrolls the least that shows a drawable inside
the view. Children are hit-tested where they are drawn, so a scrolled-out child takes no clicks.

<!-- recipe: scroll_view -->
```python
scene = mcrfpy.Scene("spells")
mcrfpy.current_scene = scene
chosen = []
book = mcrfpy.ScrollView(pos=(20, 20), size=(260, 200), fill_color=(20, 20, 30))
scene.children.append(book)



def choose(n):
    def on_click(pos, button, action):
        if action == mcrfpy.InputState.PRESSED:
            chosen.append(n)
        return True
    return on_click


for i in range(30):
    row = mcrfpy.Frame(pos=(0, i * 32), size=(240, 30), fill_color=(40, 40, 60))
    row.children.append(mcrfpy.Caption(text=f"Spell {i}", pos=(8, 6)))
    row.on_click = choose(i)
    book.children.append(row)

book.scroll_to(book.children[12])     # row 12 shown at the bottom of the view
```

`book.content_size` is `(240, 958)`. One notch of the wheel down scrolls the rows up; a click
lands on the row drawn under the pointer.

---

## 8. TreeView and TreeNode

A `TreeView` shows a tree of `TreeNode`s, one row per visible node, with guides, expander
arrows, optional check boxes, icons and a muted detail after the label. A `TreeNode` is not a
drawable: it is the data. A node has at most one parent, and `children` is list-like with
move semantics (appending a node moves it from its old parent; a cycle is refused). Changing a
node (`text`, `detail`, `checked`, `color`, `bold`, children) repaints every view that shows
it. `data` holds any object of yours.

**The mouse.** A left click selects a row; on its expander it expands or collapses the node
instead, and on its check box it toggles `checked` and calls `on_check(node, checked)`; neither
changes the selection. **A right click on a row selects and activates it**
(`on_activate(node)`, on the release over the same row). The wheel scrolls three rows a notch,
and passes at an end. A click focuses the view.

**The keyboard** (while focused). Up/Down, Home/End and PageUp/PageDown move the selection;
Right expands, or enters the first child; Left collapses, or goes to the parent; keypad `*`
expands everything below; Space toggles the check box; **Enter activates**. When
`on_activate` returns a falsy value (or is not set), Enter toggles the expansion instead and a
right click passes on to the ancestors.

**Lazy children.** `lazy=True` shows an expander before the node has children. Its first
expansion calls the view's `on_expand(node)` first, which can fill `node.children`; a node
left empty becomes a leaf. A raise in `on_expand` cancels the expansion (and fails the run, as
any callback exception does by default).

**The selection** is the view's own state, at most one node:

- **Only the user changes it, and only the user's changes call `on_select(node)`**: a left or
  right click on a row, the arrow keys, Home/End, PageUp/PageDown.
- `view.selected = node` selects from code: it expands the node's ancestors and scrolls it into
  view, and does not call `on_select`.
- Collapsing an ancestor keeps the selection, hidden. The keyboard then moves from its nearest
  visible ancestor.
- **When the selected node leaves the tree** (it or an ancestor is detached or removed),
  **nothing is selected**: `selected` is `None`, and `on_select` is not called. The view does
  not pick another node for you.
- With nothing selected, Up/Down/Home/PageUp/PageDown select the first row and End the last.

<!-- recipe: tree -->
```python
scene = mcrfpy.Scene("inventory")
mcrfpy.current_scene = scene
events = []

sword = mcrfpy.TreeNode("Sword", detail="1d8")
potion = mcrfpy.TreeNode("Potion", detail="x3", checked=False)
chest = mcrfpy.TreeNode("Chest", lazy=True)
bag = mcrfpy.TreeNode("Bag", children=[sword, potion])
root = mcrfpy.TreeNode(children=[bag, chest])


def open_chest(node):
    if node is chest and len(chest.children) == 0:
        chest.children.extend([mcrfpy.TreeNode("Gold"), mcrfpy.TreeNode("Key")])


def use(node):
    events.append(("use", node.text))
    return True                  # handled: Enter does not also toggle the row


view = mcrfpy.TreeView(pos=(20, 20), size=(300, 240), root=root,
                       on_select=lambda node: events.append(("select", node.text)),
                       on_activate=use, on_expand=open_chest,
                       on_check=lambda node, on: events.append(("check", node.text, on)))
scene.children.append(view)
view.expand(bag)
```

The rows are Bag, Sword, Potion, Chest. Clicking Sword selects it (`("select", "Sword")`);
Enter or a right click uses it; clicking Chest's arrow fills and opens the chest. After
`sword.detach()`, `view.selected` is `None`, with no `on_select`.

`show_root=True` shows the root as a row (by default its children are the top level);
`indent` is the cells per level and `guides=False` hides the guide lines. `expanded(node)`,
`expand(node, all=False)`, `collapse(node, all=False)`, `reveal(node)` (expand its ancestors
and scroll to it), `scroll_to(node)` and `scroll_row` drive the view from code, and
`visible_rows` counts the rows of the expanded tree. **`node_at(pos)` takes game
coordinates**, as `on_click` receives them (section 9).

---

## 9. Coordinates

Every position a callback receives (`on_click`, `on_move`, `on_scroll`, the `automation`
functions) is in **game coordinates**: the window's pixels at 1024x768, before any window
scaling. Every drawable's `pos` is in its **parent's** coordinates. Two methods on every
drawable convert between them with the exact transform the click test uses: every ancestor's
position, rotation and origin, a ScrollView's scroll, a Grid's camera and the scene's `pos`.

- `drawable.to_local(pos)`: a game point in the drawable's own space, where `(0, 0)` is its
  top-left (and `origin` is at `pos`), turned with it and with every turned ancestor (#812);
- `drawable.to_global(pos)`: the inverse;
- `drawable.global_position` and `global_bounds` go through the same transform (in 0.6 they
  added up the parents' positions and ignored scrolling and `scene.pos`).

Text widgets count in cells: `cell_size` is one character cell in pixels, and the cells start
`theme.padding` pixels inside the widget's top-left corner. Columns and the caret positions
of `cursor` and `selection` count code points.

<!-- recipe: coordinates -->
```python
scene = mcrfpy.Scene("coords")
scene.pos = (10, 0)
mcrfpy.current_scene = scene
pane = mcrfpy.ScrollView(pos=(100, 100), size=(200, 100))
card = mcrfpy.Frame(pos=(20, 300), size=(50, 50))
pane.children.append(card)
pane.children.append(mcrfpy.Frame(pos=(0, 0), size=(10, 600)))   # content to scroll through
scene.children.append(pane)
pane.scroll = (0, 280)

where = card.to_global((0, 0))   # the card's corner on screen
back = card.to_local(where)      # (0, 0) again
```

`where` is `(130, 120)`: the pane's 100 plus the card's 20 plus the scene's 10 across, and
100 + 300 - 280 down. A click at `where` reaches the card.

---

## 10. Dragging, focus and the other input rules

The widgets follow the input rules of [input.md](input.md):

- `draggable = True` on any drawable, widgets included, makes a left drag move it
  ([input.md](input.md), section 3). A press a widget acts on keeps its action (a TreeView row
  selects, a scrollbar scrolls, a Panel's title-bar buttons press) and any other press drags;
  a Button or a TextArea acts on every press, so on a draggable one the drag wins.
- A text widget or a TreeView takes the keyboard focus when clicked; a Button never does.
  `scene.on_key` sees every key first ([input.md](input.md), section 7): once a widget is
  focused, return `True` from it for the keys your scene owns.
- The callbacks that report a result (`on_press`, `on_toggle`, `on_change`, `on_select`,
  `on_check`, `on_expand`, `on_collapse`, `on_minimize`) are not input handlers: their return
  value is not read. Three are read, as described above: `on_submit` (truthy accepts),
  `on_activate` (truthy handles) and `on_close` (truthy keeps the panel).

On the web build the widgets work as on the desktop, the clipboard included: copy and cut reach
the browser's clipboard, and Ctrl+V pastes text copied in another tab or app (see the Clipboard
row of [web-parity-matrix.md](web-parity-matrix.md)).
