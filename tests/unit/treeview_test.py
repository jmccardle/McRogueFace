"""#730 (plan-730 §1.6, §11 D4/D5/D8): mcrfpy.TreeView over TreeNode.

Rows on a terminal surface: expander, guides, check boxes; one selected row (D8). A left click
selects (on the expander: toggles it; on the check box: toggles it); a right click on a row or
Enter activates it (no double-click, no timing, D4). Arrows, Home/End, PageUp/PageDown, Left/Right,
keypad *, Space. on_select (user changes only), on_activate (falsy: Enter toggles, a right click
passes), on_expand before expanding (lazy loading; a raise cancels), on_collapse, on_check.
The selection is the view's own state and only the user changes it: on_select runs for a click, the
arrow keys, Home/End and PageUp/PageDown, never for `selected = x`, a collapse or a removal. A
removed selected node leaves nothing selected; a collapse keeps a hidden selection. The first
visible row stays on the same node when rows appear above it.
"""
import atexit
import gc
import io
import os
import shutil
import sys
import tempfile
import weakref

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
import _png  # noqa: E402
import mcrfpy  # noqa: E402
from mcrfpy import automation  # noqa: E402

errors = []
TMP = tempfile.mkdtemp(prefix="mcrf730_tv_")
atexit.register(shutil.rmtree, TMP, True)


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


TN = mcrfpy.TreeNode
theme = mcrfpy.theme
saved = theme.copy()
theme.tree_row_selected_bg = (200, 0, 200, 255)
theme.tree_row_selected_bg_unfocused = (0, 200, 200, 255)
theme.input_bg = (0, 0, 0, 255)
theme.input_bg_focused = (0, 0, 0, 255)

sc = mcrfpy.Scene("t730_treeview")
mcrfpy.current_scene = sc
holder = mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=(0, 0, 0, 0))
holder_clicks = []
holder_scrolls = []
holder.on_click = lambda pos, b, a: holder_clicks.append((b, a)) or None
holder.on_scroll = lambda pos, d: holder_scrolls.append(d.y)
sc.children.append(holder)

a2a = TN("A2a")
a1, a2 = TN("A1"), TN("A2", children=[a2a])
A = TN("A", children=[a1, a2])
B = TN("B", detail="beta")
C = TN("C", checked=False)
L = TN("L", lazy=True)
root = TN("root", children=[A, B, C, L])

log = []
tv = mcrfpy.TreeView(pos=(100, 100), size=(300, 200), root=root,
                     on_select=lambda n: log.append(("select", n and n.text)),
                     on_expand=lambda n: log.append(("expand", n.text)),
                     on_collapse=lambda n: log.append(("collapse", n.text)),
                     on_check=lambda n, c: log.append(("check", n.text, c)))
holder.children.append(tv)
PAD = theme.padding
cw, ch = tv.cell_size.x, tv.cell_size.y


def cell(col, row):
    return (100 + PAD + (col + 0.5) * cw, 100 + PAD + (row + 0.5) * ch)


def key(name):
    automation.keyDown(name)
    automation.keyUp(name)


def shot():
    path = os.path.join(TMP, f"s{len(os.listdir(TMP))}.png")
    automation.screenshot(path)
    return _png.read_png(path)


def px(img, x, y):
    w, h, chn, data = img
    i = (int(y) * w + int(x)) * chn
    return tuple(data[i:i + 3])


# ---- the type --------------------------------------------------------------------------------
check(isinstance(tv, mcrfpy.Drawable) and holder.children[0] is tv, "a drawable, identity")
check(tv.root is root and root.parent is None, "root (a root has no parent node)")
check((tv.indent, tv.guides, tv.show_root, tv.selected) == (2, True, False, None), "defaults")
check(tv.visible_rows == 4, f"the root's children are the top level: {tv.visible_rows}")
check("TreeView" in repr(tv), repr(tv))
check(tv.node_at(tv.to_global((PAD + 2, PAD + ch * 1.5))) is B, "node_at (local)")
check(tv.node_at(tv.to_global((PAD + 2, PAD + ch * 10))) is None, "node_at past the rows")

