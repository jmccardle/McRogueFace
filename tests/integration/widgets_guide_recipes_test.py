"""docs/widgets.md (#730): every code fence runs, and does what the guide says it does.

Each ```python fence in docs/widgets.md must sit directly under a `<!-- recipe: NAME -->` marker.
For every marker this test executes the fence as written (a fresh namespace holding `mcrfpy`),
then drives it with `mcrfpy.automation` the way a player would, and checks what the guide's
prose claims: colours by screenshot pixels, behaviour by the widgets' state and callbacks.

A fence with no marker, a marker with no driver below, or a driver whose marker is gone fails
the test: an unrun fence is a guide that teaches code nobody runs. Each recipe runs with the
global theme as the guide left it, and the theme is restored after it.
"""
import atexit
import os
import re
import shutil
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
import _png  # noqa: E402
import mcrfpy  # noqa: E402
from mcrfpy import automation  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent.parent
GUIDE = ROOT / "docs" / "widgets.md"
MARKER_RE = re.compile(r"^<!-- recipe: (\w+) -->$")
TMP = tempfile.mkdtemp(prefix="mcrf730_widgets_guide_")
atexit.register(shutil.rmtree, TMP, True)

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def fences(path):
    """{name: code} for the marked fences; an unmarked python fence fails."""
    lines = path.read_text(encoding="utf-8").splitlines()
    found = {}
    for i, line in enumerate(lines):
        if line == "```python":
            m = MARKER_RE.match(lines[i - 1]) if i else None
            if not m:
                failures.append(f"docs/widgets.md line {i + 1}: a python fence with no recipe marker")
                continue
            end = next((j for j in range(i + 1, len(lines)) if lines[j] == "```"), None)
            if end is None:
                failures.append(f"docs/widgets.md line {i + 1}: fence never closed")
                continue
            name = m.group(1)
            if name in found:
                failures.append(f"docs/widgets.md: recipe {name!r} twice")
            found[name] = "\n".join(lines[i + 1:end]) + "\n"
        elif line.startswith("<!-- recipe:") and not MARKER_RE.match(line):
            failures.append(f"docs/widgets.md line {i + 1}: malformed marker {line!r}")
        elif line.startswith("```") and line not in ("```", "```python"):
            failures.append(f"docs/widgets.md line {i + 1}: only python fences are allowed ({line!r})")
    return found


def run(code):
    ns = {"__name__": "__recipe__", "mcrfpy": mcrfpy}
    exec(compile(code, "<recipe>", "exec"), ns)
    return ns


def away():
    """Release the pointer between recipes, somewhere no recipe draws."""
    automation.moveTo((1010, 760))


def key(name, *mods):
    for m in mods:
        automation.keyDown(m)
    automation.keyDown(name)
    automation.keyUp(name)
    for m in reversed(mods):
        automation.keyUp(m)


def shot():
    path = os.path.join(TMP, f"s{len(os.listdir(TMP))}.png")
    automation.screenshot(path)
    return _png.read_png(path)


def px(img, x, y):
    w, h, chn, data = img
    i = (int(y) * w + int(x)) * chn
    return tuple(data[i:i + 3])


def any_px(img, box, pred):
    """Whether any pixel in box = (x0, y0, x1, y1) satisfies pred((r, g, b))."""
    x0, y0, x1, y1 = (int(v) for v in box)
    return any(pred(px(img, x, y)) for y in range(y0, y1) for x in range(x0, x1))


def centre(d):
    (x, y), (w, h) = d.global_bounds
    return (x + w / 2, y + h / 2)


def cell_box(widget, col0, col1, row):
    """The screen box of cells [col0, col1) of a row of a text widget or tree."""
    pad = mcrfpy.theme.padding if widget.theme is None else widget.theme.padding
    cw, ch = widget.cell_size.x, widget.cell_size.y
    x, y = widget.to_global((pad + col0 * cw, pad + row * ch))
    return (x, y, x + (col1 - col0) * cw, y + ch)


