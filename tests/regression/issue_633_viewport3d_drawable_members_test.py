#!/usr/bin/env python3
"""Regression test for #633: Viewport3D is a UIDrawable but parent, bounds, global_bounds,
global_position, hovered and on_enter/on_exit/on_move raised
"TypeError: Invalid UIDrawable derived instance".

Cause: the shared accessors resolved `self` through hand-copied type switches that had no
UIVIEWPORT3D case. There is now ONE list (extractDrawableShared); this test sweeps every
drawable type the module exports over every shared member so a new type cannot be missed,
and drives real hover (automation.moveTo) over a Viewport3D at top level and inside a Frame.

#668: global_bounds is bounds offset by the parent chain, for every type (Caption, Line,
Circle and Arc used `pos` as the origin of one and their shape for the other), and a click
inside the reported bounds, on the shape, hits it.
"""
import sys
import mcrfpy
from mcrfpy import automation

FAILURES = []


def check(cond, msg):
    if not cond:
        print(f"FAIL: {msg}", file=sys.stderr)
        FAILURES.append(msg)


def vec(v):
    return (float(v[0]), float(v[1]))


def close(a, b, eps=1e-3):
    """Equal up to float32 rounding (bounds are float32; offsets are added in C++)."""
    return all(abs(x - y) <= eps for x, y in zip(a, b))


def make_all():
    """One instance of every drawable type."""
    return {
        "Frame": mcrfpy.Frame(pos=(30, 40), size=(80, 60)),
        "Caption": mcrfpy.Caption(text="hi", pos=(30, 40)),
        "Sprite": mcrfpy.Sprite(pos=(30, 40)),
        "Line": mcrfpy.Line(start=(30, 40), end=(110, 100)),
        "Circle": mcrfpy.Circle(center=(70, 70), radius=30),
        "Arc": mcrfpy.Arc(center=(70, 70), radius=30, start_angle=0, end_angle=90),
        "GridView": mcrfpy.Grid(grid_size=(5, 5), texture=mcrfpy.default_texture,
                                pos=(30, 40), size=(80, 60)),
        "Viewport3D": mcrfpy.Viewport3D(pos=(30, 40), size=(80, 60)),
        "ParticleEmitter": mcrfpy.ParticleEmitter(pos=(30, 40), rate=0),   # #107
        # #730 widgets
        "Button": mcrfpy.Button(pos=(30, 40), size=(80, 60), icon="x"),
        "ScrollView": mcrfpy.ScrollView(pos=(30, 40), size=(80, 60)),
        "TreeView": mcrfpy.TreeView(pos=(30, 40), size=(80, 60), root=mcrfpy.TreeNode("r")),
        "Panel": mcrfpy.Panel(pos=(30, 40), size=(80, 60), title="t"),
        "TextArea": mcrfpy.TextArea(pos=(30, 40), size=(80, 60)),
        "TextInput": mcrfpy.TextInput(pos=(30, 40), size=(80, 30)),
    }