# ---- left click selects; the expander toggles ------------------------------------------------
automation.click(cell(6, 1))
check(tv.selected is B and log == [("select", "B")], f"click selects and calls on_select: {log}")
check(sc.focused is tv, "a click focuses the view")
img = shot()
check(px(img, 100 + 290, cell(0, 1)[1]) == (200, 0, 200), f"the selected row's background runs to the edge: {px(img, 390, cell(0, 1)[1])}")
automation.click(cell(6, 1))
check(log == [("select", "B")], "clicking the selected row again: no on_select")
log.clear()
automation.click(cell(0, 0))
check(tv.expanded(A) and tv.visible_rows == 6 and tv.selected is B, "the expander expands; the selection stays")
check(log == [("expand", "A")], f"on_expand: {log}")
automation.click(cell(0, 0))
check(not tv.expanded(A) and tv.visible_rows == 4 and log[-1] == ("collapse", "A"), "and collapses (on_collapse)")
automation.click(cell(0, 0))
log.clear()

# ---- the keyboard ----------------------------------------------------------------------------
# rows: A, A1, A2, B, C, L ; selected B
key("up")
check(tv.selected is a2 and log == [("select", "A2")], f"Up: {log}")
key("right")
check(tv.expanded(a2) and tv.selected is a2, "Right expands")
key("right")
check(tv.selected is a2a, "Right on an expanded node enters its first child")
key("left")
check(tv.selected is a2, "Left on a leaf goes to the parent")
key("left")
check(not tv.expanded(a2) and tv.selected is a2, "Left on an expanded node collapses it")
key("home")
check(tv.selected is A, "Home")
key("end")
check(tv.selected is L, "End")
log.clear()

# ---- Enter: activation, else toggle; lazy loading --------------------------------------------
acts = []


def on_expand_fill(n):
    log.append(("expand", n.text))
    if n is L and len(L.children) == 0:
        L.children.append(TN("L1"))


tv.on_expand = on_expand_fill
tv.on_activate = lambda n: acts.append(n.text) or False
key("enter")
check(acts == ["L"], "Enter calls on_activate")
check(tv.expanded(L) and [c.text for c in L.children] == ["L1"] and not L.lazy,
      "a falsy activation toggles: the lazy node expands, on_expand filled it, it is no longer lazy")
check(tv.visible_rows == 7, f"its child is shown: {tv.visible_rows}")
tv.on_activate = lambda n: acts.append(n.text) or True
key("enter")
check(tv.expanded(L), "a truthy activation does not toggle")
E = TN("E", lazy=True)
root.children.append(E)
tv.on_activate = None
key("end")
check(tv.selected is E, "a node added at the end is a row")
n_rows = tv.visible_rows
key("enter")
check(not E.lazy and len(E.children) == 0 and tv.visible_rows == n_rows, "a lazy node that stays empty becomes a leaf")
# Continue mode prints the callback's traceback through sys.stderr (PyErr_Print); capture it,
# so the test's output carries no traceback, and check it is the on_expand error.
mcrfpy.config.exit_on_exception = False
captured = io.StringIO()
real_stderr = sys.stderr
try:
    F = TN("F", lazy=True)
    root.children.append(F)
    tv.on_expand = lambda n: 1 / 0
    sys.stderr = captured
    expanded = tv.expand(F)
finally:
    sys.stderr = real_stderr
    mcrfpy.config.exit_on_exception = True
check(expanded is False and not tv.expanded(F) and F.lazy, "a raising on_expand cancels the expansion")
printed = captured.getvalue()
check("ZeroDivisionError" in printed,
      "the raising on_expand's traceback is printed"
      + ("" if "ZeroDivisionError" in printed else f": got {printed!r}"))