def cell_at(widget, col, row):
    x0, y0, x1, y1 = cell_box(widget, col, col + 1, row)
    return ((x0 + x1) / 2, (y0 + y1) / 2)


# --- drivers: one per marker, named after it -------------------------------------------------------

def recipe_theme(ns):
    save, delete = ns["save"], ns["delete"]
    img = shot()
    check(px(img, 24, 24) == (40, 40, 120), f"theme: a button without a theme reads mcrfpy.theme ({px(img, 24, 24)})")
    check(px(img, 124, 24) == (150, 30, 30), f"theme: theme= is the button's own ({px(img, 124, 24)})")
    mcrfpy.theme.button_bg = (0, 120, 0)
    img = shot()
    check(px(img, 24, 24) == (0, 120, 0), f"theme: read live, a change recolours an existing button ({px(img, 24, 24)})")
    check(px(img, 124, 24) == (150, 30, 30), "theme: the own theme does not follow mcrfpy.theme")
    ns["danger"].button_bg = (0, 0, 200)
    img = shot()
    check(px(img, 124, 24) == (0, 0, 200), f"theme: the own theme is read live too ({px(img, 124, 24)})")
    automation.moveTo(centre(delete))
    img = shot()
    check(px(img, 124, 24) == (190, 40, 40), f"theme: hover uses button_bg_hover ({px(img, 124, 24)})")
    try:
        mcrfpy.Theme(colour="red")
        check(False, "theme: an unknown field is a TypeError")
    except TypeError:
        check(True, "theme: an unknown field is a TypeError")
    try:
        mcrfpy.theme = mcrfpy.Theme()
        check(False, "theme: mcrfpy.theme cannot be replaced")
    except AttributeError:
        check(True, "theme: mcrfpy.theme cannot be replaced")
    c = mcrfpy.theme.copy()
    mcrfpy.theme.button_bg = (1, 2, 3)
    mcrfpy.theme.update(c)
    check(mcrfpy.theme.button_bg == mcrfpy.Color(0, 120, 0), "theme: update(copy) restores")
    check(save.theme is None and delete.theme is ns["danger"], "theme: widget.theme is None or its own")


def recipe_button(ns):
    sound, run_b, command, log, scene = ns["sound"], ns["run"], ns["command"], ns["log"], ns["scene"]
    automation.click(centre(sound))
    check(sound.toggled and log == [("muted", True)], f"button: a click toggles and calls on_toggle ({log})")
    sound.toggled = False
    check(log == [("muted", True)], "button: setting toggled from code does not call on_toggle")
    automation.moveTo(centre(run_b))
    check(not run_b.tooltip_shown, "button: no tooltip at once")
    mcrfpy.step(0.6)
    check(run_b.tooltip_shown, "button: the tooltip shows after half a second of hover")
    check(len(scene.children) == 3, "button: the tooltip is not in children")
    automation.moveTo((600, 600))
    check(not run_b.tooltip_shown, "button: moving off hides it")
    automation.click(centre(command))
    automation.typeText("go")
    check(scene.focused is command, "button: a click focuses the text field")
    log.clear()
    automation.click(centre(run_b))
    check(log == ["run"], f"button: a click presses it ({log})")
    check(scene.focused is command, f"button: a press on a Button leaves the focus in the field ({scene.focused})")
    automation.typeText("!")
    check(command.text == "go!", f"button: typing goes on in the field ({command.text!r})")
    bx, by = run_b.x, run_b.y
    check(run_b.w > 0 and run_b.h > 0, "button: size None fits the icon")
    automation.mouseDown(centre(run_b))
    automation.moveTo((centre(run_b)[0] + 100, centre(run_b)[1] + 100))
    automation.mouseUp()
    check(log == ["run"], f"button: a press dragged off does not press ({log})")
    check((run_b.x, run_b.y) == (bx, by), "button: not draggable, so it stays")


