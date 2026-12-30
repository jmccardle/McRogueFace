"""docs/input.md (#730): every code fence runs, and does what the guide says it does.

Each ```python fence in docs/input.md must sit directly under a `<!-- recipe: NAME -->` marker.
docs/terminal.md's fences that carry such a marker (the focused-Grid keyboard wiring) are run
here too. For every marker this test executes the fence as written (a fresh namespace holding
`mcrfpy`, plus the prelude a recipe names), then delivers real input with `mcrfpy.automation`,
the way a player would, and checks what the guide's prose claims about it.

A fence with no marker, a marker with no driver below, or a driver whose marker is gone fails
the test: an unrun fence is a guide that teaches code nobody runs.
"""
import re
import sys
from pathlib import Path

import mcrfpy
from mcrfpy import automation

ROOT = Path(__file__).resolve().parent.parent.parent
GUIDES = {"input": ROOT / "docs" / "input.md", "terminal": ROOT / "docs" / "terminal.md"}
MARKER_RE = re.compile(r"^<!-- recipe: (\w+) -->$")
P, R = mcrfpy.InputState.PRESSED, mcrfpy.InputState.RELEASED

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def fences(guide, path):
    """{name: code} for the marked fences of one guide; unmarked fences fail in docs/input.md."""
    lines = path.read_text(encoding="utf-8").splitlines()
    found = {}
    for i, line in enumerate(lines):
        if line == "```python":
            m = MARKER_RE.match(lines[i - 1]) if i else None
            if not m:
                if guide == "input":
                    failures.append(f"docs/input.md line {i + 1}: a python fence with no recipe marker")
                continue
            end = next((j for j in range(i + 1, len(lines)) if lines[j] == "```"), None)
            if end is None:
                failures.append(f"{path.name} line {i + 1}: fence never closed")
                continue
            name = m.group(1)
            if name in found:
                failures.append(f"{path.name}: recipe {name!r} twice")
            found[name] = "\n".join(lines[i + 1:end]) + "\n"
        elif line.startswith("<!-- recipe:") and not MARKER_RE.match(line):
            failures.append(f"{path.name} line {i + 1}: malformed marker {line!r}")
    return found


def run(code, **prelude):
    ns = {"__name__": "__recipe__", "mcrfpy": mcrfpy}
    ns.update(prelude)
    exec(compile(code, "<recipe>", "exec"), ns)
    return ns


def away():
    """Release the pointer between recipes, somewhere no recipe draws."""
    automation.moveTo((1000, 760))


# --- drivers: one per marker, named after it -------------------------------------------------------

def recipe_bubble(ns):
    log = ns["log"]
    automation.click((60, 60))
    check(log == ["button"], f"bubble: a click on the button stops there ({log})")
    log.clear()
    automation.click((250, 180))
    check(log == ["panel"], f"bubble: a click beside it reaches the panel ({log})")
    log.clear()
    ns["button"].on_click = lambda pos, b, a: log.append("button") if a == P else None
    automation.click((60, 60))
    check(log == ["button", "panel"], f"bubble: without return True both run ({log})")


def recipe_modal(ns):
    clicks = ns["clicks"]
    automation.click((20, 20))
    check(clicks == [], f"modal: the backdrop swallows clicks meant for the board ({clicks})")
    automation.click((200, 140))
    check(clicks == ["ok", "ok"], f"modal: the dialog's button still works, press and release ({clicks})")
    ns["backdrop"].visible = False
    clicks.clear()
    automation.click((20, 20))
    check(clicks == ["board", "board"], f"modal: hidden, the board is clickable again ({clicks})")


def recipe_drag(ns):
    token = ns["token"]
    automation.mouseDown((50, 50))
    check(mcrfpy.mouse.capture is token, "drag: the consumed press captures the mouse")
    automation.moveTo((700, 500))
    check((token.x, token.y) == (690, 490), f"drag: the token follows off itself ({token.x}, {token.y})")
    automation.mouseUp((700, 500))
    check(mcrfpy.mouse.capture is None and ns["grab"] is None, "drag: the release ends it")
    automation.moveTo((10, 10))
    check((token.x, token.y) == (690, 490), "drag: motion after the release moves nothing")