def case_every_drawable_type_has_every_shared_member():
    # Discover drawable classes: anything exposing the shared hover surface.
    discovered = set()
    for name in dir(mcrfpy):
        obj = getattr(mcrfpy, name)
        if isinstance(obj, type) and all(
                hasattr(obj, a) for a in ("on_enter", "on_exit", "on_move", "hovered", "parent")):
            discovered.add(obj.__name__)
    drawables = make_all()
    covered = {type(d).__name__ for d in drawables.values()}
    check(discovered == covered,
          f"drawable types the module exports {sorted(discovered)} != the types this sweep "
          f"covers {sorted(covered)}: add the new type to make_all()")

    for tname, d in drawables.items():
        tag = tname
        for member in ("parent", "bounds", "global_bounds", "global_position", "hovered",
                       "on_enter", "on_exit", "on_move", "on_click", "visible", "opacity"):
            try:
                getattr(d, member)
            except Exception as e:
                check(False, f"{tag}.{member} getter raised {type(e).__name__}: {e}")
        check(d.parent is None, f"{tag}.parent should be None; got {d.parent!r}")
        check(d.hovered is False, f"{tag}.hovered should be False; got {d.hovered!r}")
        pos, size = d.bounds
        check(len(vec(pos)) == 2 and len(vec(size)) == 2, f"{tag}.bounds shape: {d.bounds}")
        # #668: unparented, global_bounds IS bounds, for every type
        check(vec(d.global_bounds[0]) == vec(pos) and vec(d.global_bounds[1]) == vec(size),
              f"{tag}.global_bounds {d.global_bounds} != bounds {d.bounds} (unparented)")
        gp = d.global_position

        # the three hover callbacks: set, read back, clear
        for cb in ("on_enter", "on_exit", "on_move"):
            fn = lambda pos: None
            try:
                setattr(d, cb, fn)
                check(getattr(d, cb) is fn, f"{tag}.{cb} did not read back what was set")
                setattr(d, cb, None)
                check(getattr(d, cb) is None, f"{tag}.{cb} not cleared by None")
            except Exception as e:
                check(False, f"{tag}.{cb} set/clear raised {type(e).__name__}: {e}")

        # parent: assignment and children.append both round-trip
        parent = mcrfpy.Frame(pos=(100, 200), size=(400, 400))
        try:
            d.parent = parent
            check(d.parent is parent, f"{tag}.parent after assignment is {d.parent!r}")
            d.parent = None
            check(d.parent is None, f"{tag}.parent not cleared by None")
            parent.children.append(d)
            check(d.parent is parent, f"{tag}.parent after children.append is {d.parent!r}")
            gp2 = d.global_position
            check(vec(gp2) == (vec(gp)[0] + 100, vec(gp)[1] + 200),
                  f"{tag}.global_position under a Frame at (100,200): {gp2} (was {gp})")
            # #668: parented, global_bounds is bounds offset by the parent chain
            gpos, gsize = d.global_bounds
            check(close(vec(gpos), (vec(pos)[0] + 100, vec(pos)[1] + 200)) and vec(gsize) == vec(size),
                  f"{tag}.global_bounds under a Frame at (100,200): {d.global_bounds} "
                  f"(bounds {d.bounds})")
        except Exception as e:
            check(False, f"{tag} parent round-trip raised {type(e).__name__}: {e}")


def case_viewport_bounds_match_pos_size():
    vp = mcrfpy.Viewport3D(pos=(30, 40), size=(80, 60))
    pos, size = vp.bounds
    check(vec(pos) == (30.0, 40.0) and vec(size) == (80.0, 60.0),
          f"Viewport3D.bounds {vp.bounds} != pos (30,40) size (80,60)")
    frame = mcrfpy.Frame(pos=(10, 20), size=(300, 300))
    frame.children.append(vp)
    check(vec(vp.global_position) == (40.0, 60.0), f"global_position {vp.global_position}")
    gpos, gsize = vp.global_bounds
    check(vec(gpos) == (40.0, 60.0) and vec(gsize) == (80.0, 60.0),
          f"global_bounds {vp.global_bounds}")


def inside(point, rect):
    (x, y), ((rx, ry), (rw, rh)) = point, (vec(rect[0]), vec(rect[1]))
    return rx <= x < rx + rw and ry <= y < ry + rh