def recipe_text_input(ns):
    prompt, commands, scene = ns["prompt"], ns["commands"], ns["scene"]
    automation.click(centre(prompt))
    check(scene.focused is prompt, "text_input: a click focuses it")
    automation.typeText("look")
    key("enter")
    check(commands == ["look"] and prompt.text == "", f"text_input: Enter submits; accepted, it clears ({commands}, {prompt.text!r})")
    automation.typeText("  ")
    key("enter")
    check(commands == ["look"] and prompt.text == "  ", f"text_input: refused, the text stays ({prompt.text!r})")
    prompt.text = ""
    key("up")
    check(prompt.text == "look", f"text_input: Up recalls the history ({prompt.text!r})")
    check(prompt.history_items == ["look"], f"text_input: history_items ({prompt.history_items})")
    seen = []
    scene.on_key = lambda k, a: seen.append(k) and False
    key("tab")
    key("escape")
    check(prompt.text == "look" and scene.focused is prompt, "text_input: Tab and Escape are not the field's")
    scene.on_key = None
    prompt.on_text = lambda text: text == "x"
    automation.typeText("xy")
    check(prompt.text == "looky", f"text_input: a truthy on_text means no edit ({prompt.text!r})")


def recipe_log(ns):
    messages, scene = ns["messages"], ns["scene"]
    check(messages.text.startswith("You enter the crypt.\nThe skeleton hits you for 3 damage."),
          f"log: text is the plain text written ({messages.text!r})")
    check(messages.log and messages.scroll == 0, "log: a log, at the bottom")
    automation.moveTo((800, 600))
    img = shot()
    red = cell_box(messages, 4, 12, 1)      # "skeleton"
    reddish = lambda c: c[0] > 120 and c[0] > c[1] + 80 and c[0] > c[2] + 80
    check(any_px(img, red, reddish), "log: ESC[31m draws the word red")
    plain = cell_box(messages, 0, 3, 1)     # "The"
    check(not any_px(img, plain, reddish), "log: ESC[0m ends it")
    messages.color = False
    img = shot()
    check(not any_px(img, red, reddish), "log: color=False draws the default colour")
    messages.color = True
    automation.moveTo(cell_at(messages, 0, 0))
    x0, y0, x1, y1 = cell_box(messages, 2, 3, 0)
    automation.dragTo((x1 - 1, (y0 + y1) / 2))
    check(messages.selected_text == "You", f"log: a drag selects ({messages.selected_text!r})")
    check(scene.focused is messages, "log: a click focuses it")
    automation.keyDown("shift")
    automation.click((cell_box(messages, 11, 12, 1)[2] - 1, cell_at(messages, 11, 1)[1]))   # end of "skeleton"
    automation.keyUp("shift")
    check(messages.selected_text == "You enter the crypt.\nThe skeleton",
          f"log: Shift+click extends the selection ({messages.selected_text!r})")
    mcrfpy.clipboard.set("")
    automation.hotkey("ctrl", "c")
    check(mcrfpy.clipboard.get() == "You enter the crypt.\nThe skeleton", "log: Ctrl+C copies")
    for i in range(40):
        messages.write(f"line {i}\n")
    automation.scroll(1, centre(messages))
    back = messages.scroll
    check(back > 0, f"log: the wheel scrolls the history ({back})")
    messages.write("more\n")
    check(messages.scroll == back + 1, f"log: output while scrolled back does not move the view ({messages.scroll})")
    messages.scroll = 0
    messages.write("newest\n")
    check(messages.scroll == 0, "log: at the bottom, new output follows")
    try:
        messages.text = "x"
        check(False, "log: text is read-only")
    except (AttributeError, TypeError):
        check(True, "log: text is read-only")
    messages.clear()
    check(messages.text.strip() == "", f"log: clear() empties it ({messages.text!r})")