tv.on_expand = None
root.children.remove(F)

# ---- right click activates; without a handler it passes --------------------------------------
tv.selected = A
acts.clear()
tv.on_activate = lambda n: acts.append(n.text) or True
automation.click(cell(6, 1), button="right")
RIGHT_UP = (mcrfpy.MouseButton.RIGHT, mcrfpy.InputState.RELEASED)
check(acts == ["A1"] and tv.selected is a1, f"a right click selects and activates: {acts}")
check(RIGHT_UP not in holder_clicks, "a handled right click's release does not pass")
holder_clicks.clear()
tv.on_activate = lambda n: acts.append(n.text) or False
automation.click(cell(6, 1), button="right")
check(RIGHT_UP in holder_clicks, "a falsy activation lets the right click pass on")
holder_clicks.clear()
tv.on_activate = None
tv.selected = B
automation.click(cell(6, 1), button="right")
check(RIGHT_UP in holder_clicks and tv.selected is B, "no handler: the right click passes (and selects nothing)")
holder_clicks.clear()
tv.on_activate = lambda n: acts.append(n.text) or True
acts.clear()
automation.mouseDown(cell(6, 1), button="right")
automation.mouseUp(cell(6, 3), button="right")
check(acts == [], "a right release over another row does not activate")

# ---- check boxes -----------------------------------------------------------------------------
log.clear()
rows_now = [tv.node_at(tv.to_global((PAD + 2, PAD + ch * (r + 0.5)))) for r in range(tv.visible_rows)]
rc = rows_now.index(C)
automation.click(cell(2, rc))
check(C.checked is True and log == [("check", "C", True)], f"a click on the check box toggles it: {log}")
check(tv.selected is not C, "and does not select")
tv.selected = C
key("space")
check(C.checked is False and log[-1] == ("check", "C", False), "Space toggles it")
B_was = B.checked
tv.selected = B
key("space")
check(B.checked is B_was, "Space on a row with no check box does nothing")

# ---- selected setter, vanishing selection ----------------------------------------------------
tv.collapse(A, all=True)
log.clear()
tv.selected = a2a
check(tv.expanded(A) and tv.expanded(a2) and tv.selected is a2a, "setting selected reveals the node")
check(not any(e[0] == "select" for e in log), "without on_select")
a2a.detach()
check(tv.selected is None, f"its node detached: nothing is selected, nothing replaces it ({tv.selected})")
check(not any(e[0] == "select" for e in log), "and no on_select (only the user changes the selection)")
try:
    tv.selected = TN("stranger")
    check(False, "selecting a node not in the tree raises ValueError")
except ValueError:
    check(True, "selecting a node not in the tree raises ValueError")
a2.children.append(a2a)

# ---- the selection is the view's own state; only the user changes it (#730 review, E) --------
tv.selected = a2a
log.clear()
tv.collapse(A)
check(tv.selected is a2a and tv.node_at(tv.to_global((PAD + 2, PAD + ch * 1.5))) is not a2a,
      f"collapsing an ancestor keeps the (now hidden) selection: {tv.selected}")
check(not any(e[0] == "select" for e in log), "collapse: no on_select")
tv.focus()
key("down")   # a hidden selection: navigation starts from its nearest visible row (A)
check(tv.selected is B and log[-1] == ("select", "B"), f"Down from a selection hidden under A selects the row after A: {log}")
tv.selected = a2a
tv.collapse(A)
log.clear()
key("up")
check(tv.selected is A and log == [("select", "A")], f"Up from it selects the row before A (clamped: A itself): {log}")
tv.selected = None
log.clear()
key("down")
check(tv.selected is A and log == [("select", "A")], "Down with nothing selected selects the first row")
tv.selected = None
key("up")
check(tv.selected is A, "Up with nothing selected selects the first row too")
tv.selected = None
key("end")
check(tv.selected is tv.node_at(tv.to_global((PAD + 2, PAD + ch * (tv.visible_rows - 0.5)))), "End selects the last row")
tv.selected = None
log.clear()
key("right")
key("enter")
check(tv.selected is None and log == [], "Left/Right/Enter with nothing selected do nothing (and pass)")
tv.selected = a2a
a2.detach()
check(tv.selected is None, "an ancestor of the selection removed: nothing is selected")
A.children.append(a2)
tv.selected = B
log.clear()
tv.selected = C
check(log == [], "setting `selected` never calls on_select")

