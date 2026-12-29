#!/usr/bin/env python3
"""#825: UICollection's repr names every child under its Python type, never "UIDrawable".

Builds one of every mcrfpy.Drawable subclass the module exports (found by
introspection, so a new drawable is held to this test automatically) and checks
the repr counts it under its own type name.
"""
import sys
import re
import mcrfpy

FAILURES = []


def check(cond, msg):
    if not cond:
        print(f"FAIL: {msg}", file=sys.stderr)
        FAILURES.append(msg)


def kinds():
    out = []
    for name in sorted(dir(mcrfpy)):
        obj = getattr(mcrfpy, name)
        if isinstance(obj, type) and issubclass(obj, mcrfpy.Drawable) and obj is not mcrfpy.Drawable:
            if obj not in out:   # Grid is an alias of GridView: one type
                out.append(obj)
    return out


def shown(cls):
    """The repr's name for a type: Grid is the public name of GridView."""
    return "Grid" if cls is mcrfpy.Grid else cls.__name__


def main():
    classes = kinds()
    classes.sort(key=lambda c: shown(c))
    names = {shown(c) for c in classes}
    for expected in ("Frame", "Caption", "Sprite", "Grid", "Line", "Circle", "Arc",
                     "Viewport3D"):
        check(expected in names, f"{expected} should be an exported Drawable ({sorted(names)})")

    # One collection per kind: the repr is exactly "1 <TypeName>".
    for cls in classes:
        scene = mcrfpy.Scene("repr_" + shown(cls))
        obj = cls()
        scene.children.append(obj)
        r = repr(scene.children)
        check(r == f"<UICollection (1 objects: 1 {shown(cls)})>",
              f"{shown(cls)}: unexpected repr {r}")

    # All of them together: each named once, in order of first appearance.
    scene = mcrfpy.Scene("repr_all")
    objs = [cls() for cls in classes]
    for o in objs:
        scene.children.append(o)
    r = repr(scene.children)
    print(f"repr: {r}")
    check("UIDrawable" not in r and "Drawable" not in r, f"no 'Drawable' bucket: {r}")
    body = re.match(r"<UICollection \((\d+) objects: (.*)\)>$", r)
    check(body is not None, f"format: {r}")
    if body:
        check(int(body.group(1)) == len(objs), f"total count: {r}")
        parts = body.group(2).split(", ")
        check(parts == [f"1 {shown(c)}" for c in classes], f"order/names: {parts}")

    # Plural and first-appearance order.
    scene = mcrfpy.Scene("repr_plural")
    ui = scene.children
    for o in (mcrfpy.Line(), mcrfpy.Frame(), mcrfpy.Line(), mcrfpy.Circle(), mcrfpy.Line()):
        ui.append(o)
    check(repr(ui) == "<UICollection (5 objects: 3 Lines, 1 Frame, 1 Circle)>",
          f"plural/order: {repr(ui)}")

    # A user subclass counts under the mcrfpy type it derives from.
    class MyLine(mcrfpy.Line):
        pass
    scene = mcrfpy.Scene("repr_sub")
    scene.children.append(MyLine())
    scene.children.append(mcrfpy.Line())
    check(repr(scene.children) == "<UICollection (2 objects: 2 Lines)>",
          f"subclass: {repr(scene.children)}")

    # Empty collection keeps its format.
    check(repr(mcrfpy.Scene("repr_empty").children) == "<UICollection (0 objects: )>",
          "empty collection")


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
    except Exception:
        import traceback
        traceback.print_exc()
        sys.exit(1)