def recipe_editor(ns):
    editor, ran, scene = ns["editor"], ns["ran"], ns["scene"]
    mcrfpy.theme.syntax_keyword = (255, 0, 0)
    automation.moveTo((900, 600))
    img = shot()
    redd = lambda c: c[0] > 200 and c[1] < 60 and c[2] < 60
    check(any_px(img, cell_box(editor, 0, 3, 0), redd), "editor: 'def' is drawn in theme.syntax_keyword, read live")
    check(not any_px(img, cell_box(editor, 4, 9, 0), redd), "editor: 'greet' is not a keyword")
    automation.click(cell_at(editor, 0, 0))
    check(scene.focused is editor, "editor: a click focuses it")
    editor.cursor = (0, 16)
    key("enter")
    lines = editor.text.split("\n")
    check(lines[1] == "    " and lines[2] == "    return 'hi ' + name",
          f"editor: Enter after ':' indents four more ({lines[:3]})")
    automation.typeText("print(name)")
    key("enter")
    check(ran == [], "editor: Enter alone does not submit")
    key("enter", "ctrl")
    check(len(ran) == 1 and ran[0] == editor.text and "    print(name)" in ran[0],
          f"editor: Ctrl+Enter calls on_submit(text) ({ran})")
    check(editor.cursor[0] >= 2, "editor: cursor is (line, col)")
    editor.syntax = None
    img = shot()
    check(not any_px(img, cell_box(editor, 0, 3, 0), redd), "editor: syntax=None draws plain text")
    editor.editable = False
    before = editor.text
    automation.typeText("zz")
    check(editor.text == before, "editor: editable=False refuses typing")


def recipe_highlight(ns):
    check(ns["tags"] == ["keyword", "op", "keyword", "keyword_constant", "comment"], f"highlight: {ns['tags']}")
    check(ns["spans"][0][:2] == (0, 2), f"highlight: spans in code points ({ns['spans'][0]})")


def recipe_panel(ns):
    notes, inv, editor, clear, scene = ns["notes"], ns["inventory"], ns["editor"], ns["clear"], ns["scene"]
    TH = notes.title_height
    check(inv.z_index > notes.z_index, "panel: inventory starts on top")
    check(isinstance(notes.content, mcrfpy.Frame) and editor.parent is notes.content, "panel: content is a Frame")
    bar = (notes.x + 150, notes.y + TH / 2)
    automation.click(bar)
    check(notes.z_index > inv.z_index, "panel: a click raises it")
    check(scene.focused is editor and notes.focus_within, f"panel: a title-bar click sends the keyboard to focus_target ({scene.focused})")
    automation.typeText("hello")
    check(editor.text == "hello", f"panel: typing goes to the editor ({editor.text!r})")
    automation.click(centre(clear))
    check(editor.text == "" and scene.focused is editor, "panel: the title-bar button clears; the focus stays in the editor")
    automation.click(centre(inv))
    check(inv.z_index > notes.z_index, "panel: clicking the other panel raises it")
    automation.click(cell_at(editor, 2, 2))
    check(notes.z_index > inv.z_index and scene.focused is editor,
          "panel: a press the editor takes itself still raises its panel")
    x0, y0 = notes.x, notes.y
    automation.mouseDown(bar)
    automation.moveTo((bar[0] + 30, bar[1] + 20))
    automation.mouseUp()
    check((notes.x, notes.y) == (x0 + 30, y0 + 20), f"panel: a title-bar drag moves it ({notes.x}, {notes.y})")
    bar = (notes.x + 150, notes.y + TH / 2)
    automation.click(bar, button="right")
    check(notes.minimized and notes.h == TH and notes.expanded_size.y == 260,
          f"panel: a right click on the title bar minimizes it (h={notes.h})")
    automation.click(bar, button="right")
    check(not notes.minimized and notes.h == 260, "panel: another restores it")
    automation.click((notes.x + 200, notes.y + 240), button="right")
    check(not notes.minimized, "panel: a right click on the body does not minimize")
    grip = (notes.x + notes.w - 3, notes.y + notes.h - 3)
    automation.mouseDown(grip)
    automation.moveTo((grip[0] + 50, grip[1] + 40))
    automation.mouseUp()
    check((notes.w, notes.h) == (450, 300) and notes.content.w == 450,
          f"panel: dragging the corner grip resizes it ({notes.w}, {notes.h})")
    notes.size = (400, 260)
    automation.click((inv.x + inv.w - 6, inv.y + inv.title_height / 2))
    check(not inv.visible, "panel: the close button hides it (on_close returned None)")
    inv.visible = True
    inv.on_close = lambda: True
    inv.close()
    check(inv.visible, "panel: a truthy on_close keeps it")