# ---- scrolling: the wheel, the anchor --------------------------------------------------------
big = TN("big", children=[TN(f"n{i}") for i in range(60)])
tv2 = mcrfpy.TreeView(pos=(500, 100), size=(200, 120), root=big)
holder.children.append(tv2)
page = int((120 - 2 * PAD) // ch)
automation.scroll(-1, (600, 150))
check(tv2.scroll_row == 3, f"the wheel scrolls three rows a notch: {tv2.scroll_row}")
holder_scrolls.clear()
tv2.scroll_row = 0
automation.scroll(1, (600, 150))
check(len(holder_scrolls) == 1 and tv2.scroll_row == 0, "at the top the wheel passes on")
tv2.scroll_row = 10
top = tv2.node_at(tv2.to_global((PAD + 2, PAD + ch / 2)))
big.children.insert(0, TN("new0"))
big.children.insert(0, TN("new1"))
check(tv2.node_at(tv2.to_global((PAD + 2, PAD + ch / 2))) is top and tv2.scroll_row == 12,
      f"rows added above: the same node stays at the top ({tv2.scroll_row})")
tv2.selected = big.children[50]
check(tv2.scroll_row <= 50 < tv2.scroll_row + page, "selecting scrolls it into view")
tv2.selected = big.children[50]
automation.click((600, 100 + PAD + ch / 2))
i0 = big.children.index(tv2.selected)
check(i0 == tv2.scroll_row, "a click selects the top row")
key("pagedown")
check(big.children.index(tv2.selected) == i0 + page - 1, f"PageDown moves a page less one row ({page} rows shown)")

# ---- C hooks are not reachable; Python callbacks are; show_root ------------------------------
tv2.show_root = True
check(tv2.visible_rows == 1 and tv2.node_at(tv2.to_global((PAD + 2, PAD + ch / 2))) is big, "show_root: the root is the one top row")
tv2.expand(big)
check(tv2.visible_rows == 63, f"and expands to its children: {tv2.visible_rows}")

# ---- root moves; GC --------------------------------------------------------------------------
tv2.root = root
check(tv.root is None and tv2.root is root, "a root moves from the old view to the new one")
tv.root = TN("x")


class Sub(TN):
    pass


s = Sub("kept")
s.extra = 5
tv.root.children.append(s)
del s
gc.collect()
check(type(tv.root.children[0]) is Sub and tv.root.children[0].extra == 5, "a subclass node survives in the view's tree")


def collected(build):
    """build() makes a cycle that runs through C++ (a callback closing over its own widget,
    built in a function so the closure holds a cell, not a global) and returns a weakref to
    a member. Only the cycle collector can free it."""
    r = build()
    gc.collect()
    return r() is None


def tree_callback(attr):
    def build():
        t = mcrfpy.TreeView(size=(50, 50), root=TN("r"))
        setattr(t, attr, lambda *a: t)
        return weakref.ref(t)
    return build


def tree_node_data():
    t = mcrfpy.TreeView(size=(50, 50), root=TN("r", children=[TN("c")]))
    t.root.children[0].data = t
    return weakref.ref(t)


for attr in ("on_select", "on_activate", "on_expand", "on_collapse", "on_check"):
    check(collected(tree_callback(attr)), f"a TreeView in a cycle through {attr} is collected")
check(collected(tree_node_data), "a TreeView in a cycle through a node's data is collected")

theme.update(saved)
if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
