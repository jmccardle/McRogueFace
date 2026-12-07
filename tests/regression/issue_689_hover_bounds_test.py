#!/usr/bin/env python3
"""Regression test for #689: hover tested (pos, bounds size) instead of bounds.

PyScene::dispatch_hover built its hit rectangle as FloatRect(position, get_bounds().size).
That is only right when `pos` is the top-left corner of the box. A Circle's and an Arc's
pos is the centre, a Line's the midpoint, and a Caption's glyphs start past its pos, so
their hover area was offset from the shape: a Circle centred at (200, 200), radius 30,
entered at (250, 250) and not at (180, 180).

Hover now tests the rectangle `bounds` reports (in parent space; `global_bounds` on screen).
For each of Circle, Arc, Line and Caption, at top level and inside a Frame, this drives
real mouse moves (automation.moveTo) and checks:
  - each corner of global_bounds (inset by 1 px) is hovered (on_enter fires, hovered=True);
  - a point inside the old (pos, bounds size) rectangle but outside bounds is not.
"""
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
        "Arc": mcrfpy.Arc(center=(380, 200), radius=30, thickness=6,
                          start_angle=0, end_angle=90),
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
        for c in corners:
            pt = (int(round(c[0])), int(round(c[1])))
            automation.moveTo(FAR)
            ev.clear()
            automation.moveTo(pt)
            check(inside(pt, d.global_bounds),
                  f"{tag}: test point {pt} is not inside global_bounds {d.global_bounds}")
            check(d.hovered, f"{tag}: mouse at {pt}, inside global_bounds "
                             f"{d.global_bounds}, but hovered is False")
            check(ev == ["enter"], f"{tag}: moving to {pt} inside global_bounds "
                                   f"{d.global_bounds} gave {ev}, expected ['enter']")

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
