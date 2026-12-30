# Input: clicks, hover, the wheel, keys and focus

This guide describes how McRogueFace delivers mouse and keyboard input to your drawables and
scenes: which drawable an event reaches, in what order, and how a handler stops it. It applies
from 0.7 (issue #730). Section 10 lists what changed from 0.6.

Every code block in this guide runs: `tests/integration/input_guide_recipes_test.py` executes
each one and then sends it real input events through `mcrfpy.automation`, the way a player
would, and checks the result.

| I want to | Read |
|---|---|
| make a button inside a panel | sections 1 and 2 |
| drag something | section 3 (`draggable` for the plain case) |
| click cells of a map | section 4 |
| highlight what the mouse is over | section 5 |
| zoom or scroll with the wheel | section 6 |
| type into a text field | section 7 |
| rotate a drawable | section 8 |
| turn a click position into a drawable's own coordinates | section 3 (positions) |
| use the native widgets (buttons, text fields, panels, trees) | [widgets.md](widgets.md) |
| port a 0.6 game | section 10 |

---

## 1. The event model in one table

| Event | Callback | Who gets it | Can a handler stop it? |
|---|---|---|---|
| mouse press, release | `on_click(pos, button, action)` | the topmost drawable under the pointer with a click handler, then each ancestor | yes: return a truthy value |
| a press on a Grid cell | `on_cell_click(cell_pos, button, action)` | the Grid, before its own `on_click` | yes |
| wheel | `on_scroll(pos, delta)` | the topmost drawable under the pointer with `on_scroll`, then each ancestor | yes |
| pointer motion | `on_enter(pos)`, `on_exit(pos)`, `on_move(pos)`; `on_cell_enter`, `on_cell_exit` | the topmost drawable under the pointer with a hover handler, and its ancestors | no |
| key | `scene.on_key(key, action)`, then `on_key(key, action)` | the scene, then the focused drawable, then each ancestor | yes |
| typed text | `scene.on_text(text)`, then `on_text(text)` | as keys | yes |
| focus change | `on_focus()`, `on_unfocus()` | the drawable gaining or losing the focus | no |

`pos` is always in game (window) coordinates. A callback is a property (`frame.on_click = f`)
or a method of a Python subclass (`def on_click(self, pos, button, action)`); an instance's
property wins over its class's method.

---

## 2. The return rule

**A handler that returns a truthy value consumes the event. `None` or `False` lets it go on.**
This holds for `on_click`, `on_cell_click`, `on_scroll`, `on_key` and `on_text`, on drawables and
on scenes. A handler that raises an exception also counts as consumed: an ancestor never handles
an event its child failed on. Hover and focus callbacks cannot consume anything; their return
value is not read.

An event that is not consumed **bubbles**: it goes to the target's parent, then that drawable's
parent, up to the scene. A drawable with no handler for the event is skipped.

<!-- recipe: bubble -->
```python
scene = mcrfpy.Scene("menu")
panel = mcrfpy.Frame(pos=(20, 20), size=(300, 200))
button = mcrfpy.Frame(pos=(20, 20), size=(120, 40), fill_color=(60, 90, 160))
panel.children.append(button)
scene.children.append(panel)
mcrfpy.current_scene = scene
log = []


def on_button(pos, btn, action):
    if action == mcrfpy.InputState.PRESSED:
        log.append("button")
    return True                  # handled: the panel never sees a click on the button


def on_panel(pos, btn, action):
    if action == mcrfpy.InputState.PRESSED:
        log.append("panel")      # returns None: the click would go on to the panel's parent


button.on_click = on_button
panel.on_click = on_panel
```

A click on the button logs `button`; a click on the panel beside it logs `panel`. Without
`return True` in `on_button`, a click on the button would log both.

A `lambda` returns its expression's value, which decides for you:
`lambda pos, b, a: log.append(pos)` returns `None` (the event goes on), while
`lambda pos, b, a: a == PRESSED and select()` returns `False` for every release and whatever
`select()` returns for a press. Write a `def` when it matters.

---

## 3. Clicks and the mouse capture

### Which drawable gets the click

The engine hit-tests the scene from the top down, exactly as it draws:

- a drawable is hit where it is drawn: its shape (a Circle's disc, a Line's thick segment, an
  Arc's ring), its rotation and its `origin` included (section 8);
- children are above their parent, and among siblings a higher `z_index` is above;
- children are drawn and hit in their parent's local space, so a turned parent turns its
  children with it (section 8);
- a drawable that is not `visible`, and everything inside it, takes no input;
- children outside a Frame drawn through a texture (`clip_children=True`, `cache_subtree`, a
  shader), or outside a Grid, cannot be hit there; children outside a plain Frame can;
- the scene's `pos` moves the hit-test as it moves the drawing, and a scene with
  `visible = False` takes no pointer input.

The click goes to the **topmost drawable that has a click handler** (`on_click`, or for a Grid
`on_cell_click`). A drawable with no click handler is transparent to clicks, even if it is drawn
on top. This is **per kind**: a drawable that has only hover handlers does not block clicks, and
one that has only `on_click` does not block hover or the wheel. There is no "click-through"
property: to let clicks through a drawable, give it no click handler; to block them, give it one
that returns `True`.

<!-- recipe: modal -->
```python
scene = mcrfpy.Scene("game")
mcrfpy.current_scene = scene
clicks = []
board = mcrfpy.Frame(pos=(0, 0), size=(400, 300))
board.on_click = lambda pos, button, action: clicks.append("board")
scene.children.append(board)

# A dialog over the board: the dim backdrop swallows every click, so the board
# underneath cannot be clicked while the dialog is open.
backdrop = mcrfpy.Frame(pos=(0, 0), size=(400, 300), fill_color=(0, 0, 0, 128))
backdrop.on_click = lambda pos, button, action: True
ok = mcrfpy.Frame(pos=(150, 120), size=(100, 40), parent=backdrop)
ok.on_click = lambda pos, button, action: clicks.append("ok") or True
scene.children.append(backdrop)
```

### The capture

**A press that a handler consumes captures the mouse** for that drawable. Until every button it
took is released, the press and release events go to it alone (they do not bubble), and every
motion reaches its `on_move`, wherever the pointer is, off the drawable and off the window
included. `mcrfpy.mouse.capture` is the drawable holding it, or `None`. A press that nobody
consumes captures nothing, so its release is an ordinary click on whatever is under the pointer.

A drag therefore returns `True` from the press:

<!-- recipe: drag -->
```python
scene = mcrfpy.Scene("drag")
token = mcrfpy.Frame(pos=(40, 40), size=(32, 32), fill_color=(200, 160, 40))
scene.children.append(token)
mcrfpy.current_scene = scene
grab = None


def on_click(pos, button, action):
    global grab
    if button != mcrfpy.MouseButton.LEFT:
        return False
    if action == mcrfpy.InputState.PRESSED:
        grab = (pos.x - token.x, pos.y - token.y)
        return True              # consumed: the token now has the mouse capture
    grab = None                  # the release, wherever the pointer is
    return True


def on_move(pos):
    if grab:
        token.pos = (pos.x - grab[0], pos.y - grab[1])


token.on_click = on_click
token.on_move = on_move
```

### `draggable`: the same drag with no code

Setting `draggable = True` on any drawable gives it exactly that gesture. A left press that
reaches it unconsumed (its `on_click` returned a falsy value, or it has none) is consumed, so it
takes the capture; while the button is held it follows the pointer, in its parent's coordinates,
keeping the grabbed point under the pointer; the release ends the drag. A draggable drawable is
never click-through. Your handlers still see everything: `on_click` gets the press and the release
(the drop), and can veto the drag by returning `True` from the press; `on_move` runs after each
move, so it can clamp. There are no bounds unless you add them. A child that consumes its own
press keeps the press; a child that passes it lets the press bubble up, so a draggable panel is
dragged by its title bar and still has working buttons. The widgets follow the same rule: a press
a widget acts on keeps its action (a `TreeView` row selects, a `ScrollView` scrollbar scrolls, a
`Panel`'s title-bar buttons press) and any other press drags. A `Button` or a `TextArea` acts on
every press, so on a draggable one the drag takes the left button: it is moved, not pressed or
selected, by the mouse.

<!-- recipe: draggable -->
```python
scene = mcrfpy.Scene("draggable")
panel = mcrfpy.Frame(pos=(100, 100), size=(200, 120), fill_color=(40, 40, 60))
title = mcrfpy.Caption(text="Drag me", pos=(8, 4))
close = mcrfpy.Frame(pos=(176, 4), size=(16, 16), fill_color=(160, 60, 60))
panel.children.append(title)
panel.children.append(close)
scene.children.append(panel)
mcrfpy.current_scene = scene
panel.draggable = True
closed = []
close.on_click = lambda pos, button, action: closed.append(action) or True   # a button: consumes


def keep_on_screen(pos):
    panel.x = min(max(panel.x, 0), 1024 - panel.w)
    panel.y = min(max(panel.y, 0), 768 - panel.h)


panel.on_move = keep_on_screen
```

A release the window never receives is delivered to the holder at the last known position, on
the next press of that button or when the window loses focus. Making another scene current releases the capture: the holder gets the
release of each button it held.

### A press seen on the way: `Panel` raising

One thing happens to a press before the handlers run: a `Panel` (a native widget,
[widgets.md](widgets.md)) that contains the press raises itself above its siblings, even when
a child inside it (a text field, a title-bar button) consumes the press. The child still gets
the press, and the return rule is unchanged; only the panel's `z_index` moves. A panel made with
`raise_on_press=False` does not do this.

### Positions: game coordinates, `to_local` and `to_global`

Every position a handler receives is in game coordinates; every drawable's `pos` is in its
parent's. `drawable.to_local(pos)` turns a game point into the drawable's own space (`(0, 0)` is
its top-left, and `origin` is at its `pos`) and `drawable.to_global(pos)` does the reverse, with exactly the
transform the hit test uses: each ancestor's position, rotation and origin, a `ScrollView`'s
scroll, a Grid's camera and `scene.pos`. `global_position` and `global_bounds` use the same
transform; `global_bounds` takes the drawable's own shape through it, so under turned parents
it is the box of what is drawn, as tight as `bounds` (#812). [widgets.md](widgets.md), section 9, has a tested example.

---

## 4. Grids

A click on a cell of a Grid runs `on_cell_click(cell_pos, button, action)` first. The Grid's own
`on_click` runs only if the cell handler returned a falsy value, and then the click bubbles to the
Grid's ancestors as usual. A click that bubbles up from a child drawable of the Grid reaches
`on_click` only. A consumed press, in either handler, captures the mouse for the Grid.

<!-- recipe: grid_cells -->
```python
scene = mcrfpy.Scene("map")
grid = mcrfpy.Grid(grid_size=(10, 8), pos=(0, 0), size=(160, 128),
                   texture=mcrfpy.default_texture)
scene.children.append(grid)
mcrfpy.current_scene = scene
units = {(2, 3): "knight", (5, 1): "archer"}
selected = []


def on_cell_click(cell, button, action):
    if action != mcrfpy.InputState.PRESSED:
        return None
    unit = units.get((int(cell.x), int(cell.y)))
    if unit is None:
        return None              # no unit here: the view's on_click gets the click
    selected[:] = [unit]
    return True                  # handled: on_click does not run


def on_click(pos, button, action):
    if action == mcrfpy.InputState.PRESSED:
        selected.clear()         # a click on empty ground deselects


grid.on_cell_click = on_cell_click
grid.on_click = on_click
```

`grid.hovered_cell` is the cell under the pointer, or `None`. The Grid keeps it current even
with no cell handlers, and it is already the new cell inside `on_cell_enter(cell_pos)` and
`on_cell_exit(cell_pos)` (None in the last exit). A drawable with a hover handler that covers
the Grid takes the pointer off its cells. The wheel never reaches `on_cell_click`: in the Grid's
`on_scroll`, read `hovered_cell`.

A Grid's own `children` are placed in grid-world pixels and take its camera: they pan with
`center`, turn with `camera_rotation` and grow with `zoom` (grid contents are pixel-scaled,
#812), and they are hit where they are drawn. UI that must keep its size on screen goes in a
sibling Frame ([grid-coordinate-spaces.md](grid-coordinate-spaces.md)).

---

## 5. Hover

Each pointer motion hit-tests the scene for **hover**: the topmost drawable under the pointer
that has a hover handler (`on_enter`, `on_exit` or `on_move`) is hovered, and so are its
ancestors. Drawables without hover handlers above it do not block it (they are hovered too, if
they contain the pointer). `drawable.hovered` says whether a drawable is hovered; it is already
updated when the callbacks run.

- `on_enter(pos)` fires when a drawable becomes hovered, outermost first.
- `on_exit(pos)` fires when it stops being hovered, deepest first: the pointer moved off, a
  drawable with a hover handler now covers it, it was hidden or removed (noticed at the next
  pointer event), the pointer left the window, or the scene stopped being current.
- `on_move(pos)` fires for every motion while it is hovered, and for the holder of the mouse
  capture wherever the pointer is.

Hover cannot be consumed: every hovered drawable gets its callbacks.

<!-- recipe: hover -->
```python
scene = mcrfpy.Scene("hover")
button = mcrfpy.Frame(pos=(20, 20), size=(120, 40), outline_color=(255, 255, 0))
scene.children.append(button)
mcrfpy.current_scene = scene


def on_enter(pos):
    button.outline = 2


def on_exit(pos):
    button.outline = 0


button.on_enter = on_enter
button.on_exit = on_exit
```

---

## 6. The wheel

The wheel calls `on_scroll(pos, delta)`. `delta` is a `Vector` in notches, as floats (a touchpad
gives fractions): `+y` is up, `+x` is right, and only one axis is non-zero in an event (a
diagonal turn is two events). It goes to the topmost drawable under the pointer that has
`on_scroll`, then bubbles until a handler returns a truthy value. The wheel never captures the
mouse, never moves hover or focus, and never reaches `on_click`.

<!-- recipe: scroll -->
```python
scene = mcrfpy.Scene("zoom")
grid = mcrfpy.Grid(grid_size=(20, 15), pos=(0, 0), size=(320, 240),
                   texture=mcrfpy.default_texture)
scene.children.append(grid)
mcrfpy.current_scene = scene


def on_scroll(pos, delta):
    if not delta.y:
        return False             # a horizontal turn goes on to the parent
    grid.zoom = max(0.5, min(4.0, grid.zoom * 1.25 ** delta.y))
    return True


grid.on_scroll = on_scroll
```

`automation.scroll(n, pos)` turns the wheel in tests: `n > 0` is up, and with `horizontal=True`
`n > 0` is right.

---

## 7. Keys, text and focus

**Every key goes to the scene first.** `scene.on_key(key, action)` runs for every key event
while the scene is current; a truthy return consumes the key. Otherwise the key goes to the
scene's **focused drawable**: its `on_key(key, action)`, then each ancestor's, until one returns a
truthy value. A press, its repeats and its release are routed separately. Typed text follows the
same path through `scene.on_text(text)` and the drawables' `on_text(text)`, except that the text
of a keystroke whose key `scene.on_key` consumed never reaches the focused drawable (a hotkey
such as "i" does not also type an "i").

**Every press gets its release, focus loss included.** A window that loses focus never hears
about the keys released while it is in the background, so they are released when the focus
goes: every key still held gets one `RELEASED`, routed exactly as a real release would be (the
scene, then the focused drawable; a key the developer tools took stays theirs). These arrive
before `window.on_unfocus()` runs. Ordinary keys come first, with `mcrfpy.keyboard`'s modifiers
as they were held; then the modifier keys themselves, each clearing its own modifier. A
`RELEASED` handler that presses another key (`automation.keyDown`) gets that key's release too,
before `on_unfocus()`. A handler that makes another scene current during these releases sends
the rest to the new scene, as real releases after a switch go. When the player comes back with
a key still down, its real release is not delivered a second time, and the key is not
"repeating": the next event of it is a `PRESSED`. So a hold-to-act control (start on `PRESSED`,
commit on `RELEASED`) needs no `on_unfocus` handler of its own to avoid getting stuck.

**A release the focus loss caused reads `mcrfpy.window.focused` as `False`.** Every one of them
(the keys' releases above and the mouse capture's, section 3), on every platform and on the web
for both a canvas and a window blur, is delivered after the window is already unfocused, and
`on_unfocus()` comes after them all. A release the player really made while the window had the
focus reads `True`. So a control that should *cancel* rather than act when the player switches
away tells the two apart in its own handler:

<!-- recipe: hold_cancel -->
```python
scene = mcrfpy.Scene("pour")
mcrfpy.current_scene = scene
poured, cancelled = [], []


def on_key(key, action):
    if key != mcrfpy.Key.SPACE:
        return False
    if action == mcrfpy.InputState.RELEASED:
        if mcrfpy.window.focused:
            poured.append("pour")        # the player let go
        else:
            cancelled.append("cancel")   # the window lost the focus with Space held
    return True


scene.on_key = on_key
```

On the web the game reads its keys from the page's canvas, so the window's focus is the
canvas's: a click on another element of the page (a text field, the playground's editor) is a
focus loss as alt-tab is, with its releases and `on_unfocus()`, and `mcrfpy.window.focused` is
`False` until the canvas is clicked again (`on_focus()`), even though the browser window still
has the focus.

**How long a key was held** is a difference of the engine's own counters, `mcrfpy.metrics`:
save them at the `PRESSED` and subtract at the `RELEASED`. `current_frame` counts frames, windowed
or under `step()`; a key pressed and released between the same two frames was held 0 frames.
`simulation_time_ms` is the simulation clock, the one timers run on: in a windowed game each frame
advances it by its `dt`, so it is the duration in play; headless only `step()`/`advance()` move it,
so in a test it is the deterministic duration. `runtime` is wall-clock seconds, for comparison. No
`Timer` and no `time.monotonic()` is needed, and a read builds no dict (`get_metrics()` has them all
at once).

<!-- recipe: hold_time -->
```python
scene = mcrfpy.Scene("charge")
mcrfpy.current_scene = scene
metrics = mcrfpy.metrics
pressed_at = {}   # key -> (frame, simulated ms, wall seconds) at its PRESSED
holds = []        # (frames, simulated ms, wall seconds) for each release


def on_key(key, action):
    if action == mcrfpy.InputState.PRESSED:
        pressed_at[key] = (metrics.current_frame, metrics.simulation_time_ms, metrics.runtime)
    elif action == mcrfpy.InputState.RELEASED and key in pressed_at:
        frame, sim_ms, seconds = pressed_at.pop(key)
        holds.append((metrics.current_frame - frame,
                      metrics.simulation_time_ms - sim_ms,
                      metrics.runtime - seconds))
    return False


scene.on_key = on_key
```

Each scene has at most one focused drawable, `scene.focused`. It changes:

- when the player presses a mouse button: the press focuses the deepest drawable under the
  pointer that has a click handler **and** `on_key` or `on_text`. A press anywhere else clears the
  focus. (A drawable that should take the focus but has nothing to do on a click gives itself an
  `on_click` that returns `True`.) A press on a `Button` leaves the focus where it is, so clicking
  a toolbar button keeps typing in the text field;
- from code: `drawable.focus()`, `drawable.unfocus()`, `scene.focused = drawable` or `None`;
- when the focused drawable is removed or hidden: the focus ends at the next key, press, or read
  of `focused`.

`on_unfocus()` runs on the drawable losing the focus, then `on_focus()` on the one getting it. A
scene remembers its focus while another scene is current: leaving it runs `on_unfocus()`, coming
back runs `on_focus()`. There is no Tab traversal; move the focus from your own `on_key`.

<!-- recipe: text_field -->
```python
scene = mcrfpy.Scene("form")
mcrfpy.current_scene = scene


class TextField(mcrfpy.Frame):
    def __init__(self, **kwargs):
        super().__init__(**kwargs)
        self.label = mcrfpy.Caption(text="", pos=(4, 4))
        self.children.append(self.label)

    def on_click(self, pos, button, action):
        return True              # with on_text, this lets a click focus the field

    def on_text(self, text):
        self.label.text += text
        return True

    def on_key(self, key, action):
        if key == mcrfpy.Key.BACKSPACE and action != mcrfpy.InputState.RELEASED:
            self.label.text = self.label.text[:-1]
            return True
        return False             # other keys go on to the parent

    def on_focus(self):
        self.outline = 2

    def on_unfocus(self):
        self.outline = 0


name = TextField(pos=(20, 20), size=(200, 28))
scene.children.append(name)


def on_key(key, action):
    if key == mcrfpy.Key.ESCAPE and action == mcrfpy.InputState.PRESSED:
        scene.focused = None     # the scene sees every key before the field does
        return True
    return False


scene.on_key = on_key
```

A scene handler that returns `None` for keys it acts on is harmless while nothing is focused,
which was every scene before 0.7. Once a game focuses a widget, `scene.on_key` must return
`True` for the keys it owns, or the widget sees them too. The cookbook launcher relies on this:
its handler is the entry scene's `on_key` and returns `True` for Esc and F1, so no entry, and no
widget an entry focuses, ever sees them.

A `TerminalLayer` is keyboard-driven through either the scene or a focused Grid: see
[terminal.md](terminal.md), section 6.

**The developer tools come first.** The console, its code editor and the scene explorer
([devtools.md](devtools.md)) sit above every scene. While one of them has the keyboard focus it
takes every key and every text event, F-keys, arrows and releases included: neither
`scene.on_key` nor a focused drawable sees them, and `mcrfpy.keyboard` holds nothing. Esc, or a
press anywhere outside the tools (which still reaches the scene, consumed or not), gives the
keyboard back. Their hotkeys, `Window.console_key` and `Window.explorer_key`, never reach the game
while the tools are enabled; `mcrfpy.set_dev_console(False)` disables them and frees the keys.

---

## 8. Rotation and origin

Every drawable has one local space: a box's `(0, 0)` is its top-left (a Circle's or Arc's
centre, a Line's midpoint). `origin` is a point in that space, the drawable's anchor, and a
point `p` of the drawable is drawn at

    pos + R(rotation) · S · (p - origin)

so `pos` is where `origin` lands, and `rotation` and a Sprite's `scale` (S; 1 for every other
type) turn and grow the drawable about it. `origin` is in local, unscaled units: a Sprite's are
texture pixels. With the default `origin` (0, 0), `pos` is the top-left. Drawing, clicks, hover,
the wheel and `bounds` all use this one transform, so a drawable is hit exactly where it is
drawn. This is the convention McRogueFace 0.6 drew with (SFML's).

<!-- recipe: rotate -->
```python
scene = mcrfpy.Scene("cards")
card = mcrfpy.Frame(pos=(140, 120), size=(80, 40), fill_color=(220, 220, 220))
card.origin = (40, 20)           # its centre, in its own pixels: pos places the centre
card.rotation = 90               # turns in place, about pos
scene.children.append(card)
mcrfpy.current_scene = scene
hits = []
card.on_click = lambda pos, button, action: hits.append(action) or True
```

`card.bounds` is now `((120, 80), (40, 80))`: the turned card is 40 wide and 80 tall, around
the same centre.

### Children turn with their parent

A drawable's placement (`pos`, `origin`, `rotation`) applies to everything inside it. A Frame's
children are placed in its local space (`(0, 0)` is its top-left) and turn with it about its
`origin`, on every path: plain, `clip_children`, `cache_subtree`, a shader, a fading `opacity`.
Clicks, hover, the wheel, `to_local` / `to_global` and `global_bounds` follow. So a container
that tips over, like a beaker, is built once, upright, and turned as one; set `origin` to the
point it pivots about:

<!-- recipe: rotate_children -->
```python
scene = mcrfpy.Scene("lab")
beaker = mcrfpy.Frame(pos=(300, 300), size=(60, 100), fill_color=(0, 0, 0, 0),
                      outline=2, outline_color=(200, 200, 200))
beaker.origin = (30, 100)        # the middle of its base: it tips over its foot
liquid = mcrfpy.Frame(pos=(0, 40), size=(60, 60), fill_color=(60, 120, 220))
beaker.children.append(liquid)
for y in (20, 40, 60, 80):       # graduations, drawn upright in the beaker's own space
    beaker.children.append(mcrfpy.Line(start=(0, y), end=(12, y), thickness=1))
scene.children.append(beaker)
mcrfpy.current_scene = scene
touched = []
liquid.on_click = lambda pos, button, action: touched.append(action) or True

beaker.rotation = 30             # the liquid and the graduations tip with it
```

The liquid's centre is now drawn at `liquid.to_global((30, 30))`, and that is where it is
clicked; where it stood before the beaker tipped, it is not.

**Keeping something upright: make it a sibling.** A child always turns with its parent. A label
that must stay level while its container turns goes beside the container, not inside it, and
is placed from a point of the turned container:

<!-- recipe: upright_sibling -->
```python
scene = mcrfpy.Scene("compass")
dial = mcrfpy.Frame(pos=(200, 200), size=(120, 120), fill_color=(40, 40, 60))
dial.origin = (60, 60)           # turns about its centre, which pos places
needle = mcrfpy.Frame(pos=(56, 10), size=(8, 50), fill_color=(220, 40, 40))
dial.children.append(needle)     # a child: turns with the dial
label = mcrfpy.Caption(text="N", pos=(0, 0))
scene.children.extend([dial, label])   # a sibling: stays upright
mcrfpy.current_scene = scene


def place_label():
    p = dial.to_global((60, 4))  # a point of the turned dial, in game coordinates
    label.pos = (p.x, p.y)


dial.rotation = 90
place_label()                    # call it again whenever the dial turns
```

For a group that should move together but not turn, put the turning part and the upright part
in an unrotated holder Frame and turn only the inner one. The same rule holds for a Grid's
children, which take the Grid's camera and `zoom` (section 4); and for particles, which are
kept in their emitter's parent space, so they swing with a turning parent (a world-space
emitter is a sibling of the thing that turns).

`clip_children` (with a child), `cache_subtree` and a shader draw the frame through a
box-sized texture. They place and turn children exactly as the plain path does, but clip them
to the box (outside it they are neither drawn nor hit), and they cannot show a positive
`outline`, which is drawn outside the box: the first such frame drawn issues one
`mcrfpy.RenderWarning` per run.

**Alignment and origin (#792, #820).** `align` places the drawable's box, not `pos`: at
rotation 0 the box (a Frame's or Sprite's size; a Circle's, Arc's or Line's extent; a Caption's
line box, below) goes where the alignment and margins say, and `pos` is set to its top-left plus
`S · origin`. So an aligned drawable with `origin` at its centre is still centred, and `rotation`
turns it in place there.

A Caption is aligned by its font's **line box**, not by its ink: horizontally its `advance`
from `pos.x`, vertically from the first line's top (`ascent` above its baseline) to the last
line's bottom (`descent` below its baseline), `line_height` apart, all at its `font_size`. The
letters do not matter, so a row of captions of one font and size aligned to one edge ("ace",
"Tg", "xyz") shares a baseline, and an aligned caption whose text changes keeps it. Its
`baseline` setting does not move an aligned caption either. This box is not `bounds`: `bounds`,
`w` and `h` are still what is drawn (the ink, outline included), which can stick out of the line
box by a side bearing or an outline.

An aligned drawable realigns whenever its box changes: a new `align`, margin or `origin`; the
parent resizing; `realign()`; and its own size: a Caption's `text`, `font_size`, `outline` or
`baseline`, a Sprite's `scale` / `scale_x` / `scale_y` or `texture`, `w` / `h` / `size` /
`resize()`, a Circle's `radius` or `outline`, an Arc's `radius` or `thickness`, a Line's
`thickness` or end points, and animations of any of them. A drawable that is not aligned never
moves. Writing `pos` moves an aligned drawable until the next realignment.

---

## 9. Tests and automation

`mcrfpy.automation` injects events through the same path as the window: `click`, `mouseDown`,
`mouseUp`, `moveTo`, `scroll`, `keyDown`, `keyUp`, `typeText`. They work headless and inside
callbacks, and the handlers they reach run before the call returns. The recipes in this guide
are tested that way (`tests/integration/input_guide_recipes_test.py`).

### Frame order

One frame runs, in this order: the simulation clock advances by the frame's `dt` (windowed; headless
`step(dt)`/`advance()` advance it), `Timer` callbacks, `Scene.update(dt)` (a `Scene` subclass's
method; `dt` in seconds), animations, then the frame's input (windowed), then drawing. Timers,
`update` and animations all run on that one clock (`mcrfpy.metrics.simulation_time_ms`). So timers,
`update` and animations see the input of the previous frame, and drawing includes this frame's
input. For per-frame logic (polling `mouse.pos`, moving things) override `Scene.update(dt)`
instead of making a 16 ms `Timer`: it runs once per frame, whatever the frame rate.

---

## 10. Migrating from 0.6

| 0.6 | 0.7 |
|---|---|
| Only the deepest `on_click` ran, whatever it returned | The target's, then each ancestor's, until one returns truthy: **`return True` in an inner handler that must stop the click** |
| Every press captured the mouse for the drawable hit | Only a press a handler consumes: **`return True` from the press of every drag and press/release widget**, or its release goes elsewhere |
| Grid: the view's `on_click`, then `on_cell_click`, both always | `on_cell_click` first; `on_click` only if it returned falsy |
| A Python subclass with no `on_click` blocked clicks | It is transparent; define `on_click` and `return True` to block |
| Hover reached every drawable under the pointer, covered ones included | Only the topmost hover-handling drawable and its ancestors (section 5) |
| Wheel: `on_click(pos, MouseButton.SCROLL_UP, ...)`, also `on_cell_click` | `on_scroll(pos, delta)`; `MouseButton.SCROLL_UP/DOWN/LEFT/RIGHT` are removed |
| `automation.scroll(+n, horizontal=True)` turned the wheel left | It turns it right, as `on_scroll`'s `delta.x > 0` |
| `TerminalLayer.scroll(rows)` scrolled the history | `term.scroll_history(rows)`; `term.scroll(pos, delta, mods=None)` reports the wheel to the program |
| `term.mouse(pos, MouseButton.SCROLL_*)` | `term.scroll(pos, delta)` |
| An Arc's or a Grid's `origin` was only its rotation pivot (it did not move `pos`'s point) | It is the anchor, as for every other drawable: `pos` places `origin`. Add `origin` to `pos` to keep it where it was |
| A rotated Arc or Line turned about its parent's or the screen's (0, 0) | About its own `origin`, which sits at `pos` |
| A Frame's children (no `clip_children`/`cache_subtree`) sat at `pos`, not at the frame's top-left, when it had an `origin` | At the frame's top-left, in its local space, as with `clip_children` |
| Children of a rotated Frame stayed upright at the unrotated box's top-left, unless `clip_children`, `cache_subtree` or a shader was on (then they turned) | They turn with the frame about its `origin` on every path, and are hit where drawn (#812). **To keep one upright, make it a sibling** placed with `container.to_global(...)` (section 8) |
| A Grid's children at `zoom != 1` moved with the zoom but kept their size (and were hit at the zoomed size) | Grid contents are pixel-scaled: a child's size grows with `zoom`, like an entity's sprite, and it is hit where drawn. UI that must keep its on-screen size goes in a sibling Frame placed with `to_global` |
| `Drawable.rotate_with_camera` (stored, never used) | Removed |
| `clip_children` / `cache_subtree` / a shader silently dropped a Frame's positive `outline` | Still dropped (it is outside the box-sized texture), and the first one drawn issues a `mcrfpy.RenderWarning` once per run |
| `ScrollView.scroll_to` and `content_size` ignored rotation and `origin` between the view and the drawable | Both use what is drawn, through every ancestor |
| An aligned drawable with an `origin` was drawn shifted by `-S·origin` from its aligned place, and an aligned Caption's glyphs landed past the margin (alignment placed `pos`) | Alignment places the drawn box (a Caption's glyph box); `pos` is its top-left plus `S·origin`. Drop any margin compensation for `origin` |
| `scene.pos` was ignored by clicks; an invisible scene took clicks | Both honoured |
| `global_position` / `global_bounds` added up the parents' positions | They use the hit test's transform (rotation, a ScrollView's scroll, a Grid's camera, `scene.pos`); `to_local` / `to_global` convert any point |
| Keys reached only `scene.on_key` / `on_text` | Then the focused drawable and its ancestors (section 7); `scene.on_key` returns `True` for the keys it owns once a widget is focused |