def recipe_draggable(ns):
    panel, closed = ns["panel"], ns["closed"]
    automation.mouseDown((150, 110))              # the title area: the caption has no handler
    check(mcrfpy.mouse.capture is panel, "draggable: a press on the panel captures the mouse")
    automation.moveTo((170, 140))
    check((panel.x, panel.y) == (120, 130), f"draggable: it follows the pointer ({panel.x}, {panel.y})")
    automation.moveTo((-300, -300))
    check((panel.x, panel.y) == (0, 0), f"draggable: on_move clamps it to the screen ({panel.x}, {panel.y})")
    automation.mouseUp((-300, -300))
    check(mcrfpy.mouse.capture is None, "draggable: the release ends the drag")
    automation.moveTo((500, 500))
    check((panel.x, panel.y) == (0, 0), "draggable: motion after the release moves nothing")
    automation.mouseDown((180, 10))               # the close button, at (176, 4) in the panel
    automation.moveTo((300, 300))
    automation.mouseUp((300, 300))
    check(closed == [P, R] and (panel.x, panel.y) == (0, 0),
          f"draggable: a child button that consumes its press is a button, not a handle ({closed})")


def recipe_grid_cells(ns):
    selected = ns["selected"]
    automation.click((2 * 16 + 8, 3 * 16 + 8))
    check(selected == ["knight"], f"grid: the cell handler selects a unit ({selected})")
    automation.click((5 * 16 + 8, 1 * 16 + 8))
    check(selected == ["archer"], f"grid: another unit ({selected})")
    automation.click((8 * 16 + 8, 6 * 16 + 8))
    check(selected == [], f"grid: empty ground reaches the view's on_click ({selected})")
    automation.moveTo((4 * 16 + 8, 2 * 16 + 8))
    cell = ns["grid"].hovered_cell
    check(cell is not None and tuple(int(c) for c in cell) == (4, 2), f"grid: hovered_cell tracks ({cell})")


def recipe_hover(ns):
    button = ns["button"]
    automation.moveTo((60, 40))
    check(button.hovered and button.outline == 2, "hover: on_enter")
    automation.moveTo((300, 300))
    check(not button.hovered and button.outline == 0, "hover: on_exit")
    automation.moveTo((60, 40))
    button.visible = False
    automation.moveTo((61, 40))
    check(button.outline == 0, "hover: hiding a hovered drawable gives it on_exit at the next motion")


def recipe_scroll(ns):
    grid = ns["grid"]
    automation.scroll(1, (100, 100))
    check(abs(grid.zoom - 1.25) < 1e-6, f"scroll: one notch up zooms in ({grid.zoom})")
    automation.scroll(-2, (100, 100))
    check(abs(grid.zoom - 0.8) < 1e-6, f"scroll: two notches down zoom out ({grid.zoom})")
    seen = []
    host = mcrfpy.Frame(pos=(0, 0), size=(400, 300))
    mcrfpy.current_scene.children.remove(grid)
    host.children.append(grid)
    mcrfpy.current_scene.children.append(host)
    host.on_scroll = lambda pos, delta: seen.append((delta.x, delta.y)) or True
    automation.scroll(1, (100, 100), horizontal=True)
    check(seen == [(1.0, 0.0)], f"scroll: a horizontal turn (+x = right) goes on to the parent ({seen})")


def recipe_hold_cancel(ns):
    poured, cancelled = ns["poured"], ns["cancelled"]
    automation.keyDown("space"); automation.keyUp("space")
    check(poured == ["pour"] and cancelled == [], f"hold_cancel: a real release pours ({poured}, {cancelled})")
    unfocused_at = []
    mcrfpy.window.on_unfocus = lambda: unfocused_at.append(len(cancelled))
    try:
        automation.keyDown("space")
        automation.loseFocus()
    finally:
        mcrfpy.window.on_unfocus = None
        automation.gainFocus()
    check(poured == ["pour"] and cancelled == ["cancel"],
          f"hold_cancel: a focus loss with Space held cancels ({poured}, {cancelled})")
    check(unfocused_at == [1], f"hold_cancel: on_unfocus runs after the release ({unfocused_at})")


