"""docs/procedural-images.md (#827): every code fence runs, and does what the guide says it does.

Each ```python fence must sit directly under a `<!-- recipe: NAME -->` marker, and every marker
has a driver here (an unmarked fence, a non-python fence, or a marker with no driver, fails).
  * snapshot_tinted: the snapshot is the Frame's size and holds its children's pixels; tinted()
    turns white into exactly the colour, grey into a shade of it, keeps transparent transparent;
    the master is unchanged; the shelf scene draws the tinted bottles where the guide puts them.
  * from_bytes: the texture's pixels are the bytes the recipe computed, top row first.
  * composite: the top layer's opaque pixels cover the body, its transparent ones show it.
"""
import os
import re
import sys
import tempfile
from pathlib import Path

import mcrfpy
from mcrfpy import automation

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "regression"))
from _png import read_png  # noqa: E402

ROOT = Path(__file__).resolve().parent.parent.parent
GUIDE = ROOT / "docs" / "procedural-images.md"
MARKER_RE = re.compile(r"^<!-- recipe: (\w+) -->$")
DRIVERS = ("snapshot_tinted", "from_bytes", "composite")

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


def fences(path):
    lines = path.read_text(encoding="utf-8").splitlines()
    found = {}
    for i, line in enumerate(lines):
        if line == "```python":
            m = MARKER_RE.match(lines[i - 1]) if i else None
            if not m:
                failures.append(f"{path.name} line {i + 1}: a python fence with no recipe marker")
                continue
            end = next((j for j in range(i + 1, len(lines)) if lines[j] == "```"), None)
            if end is None:
                failures.append(f"{path.name} line {i + 1}: fence never closed")
                continue
            found[m.group(1)] = "\n".join(lines[i + 1:end]) + "\n"
        elif line.startswith("```") and line not in ("```", "```python"):
            failures.append(f"{path.name} line {i + 1}: only python fences are allowed ({line!r})")
    return found


def run(name):
    ns = {"__name__": "__recipe__", "mcrfpy": mcrfpy}
    exec(compile(recipes[name], "<" + name + ">", "exec"), ns)
    return ns


def pixel(tex, x, y):
    w = tex.sprite_width * tex.sheet_width
    i = (y * w + x) * 4
    return tuple(tex.pixels()[i:i + 4])


recipes = fences(GUIDE)
check(sorted(recipes) == sorted(DRIVERS),
      "every recipe has a driver and every driver a recipe (%r)" % sorted(recipes))
TMP = tempfile.mkdtemp(prefix="mcrf827g_")


def drive_snapshot_tinted():
    ns = run("snapshot_tinted")
    master, potions, shelf = ns["master"], ns["potions"], ns["shelf"]
    check((master.sprite_width, master.sprite_height) == (16, 24),
          "snapshot: the texture is the Frame's size (%dx%d)" % (master.sprite_width, master.sprite_height))
    check(pixel(master, 7, 1) == (255, 255, 255, 255), "snapshot: the neck is white (%r)" % (pixel(master, 7, 1),))
    check(pixel(master, 5, 13) == (160, 160, 160, 255), "snapshot: the label is grey (%r)" % (pixel(master, 5, 13),))
    check(pixel(master, 0, 0)[3] == 0, "snapshot: outside the bottle is transparent (%r)" % (pixel(master, 0, 0),))
    red, blue, green = potions["healing"], potions["mana"], potions["poison"]
    check(pixel(red, 7, 1) == (255, 0, 0, 255), "tinted: white becomes exactly red (%r)" % (pixel(red, 7, 1),))
    check(pixel(blue, 5, 13) == (0, 0, 160, 255), "tinted: grey becomes a shade of blue (%r)" % (pixel(blue, 5, 13),))
    check(pixel(green, 7, 10) == (0, 128, 0, 255), "tinted: CSS green body (%r)" % (pixel(green, 7, 10),))
    check(pixel(red, 0, 0)[3] == 0, "tinted: transparent stays transparent (%r)" % (pixel(red, 0, 0),))
    check(pixel(master, 7, 1) == (255, 255, 255, 255), "tinted: the master is unchanged")
    check(len(shelf.children) == 3, "shelf: one Sprite per potion (%d)" % len(shelf.children))
    mcrfpy.current_scene = shelf
    path = os.path.join(TMP, "shelf.png")
    automation.screenshot(path)
    sw, sh, ch, px = read_png(path, 96, 48)

    def at(x, y):
        i = (y * sw + x) * ch
        return tuple(px[i:i + 3])
    # bottle i is at (20 + 24 * i, 20); its body pixel (7, 10)
    shown = [at(20 + 24 * i + 7, 20 + 10) for i in range(3)]
    check(shown == [(255, 0, 0), (0, 0, 255), (0, 128, 0)],
          "shelf: the bottles draw red, blue, green (%r)" % (shown,))


def drive_from_bytes():
    ns = run("from_bytes")
    gradient, data = ns["gradient"], ns["data"]
    check(gradient.pixels() == bytes(data), "from_bytes: pixels() gives back the recipe's bytes")
    check(pixel(gradient, 0, 0) == (0, 0, 255, 255), "from_bytes: top-left is blue (%r)" % (pixel(gradient, 0, 0),))
    check(pixel(gradient, 15, 15) == (255, 255, 255, 255),
          "from_bytes: bottom-right is white (%r)" % (pixel(gradient, 15, 15),))
    check(ns["tile"].texture is gradient or ns["tile"].texture.pixels() == gradient.pixels(),
          "from_bytes: the Sprite shows the texture")


def drive_composite():
    ns = run("composite")
    marked = ns["marked"]
    check(pixel(marked, 3, 3) == (255, 255, 255, 255), "composite: the mark covers the body (%r)" % (pixel(marked, 3, 3),))
    check(pixel(marked, 0, 0) == (200, 40, 40, 255),
          "composite: the body shows through the mark's transparent pixels (%r)" % (pixel(marked, 0, 0),))
    try:
        mcrfpy.Texture.composite([marked, mcrfpy.Texture.from_bytes(bytes(16), 2, 2, 2, 2)], 8, 8)
        check(False, "composite: layers of different sizes raise ValueError")
    except ValueError:
        check(True, "composite: layers of different sizes raise ValueError")


for name, drive in (("snapshot_tinted", drive_snapshot_tinted), ("from_bytes", drive_from_bytes),
                    ("composite", drive_composite)):
    if name not in recipes:
        check(False, "recipe %s missing from %s" % (name, GUIDE.name))
        continue
    drive()

if failures:
    print("FAIL: %d" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