def recipe_panel_refit(ns):
    side, scene = ns["side"], ns["scene"]
    TH = side.title_height
    body = side.body
    check(tuple(body.size) == (292, 400 - TH - 8), f"panel_refit: the body is laid out at the start ({body.size})")
    grip = (side.x + side.w - 3, side.y + side.h - 3)
    automation.mouseDown(grip)
    automation.moveTo((grip[0] + 40, grip[1] + 30))
    automation.mouseUp()
    check((side.w, side.h) == (340, 430) and tuple(body.size) == (332, 430 - TH - 8),
          f"panel_refit: the grip resizes it and on_resize lays out the body ({side.w}, {side.h}, {body.size})")
    grip = (side.x + side.w - 3, side.y + side.h - 3)
    automation.mouseDown(grip)
    automation.moveTo((grip[0] + 200, grip[1]))
    automation.mouseUp()
    check(side.x + side.w == 1024, f"panel_refit: the grip stops at the game resolution's edge ({side.x} + {side.w})")
    side.w = 340
    win = mcrfpy.window
    old = win.game_resolution
    try:
        win.game_resolution = (800, 600)
        check((side.x, side.y, side.w, side.h) == (460, 100, 340, 430),
              f"panel_refit: a smaller game resolution moves it inside ({side.x}, {side.y}, {side.w}, {side.h})")
        win.game_resolution = (800, 400)
        check((side.y, side.h) == (0, 400) and body.h == 400 - TH - 8,
              f"panel_refit: a shorter one shrinks it, and the body follows ({side.y}, {side.h}, {body.h})")
    finally:
        win.game_resolution = old
    bar = (side.x + 20, side.y + TH / 2)
    automation.mouseDown(bar)
    automation.moveTo((bar[0] + 900, bar[1]))
    automation.mouseUp()
    check(side.x + side.w == 1024, f"panel_refit: a title-bar drag stops at the edge too ({side.x})")


def recipe_scroll_view(ns):
    book, chosen = ns["book"], ns["chosen"]
    check(tuple(book.content_size) == (240, 958), f"scroll_view: content_size ({tuple(book.content_size)})")
    check(book.scroll.y == 414 - book.viewport_size.y, f"scroll_view: scroll_to shows row 12 at the bottom ({tuple(book.scroll)})")
    automation.click((100, 20 + book.viewport_size.y - 5))
    check(chosen == [12], f"scroll_view: a click lands on the row drawn there ({chosen})")
    automation.click((100, 400))
    check(chosen == [12], "scroll_view: rows scrolled outside the view take no clicks")
    y = book.scroll.y
    automation.scroll(-1, (100, 100))
    check(book.scroll.y > y, f"scroll_view: a notch down scrolls ({book.scroll.y})")
    book.scroll = (0, -50)
    check(tuple(book.scroll) == (0, 0), "scroll_view: scroll is clamped")
    passed = []
    book.on_scroll = None
    host = mcrfpy.Frame(pos=(0, 0), size=(1024, 768))
    host.on_scroll = lambda pos, delta: passed.append(delta.y) or True
    scene = ns["scene"]
    scene.children.remove(book)
    host.children.append(book)
    scene.children.append(host)
    automation.scroll(1, (100, 100))
    check(passed == [1.0], f"scroll_view: at the top the wheel passes on ({passed})")


