#!/usr/bin/env python3
"""Regression test for #689: hover tested (pos, bounds size) instead of bounds.

PyScene::dispatch_hover built its hit rectangle as FloatRect(position, get_bounds().size).
That is only right when `pos` is the top-left corner of the box. A Circle's and an Arc's
pos is the centre, a Line's the midpoint, and a Caption's glyphs start past its pos, so
their hover area was offset from the shape: a Circle centred at (200, 200), radius 30,
entered at (250, 250) and not at (180, 180).

#692 (#730 step 2): hover tests the drawn shape, as clicks do -- the disc, the annulus
sector, the thick segment, a Caption's ink box -- and `bounds` is that shape's box.
For each of Circle, Arc, Line and Caption, at top level and inside a Frame, this drives
real mouse moves (automation.moveTo) and checks:
  - points on the shape are hovered (on_enter fires, hovered=True);
  - corners of global_bounds that are off the shape are not (a Caption's shape is its box,
    so its corners, inset by 1 px, are hovered);
  - a point inside the old (pos, bounds size) rectangle but outside bounds is not.
"""
import math
import sys
import mcrfpy
from mcrfpy import automation

FAILURES = []
FAR = (790, 590)  # over nothing in any case below


def check(cond, msg):
    if not cond:
        print(f"FAIL: {msg}", file=sys.stderr)
        FAILURES.append(msg)


def rect(r):
    (x, y), (w, h) = r
    return float(x), float(y), float(w), float(h)


def inside(p, r):
    x, y, w, h = rect(r)
    return x <= p[0] < x + w and y <= p[1] < y + h


def shapes():
    return {
        "Circle": mcrfpy.Circle(center=(200, 200), radius=30),
        # The upper-left quadrant: its box lies up and left of pos, so the old
        # (pos, size) rectangle misses it
        "Arc": mcrfpy.Arc(center=(380, 200), radius=30, thickness=6,
                          start_angle=180, end_angle=270),
        "Line": mcrfpy.Line(start=(60, 300), end=(160, 380), thickness=4),
        "Caption": mcrfpy.Caption(text="HOVER", pos=(250, 320), font_size=32),
    }


def run_case(name, nested):
    scene = mcrfpy.Scene(name)
    scene.activate()
    if nested:
        host = mcrfpy.Frame(pos=(40, 30), size=(700, 520))
        scene.children.append(host)
        container = host.children
    else:
        container = scene.children
    items = shapes()
    for d in items.values():
        container.append(d)

    for tag, d in items.items():
        tag = f"{name}/{tag}"
        gx, gy, gw, gh = rect(d.global_bounds)
        bx, by, _, _ = rect(d.bounds)
        check(gw > 2 and gh > 2, f"{tag}: global_bounds {d.global_bounds} too small to test")
        # parent -> screen offset
        ox, oy = gx - bx, gy - by
        ev = []
        d.on_enter = lambda pos, ev=ev: ev.append("enter")
        d.on_exit = lambda pos, ev=ev: ev.append("exit")

        corners = [(gx + 1, gy + 1), (gx + gw - 2, gy + 1),
                   (gx + 1, gy + gh - 2), (gx + gw - 2, gy + gh - 2)]
        kind = tag.split("/")[1]
        if kind == "Caption":
            on_shape, off_shape = corners, []
        elif kind == "Circle":
            cx, cy, r = float(d.center.x) + ox, float(d.center.y) + oy, float(d.radius)
            on_shape = [(cx, cy), (cx + r - 2, cy), (cx - r + 2, cy), (cx, cy + r - 2), (cx, cy - r + 2)]
            off_shape = corners
        elif kind == "Arc":
            cx, cy, r = float(d.center.x) + ox, float(d.center.y) + oy, float(d.radius)
            on_shape = [(cx + r * math.cos(math.radians(a)), cy + r * math.sin(math.radians(a)))
                        for a in (185, 225, 265)]
            off_shape = [(gx + gw - 2, gy + gh - 2)]   # the corner at the centre, inside the hole
        else:  # Line
            (sx, sy), (ex, ey) = (float(d.start.x) + ox, float(d.start.y) + oy), (float(d.end.x) + ox, float(d.end.y) + oy)
            on_shape = [(sx + (ex - sx) * t, sy + (ey - sy) * t) for t in (0.1, 0.5, 0.9)]
            off_shape = [(gx + gw - 2, gy + 1), (gx + 1, gy + gh - 2)]
        for c in on_shape:
            pt = (int(round(c[0])), int(round(c[1])))
            automation.moveTo(FAR)
            ev.clear()
            automation.moveTo(pt)
            check(inside(pt, d.global_bounds),
                  f"{tag}: test point {pt} on the shape is not inside global_bounds {d.global_bounds}")
            check(d.hovered, f"{tag}: mouse at {pt}, on the shape, but hovered is False")
            check(ev == ["enter"], f"{tag}: moving to {pt} on the shape gave {ev}, expected ['enter']")
        for c in off_shape:
            pt = (int(round(c[0])), int(round(c[1])))
            automation.moveTo(FAR)
            ev.clear()
            automation.moveTo(pt)
            check(not d.hovered and "enter" not in ev,
                  f"{tag}: mouse at {pt}, a corner of global_bounds off the shape, was hovered ({ev})")

        # Points of the old rectangle (pos, bounds size), on screen, that lie outside bounds.
        px, py = float(d.pos[0]) + ox, float(d.pos[1]) + oy
        old = ((px, py), (gw, gh))
        candidates = [(px + 1, py + 1), (px + gw - 2, py + 1),
                      (px + 1, py + gh - 2), (px + gw - 2, py + gh - 2)]
        stray = [(int(round(x)), int(round(y))) for x, y in candidates]
        stray = [p for p in stray if inside(p, old) and not inside(p, d.global_bounds)]
        check(len(stray) > 0, f"{tag}: no point of the old rect {old} lies outside "
                              f"global_bounds {d.global_bounds}; the case has no teeth")
        for pt in stray:
            automation.moveTo(FAR)
            ev.clear()
            automation.moveTo(pt)
            check(not d.hovered, f"{tag}: mouse at {pt}, outside global_bounds "
                                 f"{d.global_bounds}, but hovered is True")
            check("enter" not in ev, f"{tag}: on_enter fired at {pt}, outside "
                                     f"global_bounds {d.global_bounds}")
        automation.moveTo(FAR)
        d.on_enter = None
        d.on_exit = None


def main():
    run_case("hover689_top", nested=False)
    run_case("hover689_nested", nested=True)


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
