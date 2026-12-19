"""#730 (plan-730 §1.6): mcrfpy.TreeNode and the native scene explorer's model.

TreeNode: an identity type (one wrapper; a subclass survives while a parent holds it), one owner
(append moves, the drawables' #442 rules), cycles refused before anything changes, the
list-like children view, validation that keeps the old value, GC of cycles through data.
The explorer model (driven through the mcrfpy._native_probe testing hook): scenes, drawables,
a Grid's entities, Python-backed vs C++-only rows, describe() = repr only with a live wrapper,
and no Python wrapper is ever made to show a row.
"""
import gc
import sys
import weakref

import mcrfpy

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


def raises(exc, fn, msg):
    try:
        fn()
    except exc:
        check(True, msg)
        return
    except Exception as e:  # noqa: BLE001
        check(False, f"{msg} (raised {type(e).__name__}: {e})")
        return
    check(False, f"{msg} (no exception)")


TN = mcrfpy.TreeNode

# ---- construction and fields ------------------------------------------------------------------
n = TN()
check((n.text, n.detail, n.icon, n.checked, n.color, n.bold, n.lazy, n.data, n.parent) ==
      ("", "", "", None, None, False, False, None, None), "defaults")
check(len(n.children) == 0 and list(n.children) == [], "no children")
a, b = TN("a"), TN("b")
r = TN(text="root", detail="d", icon="*", children=[a, b], checked=True, color=(255, 0, 0),
       bold=True, lazy=True, data={"k": 1})
check(r.text == "root" and r.detail == "d" and r.icon == "*" and r.checked is True, "text/detail/icon/checked")
check(r.color == mcrfpy.Color(255, 0, 0) and r.bold and r.lazy and r.data == {"k": 1}, "color/bold/lazy/data")
check(list(r.children) == [a, b] and a.parent is r and b.parent is r, "children= and parent")
check(r.children[0] is a and r.children[-1] is b, "identity through indexing")
check("root" in repr(r) and "2 children" in repr(r), repr(r))

# ---- validation keeps the old value -----------------------------------------------------------
raises(ValueError, lambda: setattr(r, "text", "two\nlines"), "a label is one line")
check(r.text == "root", "a rejected text keeps the old one")
raises(ValueError, lambda: setattr(r, "icon", "ab"), "icon is one character")
check(r.icon == "*", "a rejected icon keeps the old one")
raises(TypeError, lambda: setattr(r, "checked", 1), "checked is a bool or None")
raises(TypeError, lambda: setattr(r, "bold", 1), "bold is a bool")
raises((TypeError, ValueError), lambda: setattr(r, "color", "not a colour"), "color is a Color or None")
check(r.color == mcrfpy.Color(255, 0, 0), "a rejected colour keeps the old one")
r.color = None
check(r.color is None, "color None: the theme's")
raises(AttributeError, lambda: delattr(r, "text"), "attributes cannot be deleted")
raises(TypeError, lambda: TN(children=[1]), "children must be TreeNodes")
raises(ValueError, lambda: TN(text="x\ty"), "the constructor validates too")

# ---- one owner: adding moves -----------------------------------------------------------------
c = TN("c")
a.children.append(c)
check(c.parent is a and list(a.children) == [c], "append")
b.children.append(c)
check(c.parent is b and len(a.children) == 0 and list(b.children) == [c], "append moves from the old parent")
b.children.insert(0, a)  # a moves from r to b
check(list(r.children) == [b] and list(b.children) == [a, c] and a.parent is b, "insert moves too")
b.children.append(a)
check(list(b.children) == [c, a], "append within the same list moves it to the end")
b.children.insert(-5, a)
check(list(b.children) == [a, c], "insert clamps like list.insert")

# ---- cycles are refused before anything changes ----------------------------------------------
raises(ValueError, lambda: c.children.append(r), "an ancestor cannot go under its descendant")
raises(ValueError, lambda: c.children.append(c), "a node cannot be its own child")
check(r.parent is None and c.parent is b, "nothing moved")
raises(ValueError, lambda: setattr(c, "children", [TN(), r]), "children= checks every item first")
check(len(c.children) == 0 and r.parent is None, "and changes nothing")
x = TN("x")
raises(ValueError, lambda: setattr(r, "children", [x, x]), "a node named twice is refused")
check(x.parent is None and list(r.children) == [b], "and changes nothing")

# ---- the children view -----------------------------------------------------------------------
p = TN("p")
kids = [TN(str(i)) for i in range(5)]
p.children = kids
check([k.text for k in p.children] == ["0", "1", "2", "3", "4"], "children= assigns in order")
check(kids[2] in p.children and x not in p.children and 7 not in p.children, "in")
check(p.children.index(kids[3]) == 3, "index")
check([k.text for k in p.children[1:3]] == ["1", "2"], "slices read")
raises(TypeError, lambda: p.children.__setitem__(slice(0, 1), []), "slice assignment is refused")
popped = p.children.pop()
check(popped is kids[4] and popped.parent is None and len(p.children) == 4, "pop detaches and returns it")
p.children.remove(kids[0])
check(kids[0].parent is None and len(p.children) == 3, "remove")
raises(ValueError, lambda: p.children.remove(kids[0]), "remove of a non-child raises")
del p.children[0]
check([k.text for k in p.children] == ["2", "3"] and kids[1].parent is None, "del item")
p.children[0] = kids[0]
check([k.text for k in p.children] == ["0", "3"] and kids[2].parent is None, "item assignment replaces")
p.children[1] = kids[0]
check([k.text for k in p.children] == ["0"] and kids[3].parent is None,
      "assigning a node already in the list moves it there (its old slot goes)")