def recipe_hold_time(ns):
    holds = ns["holds"]
    automation.keyDown("space"); automation.keyUp("space")
    check(len(holds) == 1 and holds[0][:2] == (0, 0),
          f"hold_time: pressed and released between two frames is 0 frames, 0 ms ({holds})")
    holds.clear()
    automation.keyDown("space")
    for _ in range(3):
        mcrfpy.step(0.05)
    automation.keyUp("space")
    check(len(holds) == 1 and holds[0][:2] == (3, 150),
          f"hold_time: held over 3 steps of 50 ms is 3 frames, 150 simulated ms ({holds})")
    check(isinstance(holds[0][2], float) and holds[0][2] >= 0.0,
          f"hold_time: the wall-clock seconds are a non-negative float ({holds})")


def recipe_text_field(ns):
    name, scene = ns["name"], ns["scene"]
    automation.click((40, 30))
    check(scene.focused is name and name.outline == 2, "text_field: a click focuses the field")
    automation.typeText("hi!")
    check(name.label.text == "hi!", f"text_field: typed text ({name.label.text!r})")
    automation.keyDown("backspace"); automation.keyUp("backspace")
    check(name.label.text == "hi", f"text_field: Backspace ({name.label.text!r})")
    automation.keyDown("escape"); automation.keyUp("escape")
    check(scene.focused is None and name.outline == 0, "text_field: Esc, taken by the scene first, clears the focus")
    name.focus()
    automation.click((300, 300))
    check(scene.focused is None, "text_field: a press elsewhere clears the focus")
    automation.typeText("x")
    check(name.label.text == "hi", "text_field: no focus, no text")


def recipe_rotate(ns):
    card, hits = ns["card"], ns["hits"]
    (bx, by), (bw, bh) = ns["card"].bounds
    check((round(bx), round(by), round(bw), round(bh)) == (120, 80, 40, 80),
          f"rotate: bounds as the guide says ({bx}, {by}, {bw}, {bh})")
    automation.click((140, 150))
    check(hits == [P, R], f"rotate: hit where drawn, below the unrotated box ({hits})")
    hits.clear()
    automation.click((170, 105))
    check(hits == [], f"rotate: not hit where it no longer is ({hits})")


def recipe_rotate_children(ns):
    beaker, liquid, touched = ns["beaker"], ns["liquid"], ns["touched"]
    c = liquid.to_global((30, 30))
    # Turned 30 degrees about the base's middle (300, 300): local (30, 70) is 30 px above it.
    import math
    ex, ey = 300 + 30 * math.sin(math.radians(30)), 300 - 30 * math.cos(math.radians(30))
    check(abs(c.x - ex) < 0.01 and abs(c.y - ey) < 0.01,
          f"rotate_children: the liquid's centre turned with the beaker ({c.x:.2f}, {c.y:.2f})")
    automation.click((round(c.x), round(c.y)))
    check(touched == [P, R], f"rotate_children: the liquid is hit where it is drawn ({touched})")
    touched.clear()
    automation.click((275, 245))   # inside its upright top-left corner, off the tipped liquid
    check(touched == [], f"rotate_children: not where it stood upright ({touched})")
    lbx, lby = liquid.to_global((0, 0)), liquid.to_global((60, 0))
    check(abs((lby.y - lbx.y) - 60 * math.sin(math.radians(30))) < 0.01,
          f"rotate_children: the liquid's top edge is tilted 30 degrees ({lbx}, {lby})")
    line = beaker.children[1]
    check(line.global_bounds[1].y > 5, f"rotate_children: a graduation tips too ({line.global_bounds})")


