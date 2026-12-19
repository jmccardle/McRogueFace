"""#730 (plan-730 §1.6, §11 D5): the native scene explorer's model, and a native TreeView over it.

Driven through the _mcrf_testhooks module (a build with -DMCRF_TEST_HOOKS=ON; tests/run_tests.py
runs this file only on one): scenes, drawables, a Grid's entities, Python-backed vs C++-only rows,
describe() = repr only with a live wrapper, and no Python wrapper is ever made to show a row.
"""
import atexit
import gc
import os
import shutil
import sys
import tempfile

import _mcrf_testhooks as probe
import mcrfpy
from mcrfpy import automation

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)



def key(name):
    automation.keyDown(name)
    automation.keyUp(name)


def shot():
    automation.screenshot(os.path.join(TMP, "s.png"))   # draws: the tree lays its rows out


TMP = tempfile.mkdtemp(prefix="mcrf730_explorer_")
atexit.register(shutil.rmtree, TMP, True)
PAD = mcrfpy.theme.padding
ch = mcrfpy.TreeView(size=(50, 50), root=mcrfpy.TreeNode("r")).cell_size.y

# ---- the explorer model (native; through the testing hook) -----------------------------------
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

res = probe.explorer_rows()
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

text, wb, wa = probe.explorer_describe(ia + 1)
check(text.startswith("<Frame") and wb == wa, f"describe: repr of the live wrapper: {text[:60]}")
text, wb, wa = probe.explorer_describe(panel_i + 1)
check(text.startswith("Frame") and "@" in text and "pos=" in text and wb == wa,
      f"describe of a C++-only drawable: C++ text, no wrapper made: {text}")


class Bad(mcrfpy.Frame):
    def __repr__(self):
        raise ValueError("nope")


s1.children.append(Bad(name="bad"))
rows = probe.explorer_rows()["rows"]
ibad = next(i for i, rw in enumerate(rows) if rw[1] == 'Frame "bad"')
text, _, _ = probe.explorer_describe(ibad)
check(text == "<repr raised ValueError: nope>", f"a raising repr is shown as text: {text}")

check(probe.explorer_check(ia + 1, False) is True, "the check box is `visible`")
check(s1.children[0].visible is False, "and sets it")
probe.explorer_check(ia + 1, True)
check(probe.explorer_check(ia, False) is False, "a scene has no check box")

# a minimized Panel's part: the check box is the visibility restoring gives back (#730 review)
mp = mcrfpy.Panel(pos=(0, 0), size=(120, 90), title="mp")
s1.children.append(mp)
mp.content.children.append(mcrfpy.Frame(name="inside"))
mp.minimized = True
rows = probe.explorer_rows()["rows"]
ip = next(i for i, rw in enumerate(rows) if rw[1] == "Panel")
ic = next(i for i in range(ip + 1, len(rows)) if rows[i][1] == "Frame")   # the content frame
check(rows[ic][5] is True and not mp.content.visible,
      f"a minimized panel's content shows checked (visible on restore) while hidden: {rows[ic]}")
g0 = probe.explorer_generation()
check(probe.explorer_check(ic, False) is True, "its check box takes a toggle")
check(probe.explorer_generation() != g0, "a check toggle moves the explorer's generation")
check(probe.explorer_rows()["rows"][ic][5] is False, "the row shows it unchecked")
mp.minimized = False
check(not mp.content.visible, "restoring keeps what the check box said (hidden), not the old visibility")
probe.explorer_check(ic, True)
check(mp.content.visible, "restored: the check box is `visible` again")
s1.children.remove(mp)

# objects that go away leave the model
s1.children.remove(s1.children[0])
rows = probe.explorer_rows()["rows"]
check(not any(rw[1] == 'Frame "panelish"' for rw in rows), "a removed drawable is gone after a refresh")


# ---- a native TreeView over the explorer model, on the engine overlay (testing hook) ----------
gc.collect()
before = probe.explorer_rows()["wrappers_before"]
probe.tree_open(600.0, 300.0, 300.0, 300.0)
shot()
st = probe.tree_state()
check(st["rows"] > 2 and st["wrappers"] == before,
      f"an overlay TreeView shows the scene graph and makes no wrapper ({st['wrappers']} vs {before})")
automation.click((620, 300 + PAD + ch * 0.5))
key("down")
st = probe.tree_state()
check(st["selected"] is not None and st["wrappers"] == before,
      f"it takes clicks and keys on the overlay, still without wrappers: {st}")
probe.tree_remove()

# ---- control characters in names are drawn as visible glyphs, never fed to the terminal --------
# (#730 review: a drawable or scene name is any Python str; the TreeView paints rows as terminal
# bytes, so an ESC in a name used to run as an escape sequence.) C0 controls and DEL draw as the
# U+2400 control pictures, a C1 control as its 7-bit form (ESC picture + the final character).
EVIL = "ev\x1b]2;pwned\x07il\x1b[2J\x9b31m\n\t\x7f"
evil = mcrfpy.Frame(pos=(0, 0), size=(10, 10), name=EVIL)
s1.children.append(evil)
probe.tree_open(0.0, 0.0, 500.0, 500.0)
shot()
st = probe.tree_state()
screen = st["screen"]
line = next((ln for ln in screen.split("\n") if "ev" in ln and "il" in ln), "")
check(line != "", f"the evil frame's row is on screen: {screen!r}")
check(not any(ord(c) < 0x20 or 0x7F <= ord(c) < 0xA0 for c in screen.replace("\n", "")),
      f"no control character reaches the terminal's cells: {line!r}")
check("ev\u241b]2;pwned\u2407il\u241b[2J\u241b[31m\u240a\u2409\u2421" in line,
      f"each control draws as its picture (C1 as ESC picture + final): {line!r}")
check("pwned" not in st["title"], f"an OSC in a name does not set the terminal title: {st['title']!r}")
check(evil.name == EVIL, "the stored name is unchanged")
probe.tree_remove()
s1.children.remove(evil)

# the same in a TextInput's placeholder (painted the same way; the text itself refuses controls)
ti = mcrfpy.TextInput(pos=(0, 0), size=(400, 40), placeholder="a\x1b[2Jb\x9bc")
s1.children.append(ti)
shot()
st = probe.textarea_screen(ti)
check("a\u241b[2Jb\u241b[c" in st["screen"], f"a placeholder draws its controls as pictures: {st['screen']!r}")
check(ti.placeholder == "a\x1b[2Jb\x9bc", "the stored placeholder is unchanged")
s1.children.remove(ti)

if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