p.children.extend([kids[1], kids[2]])
check([k.text for k in p.children] == ["0", "1", "2"], "extend")
raises(IndexError, lambda: p.children[10], "out of range")
p.children.clear()
check(len(p.children) == 0 and all(k.parent is None for k in kids), "clear")
q = TN("q", children=[kids[0]])
kids[0].detach()
check(kids[0].parent is None and len(q.children) == 0, "detach()")

# ---- identity and the pin --------------------------------------------------------------------


class Item(TN):
    def __init__(self, label, extra):
        super().__init__(text=label)
        self.extra = extra


holder = TN("holder")
holder.children.append(Item("sub", 42))
gc.collect()
got = holder.children[0]
check(type(got) is Item and got.extra == 42, "a subclass and its attributes survive in a parent (pin)")
wr = weakref.ref(got)
del got
holder.children.pop()
gc.collect()
check(wr() is None, "removed and unreferenced: freed")

# ---- GC --------------------------------------------------------------------------------------
cyc = TN("cyc")
cyc.data = cyc
w1 = weakref.ref(cyc)
del cyc
gc.collect()
check(w1() is None, "a node whose data refers to itself is collected")
tree = TN("t", children=[TN("u", data=None)])
tree.children[0].data = tree
w2 = weakref.ref(tree)
del tree
gc.collect()
check(w2() is None, "a cycle through a child's data is collected")

# ---- the explorer model (native; through the testing hook) -----------------------------------
probe = mcrfpy._native_probe
s1 = mcrfpy.Scene("t730_tree_a")
s2 = mcrfpy.Scene("t730_tree_b")
mcrfpy.current_scene = s1
f = mcrfpy.Frame(pos=(0, 0), size=(100, 100), name="panelish")
f.children.append(mcrfpy.Caption(text="hi", name="cap"))
s1.children.append(f)
grid = mcrfpy.Grid(grid_size=(4, 4), pos=(0, 0), size=(64, 64), texture=mcrfpy.default_texture)
grid.entities.append(mcrfpy.Entity((1, 2)))
s2.children.append(grid)
# A drawable added and then dropped from Python keeps no wrapper only if nothing pins it; the
# children of a wrapped parent keep theirs (pinned). Make one C++-only row: a Grid's entity whose
# wrapper we never touched is still wrapped by append(); use a Panel's native parts instead.
pnl = mcrfpy.Panel(pos=(0, 0), size=(120, 90), title="w")
s2.children.append(pnl)
del f, grid, pnl
gc.collect()

res = probe("explorer_rows")
rows = res["rows"]
check(res["wrappers_before"] == res["wrappers_after"], f"listing makes no wrapper ({res['wrappers_before']} -> {res['wrappers_after']})")
labels = [(d, lab) for d, lab, *_ in rows]
check((0, "t730_tree_a") in labels and (0, "t730_tree_b") in labels, "scenes at the top")
ia = labels.index((0, "t730_tree_a"))
check(rows[ia][6] is True and rows[ia][2] == "active", "the current scene is emphasized")
check(labels[ia + 1] == (1, 'Frame "panelish"') and rows[ia + 1][2] == "1 child", f"its drawable: {rows[ia + 1]}")
check(labels[ia + 2] == (2, 'Caption "cap"'), f"and the child: {rows[ia + 2]}")
check(rows[ia + 1][3] == "python" and rows[ia + 1][5] is True, "a wrapped, visible drawable: python, checked")
ib = labels.index((0, "t730_tree_b"))
grid_row = rows[ib + 1]
check(grid_row[1] == "Grid" and "1 entity" in grid_row[2], f"a Grid shows its entities: {grid_row}")
check(rows[ib + 2][1] == "Entity" and rows[ib + 2][2] == "(1, 2)", f"the entity: {rows[ib + 2]}")
panel_i = next(i for i in range(ib, len(rows)) if rows[i][1] == "Panel")
part_rows = [rw for rw in rows[panel_i + 1:] if rw[0] > rows[panel_i][0]]
check(part_rows and all(rw[3] == "cpp" for rw in part_rows),
      f"a Panel's native parts are C++-only rows: {[(rw[1], rw[3]) for rw in part_rows]}")

text, wb, wa = probe("explorer_describe", ia + 1)
check(text.startswith("<Frame") and wb == wa, f"describe: repr of the live wrapper: {text[:60]}")
text, wb, wa = probe("explorer_describe", panel_i + 1)
check(text.startswith("Frame") and "@" in text and "pos=" in text and wb == wa,
      f"describe of a C++-only drawable: C++ text, no wrapper made: {text}")


class Bad(mcrfpy.Frame):
    def __repr__(self):
        raise ValueError("nope")


s1.children.append(Bad(name="bad"))
rows = probe("explorer_rows")["rows"]
ibad = next(i for i, rw in enumerate(rows) if rw[1] == 'Frame "bad"')
text, _, _ = probe("explorer_describe", ibad)
check(text == "<repr raised ValueError: nope>", f"a raising repr is shown as text: {text}")

check(probe("explorer_check", ia + 1, False) is True, "the check box is `visible`")
check(s1.children[0].visible is False, "and sets it")
probe("explorer_check", ia + 1, True)
check(probe("explorer_check", ia, False) is False, "a scene has no check box")

# objects that go away leave the model
s1.children.remove(s1.children[0])
rows = probe("explorer_rows")["rows"]
check(not any(rw[1] == 'Frame "panelish"' for rw in rows), "a removed drawable is gone after a refresh")

if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
