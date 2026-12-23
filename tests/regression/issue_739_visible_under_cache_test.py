"""Regression test for #739 - `visible` never invalidated a caching or clipping ancestor.

`UIDrawable_set_visible` (src/UIBase.h) assigned `data->visible` and returned. A Frame
with `cache_subtree=True` (or `clip_children=True`, which also renders its children to a
texture) re-blitted its cached image, so a child hidden or shown under it kept its old
look until something else invalidated the cache. `opacity` had the same bug and was fixed
by `UIDrawable::assignOpacity()`; `visible` now goes through `UIDrawable::assignVisible()`,
which calls `markDirty()` (whose walk up the parents is unconditional, #368).

Every check reads a pixel of the child from `mcrfpy.window.screenshot()` (which draws the
current state, #568) before and after the toggle.
"""
import mcrfpy
import sys

RED = (255, 0, 0, 255)
BLUE = (0, 0, 255, 255)
_results = []


def check(label, ok, detail=""):
    _results.append(bool(ok))
    print("  [%s] %s%s" % ("PASS" if ok else "FAIL", label, (" -- " + detail) if detail and not ok else ""))


def pixel(x, y):
    data = mcrfpy.window.screenshot()
    w, h = mcrfpy.window.resolution
    assert len(data) == w * h * 4, (len(data), w, h)
    i = (y * w + x) * 4
    return tuple(data[i:i + 4])


def setup(name, **parent_kw):
    """A blue parent at (10, 10) holding a red 40x40 child at (20, 20) in its space.

    The child's centre is window pixel (50, 50); hidden, that pixel is the parent's blue.
    """
    scene = mcrfpy.Scene(name)
    mcrfpy.current_scene = scene
    parent = mcrfpy.Frame(pos=(10, 10), size=(200, 200), fill_color=BLUE[:3], **parent_kw)
    scene.children.append(parent)
    kid = mcrfpy.Frame(pos=(20, 20), size=(40, 40), fill_color=RED[:3])
    parent.children.append(kid)
    return parent, kid


def toggle_case(label, parent_kw, hide, show):
    parent, kid = setup("t739_" + label.replace(" ", "_"), **parent_kw)
    before = pixel(50, 50)
    check("%s: child drawn before the toggle" % label, before == RED, repr(before))
    hide(kid)
    hidden = pixel(50, 50)
    check("%s: hiding the child repaints the parent" % label, hidden == BLUE, repr(hidden))
    show(kid)
    shown = pixel(50, 50)
    check("%s: showing it again repaints the parent" % label, shown == RED, repr(shown))


def set_attr(v):
    def f(kid):
        kid.visible = v
    return f


def set_base(v):
    # The base class's descriptor (src/PyDrawable.cpp) is a second write path.
    def f(kid):
        mcrfpy.Drawable.visible.__set__(kid, v)
    return f


def reinit(v):
    # A re-run __init__ writes `visible` through the constructor's kwargs.
    def f(kid):
        kid.__init__(pos=(20, 20), size=(40, 40), fill_color=RED[:3], visible=v)
    return f


for parent_kw, what in (({"cache_subtree": True}, "cache_subtree"),
                        ({"clip_children": True}, "clip_children")):
    toggle_case("setter under %s" % what, parent_kw, set_attr(False), set_attr(True))

toggle_case("Drawable.visible under cache_subtree", {"cache_subtree": True},
            set_base(False), set_base(True))
toggle_case("re-run __init__ under cache_subtree", {"cache_subtree": True},
            reinit(False), reinit(True))


# Nested: the cache is the grandparent; the walk up must reach it.
scene = mcrfpy.Scene("t739_nested")
mcrfpy.current_scene = scene
cache = mcrfpy.Frame(pos=(10, 10), size=(200, 200), fill_color=BLUE[:3], cache_subtree=True)
scene.children.append(cache)
inner = mcrfpy.Frame(pos=(0, 0), size=(150, 150), fill_color=BLUE[:3])
cache.children.append(inner)
kid = mcrfpy.Frame(pos=(20, 20), size=(40, 40), fill_color=RED[:3])
inner.children.append(kid)
check("nested: child drawn", pixel(50, 50) == RED)
kid.visible = False
check("nested: hiding a grandchild repaints the caching grandparent", pixel(50, 50) == BLUE)
inner.visible = False
kid.visible = True
check("nested: hidden middle frame hides the shown grandchild", pixel(50, 50) == BLUE)
inner.visible = True
check("nested: showing the middle frame repaints", pixel(50, 50) == RED)

# Other drawable kinds share the setter template; one of each that can sit in a Frame.
for make in (lambda: mcrfpy.Arc(center=(40, 60), radius=20, start_angle=0, end_angle=360,
                                color=RED[:3], thickness=20),
             lambda: mcrfpy.Circle(radius=20, center=(40, 40), fill_color=RED[:3]),
             lambda: mcrfpy.Line(start=(20, 40), end=(60, 40), thickness=30, color=RED[:3])):
    scene = mcrfpy.Scene("t739_kind_%d" % len(_results))
    mcrfpy.current_scene = scene
    cache = mcrfpy.Frame(pos=(10, 10), size=(200, 200), fill_color=BLUE[:3], cache_subtree=True)
    scene.children.append(cache)
    d = make()
    cache.children.append(d)
    kind = type(d).__name__
    before = pixel(50, 50)
    d.visible = False
    after = pixel(50, 50)
    d.visible = True
    again = pixel(50, 50)
    check("%s: hide/show repaints under cache_subtree" % kind,
          before != BLUE and after == BLUE and again == before, repr((before, after, again)))

# An entity's `visible` (src/UIEntityPyMethods.h) was the same bug one level down: the grid's
# views were never told, so a GridView under a caching Frame kept the entity drawn.
scene = mcrfpy.Scene("t739_entity")
mcrfpy.current_scene = scene
cache = mcrfpy.Frame(pos=(0, 0), size=(300, 300), fill_color=BLUE[:3], cache_subtree=True)
scene.children.append(cache)
grid = mcrfpy.Grid(grid_size=(8, 8), pos=(0, 0), size=(128, 128), texture=mcrfpy.default_texture)
cache.children.append(grid)
ent = mcrfpy.Entity((2, 2), texture=mcrfpy.default_texture, sprite_index=84)
grid.entities.append(ent)
shown = mcrfpy.window.screenshot()
ent.visible = False
hidden = mcrfpy.window.screenshot()
ent.visible = True
again = mcrfpy.window.screenshot()
check("Entity: hiding it repaints the grid under cache_subtree", hidden != shown)
check("Entity: showing it again restores the image", again == shown)

if all(_results):
    print("PASS")
    sys.exit(0)
print("FAIL: %d of %d checks failed" % (_results.count(False), len(_results)))
sys.exit(1)