def click_case(name, nested):
    """#668: a point on the shape lies inside its reported bounds, and a click at the same
    point in screen space (found through global_bounds) hits the shape."""
    scene = mcrfpy.Scene(name)
    scene.activate()
    if nested:
        host = mcrfpy.Frame(pos=(100, 50), size=(500, 500))
        scene.children.append(host)
        container = host.children
    else:
        container = scene.children
    # (drawable, a point ON it in its parent's coordinates)
    shapes = {
        "Caption": (mcrfpy.Caption(text="HIT", pos=(30, 40)), None),
        "Circle": (mcrfpy.Circle(center=(200, 70), radius=30), (200, 70)),
        # a quarter arc: its centre is NOT on it; the middle of its band is
        "Arc": (mcrfpy.Arc(center=(300, 70), radius=30, thickness=6,
                           start_angle=0, end_angle=90), (300 + 21.2, 70 + 21.2)),
        "Line": (mcrfpy.Line(start=(30, 150), end=(110, 210), thickness=4), (70, 180)),
        # axis-aligned: the bounds have height only because they include the thickness
        "HLine": (mcrfpy.Line(start=(150, 150), end=(250, 150), thickness=6), (200, 151)),
        "Frame": (mcrfpy.Frame(pos=(300, 150), size=(40, 30)), (320, 165)),
    }
    for tag, (d, _) in shapes.items():
        container.append(d)
    hits = []
    for tag, (d, on) in shapes.items():
        if on is None:  # Caption: the middle of its ink box
            (bx, by), (bw, bh) = vec(d.bounds[0]), vec(d.bounds[1])
            on = (bx + bw / 2, by + bh / 2)
        tag = f"{name}/{tag}"
        check(inside(on, d.bounds), f"{tag}: point {on} on the shape is outside bounds {d.bounds}")
        (bx, by), (gx, gy) = vec(d.bounds[0]), vec(d.global_bounds[0])
        screen = (on[0] - bx + gx, on[1] - by + gy)
        check(inside(screen, d.global_bounds),
              f"{tag}: screen point {screen} is outside global_bounds {d.global_bounds}")
        got = []
        d.on_click = lambda pos, button, action, got=got: got.append(action)
        automation.click((int(round(screen[0])), int(round(screen[1]))))
        check(len(got) > 0, f"{tag}: click at {screen} (inside global_bounds "
                            f"{d.global_bounds}) did not hit it")
        d.on_click = None


def hover_case(name, nested):
    scene = mcrfpy.Scene(name)
    scene.activate()
    vp = mcrfpy.Viewport3D(pos=(50, 50), size=(100, 100))
    if nested:
        frame = mcrfpy.Frame(pos=(100, 100), size=(400, 400))
        scene.children.append(frame)
        frame.children.append(vp)
        inside = (200, 200)    # centre of the viewport in screen space
        outside = (120, 120)   # on the frame, off the viewport
    else:
        scene.children.append(vp)
        inside = (100, 100)
        outside = (500, 500)
    ev = []
    vp.on_enter = lambda pos: ev.append("enter")
    vp.on_move = lambda pos: ev.append("move")
    vp.on_exit = lambda pos: ev.append("exit")

    automation.moveTo(outside)
    check(ev == [] and vp.hovered is False, f"{name}: nothing should fire off the viewport; got {ev}")
    automation.moveTo(inside)
    check(ev[:1] == ["enter"], f"{name}: moving onto the viewport should fire on_enter first; got {ev}")
    check(vp.hovered is True, f"{name}: hovered should be True over the viewport")
    automation.moveTo((inside[0] + 5, inside[1] + 5))
    check("move" in ev, f"{name}: moving within the viewport should fire on_move; got {ev}")
    check("exit" not in ev, f"{name}: no exit yet; got {ev}")
    automation.moveTo(outside)
    check(ev[-1:] == ["exit"], f"{name}: moving off the viewport should fire on_exit; got {ev}")
    check(vp.hovered is False, f"{name}: hovered should be False after leaving")
    n = len(ev)
    vp.on_enter = None
    automation.moveTo(inside)
    check("enter" not in ev[n:], f"{name}: cleared on_enter fired anyway; got {ev[n:]}")


def main():
    case_every_drawable_type_has_every_shared_member()
    case_viewport_bounds_match_pos_size()
    hover_case("vp633_top", nested=False)
    hover_case("vp633_nested", nested=True)
    click_case("click668_top", nested=False)
    click_case("click668_nested", nested=True)


if __name__ == "__main__":
    try:
        main()
        if FAILURES:
            print(f"\n{len(FAILURES)} FAILURE(S)", file=sys.stderr)
            sys.exit(1)
        print("PASS")
        sys.exit(0)
    except SystemExit:
        raise
    except Exception as e:
        print(f"\nTEST CRASHED: {e}", file=sys.stderr)
        import traceback
        traceback.print_exc()
        sys.exit(1)