def recipe_tree(ns):
    view, events = ns["view"], ns["events"]
    sword, potion, chest, bag = ns["sword"], ns["potion"], ns["chest"], ns["bag"]
    rows = lambda: [view.node_at(cell_at(view, 0, r)) for r in range(view.visible_rows)]
    check(rows() == [bag, sword, potion, chest], f"tree: the rows ({[n.text for n in rows()]})")
    automation.click(cell_at(view, 16, 1))
    check(view.selected is sword and events == [("select", "Sword")], f"tree: a click selects ({events})")
    key("enter")
    check(events[-1] == ("use", "Sword"), f"tree: Enter activates ({events})")
    events.clear()
    automation.click(cell_at(view, 16, 2), button="right")
    check(view.selected is potion and ("use", "Potion") in events, f"tree: a right click selects and activates ({events})")
    events.clear()
    view.selected = sword
    automation.click(cell_at(view, 4, 2))     # Potion's check box: indent 2, the expander's 2 cells, then the box
    check(potion.checked is True and events == [("check", "Potion", True)] and view.selected is sword,
          f"tree: a click on the check box toggles it, without selecting ({events})")
    view.selected = potion
    key("space")
    check(potion.checked is False and events[-1] == ("check", "Potion", False), "tree: Space toggles it")
    events.clear()
    automation.click(cell_at(view, 0, 3))
    check(view.expanded(chest) and [n.text for n in chest.children] == ["Gold", "Key"] and view.visible_rows == 6,
          "tree: the arrow of a lazy node: on_expand fills it, and it opens")
    check(view.selected is potion and not any(e[0] == "select" for e in events), "tree: the arrow does not select")
    view.selected = sword
    check(events == [] or not any(e[0] == "select" for e in events), "tree: selected = x calls no on_select")
    view.collapse(bag)
    check(view.selected is sword and sword not in rows(), "tree: a collapse keeps the hidden selection")
    events.clear()
    sword.detach()
    check(view.selected is None and events == [], f"tree: the selected node leaves: nothing selected, no on_select ({events})")
    key("down")
    check(view.selected is bag and events == [("select", "Bag")], f"tree: with nothing selected Down selects the first row ({events})")
    view.on_activate = None
    key("enter")
    check(view.expanded(bag), "tree: with no on_activate, Enter toggles the row")
    check(view.node_at(view.to_global((-5, -5))) is None, "tree: node_at outside the rows is None")


def recipe_coordinates(ns):
    card, pane, where, back = ns["card"], ns["pane"], ns["where"], ns["back"]
    check((where.x, where.y) == (130, 120), f"coordinates: to_global ({where.x}, {where.y})")
    check((back.x, back.y) == (0, 0), f"coordinates: to_local is its inverse ({back.x}, {back.y})")
    check(tuple(card.global_position) == (130, 120), f"coordinates: global_position agrees ({tuple(card.global_position)})")
    hits = []
    card.on_click = lambda pos, b, a: hits.append((pos.x, pos.y)) or True
    automation.click((where.x + 5, where.y + 5))
    check(hits and hits[0] == (135, 125), f"coordinates: a click at where reaches the card ({hits})")
    local = card.to_local(hits[0])
    check((local.x, local.y) == (5, 5), "coordinates: to_local of the click is the point on the card")


# --- run --------------------------------------------------------------------------------------------

recipes = fences(GUIDE)
drivers = {n[len("recipe_"):]: f for n, f in globals().items() if n.startswith("recipe_") and callable(f)}
for name in sorted(set(drivers) - set(recipes)):
    failures.append(f"driver recipe_{name} has no marked fence in docs/widgets.md")
for name in sorted(set(recipes) - set(drivers)):
    failures.append(f"fence {name!r} has no driver here")

saved_theme = mcrfpy.theme.copy()
for name, code in recipes.items():
    if name not in drivers:
        continue
    away()
    try:
        ns = run(code)
    except Exception as e:
        failures.append(f"{name}: the fence raised {type(e).__name__}: {e}")
        mcrfpy.theme.update(saved_theme)
        continue
    try:
        drivers[name](ns)
    except Exception as e:
        failures.append(f"{name}: the driver raised {type(e).__name__}: {e}")
    away()
    if mcrfpy.mouse.capture is not None:
        automation.mouseUp()
    mcrfpy.theme.update(saved_theme)

if failures:
    for f in failures:
        print(f"FAIL: {f}")
    sys.exit(1)
print(f"PASS: {len(recipes)} recipes ran and did what docs/widgets.md says: {', '.join(recipes)}")
sys.exit(0)
