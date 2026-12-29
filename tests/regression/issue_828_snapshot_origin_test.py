"""#828: Sprite(snapshot=frame) is the Frame's own local box, wherever and however it is placed.

The snapshot is a picture of the Frame and its children in the Frame's LOCAL space: (0, 0) to
(w, h), unrotated. pos, origin and rotation are placement in the parent (#692/#812), so none of
them changes the snapshot, and neither does a parent's placement. Children outside the box are
clipped to it. Appearance (opacity, clip_children, cache_subtree) still applies.

Pre-fix, render((0, 0)) placed the Frame at its own pos inside the texture: a Frame at (50, 40)
came out transparent or cut off.
"""
import sys

import mcrfpy

failures = []


def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg)
    if not cond:
        failures.append(msg)


W, H = 32, 24


def build(origin=None, rotation=None, **kw):
    """An asymmetric Frame (a turned or mirrored result would not match), children in two corners."""
    f = mcrfpy.Frame(size=(W, H), fill_color=(40, 60, 200), **kw)
    if origin is not None:
        f.origin = origin
    if rotation is not None:
        f.rotation = rotation
    f.children.append(mcrfpy.Frame(pos=(0, 0), size=(6, 4), fill_color=(255, 0, 0)))
    f.children.append(mcrfpy.Frame(pos=(20, 14), size=(12, 10), fill_color=(0, 255, 0)))
    return f


def snap(frame):
    return mcrfpy.Sprite(snapshot=frame).texture


def px(tex, x, y):
    i = (y * tex.sprite_width + x) * 4
    return tuple(tex.pixels()[i:i + 4])


ref = snap(build(pos=(0, 0)))
check((ref.sprite_width, ref.sprite_height) == (W, H), "the texture is the Frame's size")
check(px(ref, 1, 1) == (255, 0, 0, 255), "reference: top-left child is red (%r)" % (px(ref, 1, 1),))
check(px(ref, 10, 10) == (40, 60, 200, 255), "reference: the fill shows (%r)" % (px(ref, 10, 10),))
check(px(ref, W - 1, H - 1) == (0, 255, 0, 255), "reference: bottom-right child is green")
REF = ref.pixels()


def same(name, frame):
    t = snap(frame)
    check((t.sprite_width, t.sprite_height) == (W, H), name + ": the Frame's size")
    check(t.pixels() == REF, name + ": byte-identical to the Frame at (0, 0)")


same("pos (50, 40)", build(pos=(50, 40)))
same("negative pos", build(pos=(-100, -7)))
same("origin (16, 12)", build(pos=(50, 40), origin=(16, 12)))
same("rotation 30", build(pos=(50, 40), rotation=30))
same("rotation 90 about the centre", build(pos=(50, 40), origin=(16, 12), rotation=90))

# Nested: the parent's placement (offset, turned) does not leak in.
parent = mcrfpy.Frame(pos=(100, 80), size=(200, 200))
parent.rotation, parent.origin = 45, (10, 10)
child = build(pos=(30, 20), rotation=-20)
parent.children.append(child)
same("in an offset, turned parent", child)
scene = mcrfpy.Scene("s828")
scene.children.append(parent)
mcrfpy.current_scene = scene
same("in an offset, turned parent, in the current scene", child)

# Placement is untouched by snapshotting.
f = build(pos=(50, 40), origin=(16, 12), rotation=30)
snap(f)
check((f.x, f.y) == (50, 40) and tuple(f.origin) == (16, 12) and f.rotation == 30,
      "pos, origin and rotation are unchanged after the snapshot")

# The other render paths (texture: clip_children / cache_subtree; opacity group) give the same
# result moved as at (0, 0).
for flags in ({"clip_children": True}, {"cache_subtree": True}):
    r = snap(build(pos=(0, 0), **flags)).pixels()
    m = snap(build(pos=(70, 33), origin=(5, 5), rotation=15, **flags)).pixels()
    check(m == r, "%r: moved, turned snapshot equals the one at (0, 0)" % flags)
    check(r == REF, "%r: same picture as the plain path" % flags)
r = snap(build(pos=(0, 0), opacity=0.5))
m = snap(build(pos=(70, 33), rotation=15, opacity=0.5))
check(m.pixels() == r.pixels(), "opacity 0.5: moved, turned snapshot equals the one at (0, 0)")
check(px(r, 10, 10)[3] not in (0, 255), "opacity 0.5: the snapshot is translucent (%r)" % (px(r, 10, 10),))

# A child past the edge is clipped to the box.
edge = mcrfpy.Frame(pos=(50, 40), size=(W, H), fill_color=(0, 0, 0, 0))
edge.children.append(mcrfpy.Frame(pos=(W - 4, H - 4), size=(20, 20), fill_color=(255, 255, 0)))
edge.children.append(mcrfpy.Frame(pos=(-8, -8), size=(10, 10), fill_color=(255, 0, 255)))
t = snap(edge)
check((t.sprite_width, t.sprite_height) == (W, H), "edge: still the Frame's size")
check(px(t, W - 1, H - 1) == (255, 255, 0, 255), "edge: the inside of the overhanging child shows")
check(px(t, W - 5, H - 5) == (0, 0, 0, 0), "edge: transparent outside that child")
check(px(t, 0, 0) == (255, 0, 255, 255) and px(t, 2, 2) == (0, 0, 0, 0),
      "edge: a child at negative local pos shows its part inside the box")

if failures:
    print("FAIL: %d check(s)" % len(failures))
    sys.exit(1)
print("PASS")
sys.exit(0)