def recipe_upright_sibling(ns):
    dial, label, needle = ns["dial"], ns["label"], ns["needle"]
    p = dial.to_global((60, 4))
    check((round(label.x), round(label.y)) == (round(p.x), round(p.y)) == (256, 200),
          f"upright_sibling: the label sits at the dial's turned top ({label.pos}, {p})")
    check(label.rotation == 0, "upright_sibling: the label is not turned")
    (nx, ny), (nw, nh) = needle.global_bounds
    check((round(nw), round(nh)) == (50, 8), f"upright_sibling: the child needle turned with the dial ({nw}, {nh})")
    size_before = tuple(label.global_bounds[1])
    dial.rotation = 180
    ns["place_label"]()
    p = dial.to_global((60, 4))
    check((round(label.x), round(label.y)) == (round(p.x), round(p.y)) == (200, 256),
          f"upright_sibling: placed again after another turn ({label.pos})")
    check(tuple(label.global_bounds[1]) == size_before,
          f"upright_sibling: and still upright, its box unchanged ({label.global_bounds[1]})")
    hits = []
    label.on_click = lambda pos, b, a: hits.append(a) or True
    (lx, ly), (lw, lh) = label.global_bounds
    automation.click((round(lx + lw / 2), round(ly + lh / 2)))
    check(hits == [P, R], f"upright_sibling: the label is clicked where it is drawn ({hits})")


def terminal_prelude():
    scene = mcrfpy.Scene("term_recipe")
    mcrfpy.current_scene = scene
    term = mcrfpy.TerminalLayer(grid_size=(20, 4))
    grid = mcrfpy.Grid(grid_size=(20, 4), texture=term.texture, pos=(0, 0), layers=[term])
    scene.children.append(grid)
    sent = []
    term.on_output = sent.append
    button = mcrfpy.Frame(pos=(500, 500), size=(60, 30))
    button.on_click = lambda pos, b, a: True
    scene.children.append(button)
    return {"scene": scene, "term": term, "grid": grid, "sent": sent, "button": button}


def recipe_terminal_focus(ns):
    sent, grid = ns["sent"], ns["grid"]
    check(grid.focused, "terminal_focus: grid.focus() gives the grid the focus")
    automation.typeText("ls"); automation.keyDown("enter"); automation.keyUp("enter")
    check(b"".join(sent) == b"ls\r", f"terminal_focus: keys and text reach the program once ({sent})")
    sent.clear()
    automation.click((520, 510))
    check(not grid.focused, "terminal_focus: a click on a drawable that takes no keys clears the focus")
    automation.typeText("x")
    check(sent == [], f"terminal_focus: then nothing reaches the terminal ({sent})")
    sent.clear()
    ns["scene"].on_key = ns["term"].key
    grid.focus()
    automation.keyDown("up"); automation.keyUp("up")
    check(b"".join(sent) == b"\x1b[A\x1b[A", f"terminal_focus: wired both ways, a key is sent twice ({sent})")


PRELUDES = {"terminal_focus": terminal_prelude}

# --- run --------------------------------------------------------------------------------------------

recipes = {}
for guide, path in GUIDES.items():
    for name, code in fences(guide, path).items():
        if name in recipes:
            failures.append(f"recipe {name!r} is in two guides")
        recipes[name] = code

drivers = {n[len("recipe_"):]: f for n, f in globals().items() if n.startswith("recipe_") and callable(f)}
for name in sorted(set(drivers) - set(recipes)):
    failures.append(f"driver recipe_{name} has no marked fence in the guides")
for name in sorted(set(recipes) - set(drivers)):
    failures.append(f"fence {name!r} has no driver here")

for name, code in recipes.items():
    if name not in drivers:
        continue
    away()
    prelude = PRELUDES.get(name, lambda: {})()
    try:
        ns = run(code, **prelude)
    except Exception as e:
        failures.append(f"{name}: the fence raised {type(e).__name__}: {e}")
        continue
    drivers[name](ns)
    away()
    if mcrfpy.mouse.capture is not None:
        automation.mouseUp()

if failures:
    for f in failures:
        print(f"FAIL: {f}")
    sys.exit(1)
print(f"PASS: {len(recipes)} recipes ran and did what the guides say: {', '.join(recipes)}")
sys.exit(0)
