"""#730 (plan-730 §2): mcrfpy.Theme and the global mcrfpy.theme.

The widgets' colours, metrics and font, read live by every widget without a theme of its own
(and by the engine's console). This test covers the Python surface: the global instance,
fields and their validation, Theme(**fields), copy/update/reset, and identity. Widgets restyling
from it are tested with the widgets.
"""
import math
import sys

import mcrfpy

failures = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        failures.append(msg)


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


T = mcrfpy.theme
check(isinstance(T, mcrfpy.Theme), "mcrfpy.theme is a Theme")
check(mcrfpy.theme is mcrfpy.theme, "mcrfpy.theme is one object")
check("theme" in dir(mcrfpy), "dir(mcrfpy) lists theme")
raises(AttributeError, lambda: setattr(mcrfpy, "theme", mcrfpy.Theme()), "mcrfpy.theme cannot be replaced")
check("mcrfpy.theme" in repr(T), f"repr names the global: {T!r}")

# ---- defaults ---------------------------------------------------------------------------
check(T.font is None, "font defaults to None (mcrfpy.default_font)")
check(T.font_size == 16, f"font_size defaults to 16, got {T.font_size}")
check(T.panel_bg == mcrfpy.Color(24, 24, 32, 220), f"panel_bg default is translucent, got {T.panel_bg}")
check(T.input_bg == mcrfpy.Color(0, 0, 0, 150), f"input_bg default is translucent, got {T.input_bg}")
check(T.tooltip_delay == 0.5, f"tooltip_delay defaults to 0.5, got {T.tooltip_delay}")
check(T.outline_thickness == 1.0 and T.padding == 4.0 and T.caret_blink == 0.5, "float defaults")
check(isinstance(T.ansi, tuple) and len(T.ansi) == 16 and all(isinstance(c, mcrfpy.Color) for c in T.ansi),
      "ansi is a tuple of 16 Colors")
pal = mcrfpy.TerminalLayer(grid_size=(2, 2)).palette[:16]
check([(c.r, c.g, c.b) for c in T.ansi] == [(c.r, c.g, c.b) for c in pal],
      "ansi defaults to a terminal's built-in palette 0-15 (a default theme recolours nothing)")

# ---- every field: writable, documented with its type ------------------------------------
fields = sorted(n for n, d in vars(mcrfpy.Theme).items()
                if not n.startswith("_") and hasattr(d, "__set__"))
for name in ("text", "text_muted", "error", "accent", "selection_bg", "caret", "caret_blink",
             "panel_bg", "panel_outline", "panel_outline_focused", "outline_thickness", "padding",
             "title_bg", "title_bg_focused", "title_text", "title_text_focused",
             "input_bg", "input_bg_focused", "input_outline", "input_outline_focused",
             "button_bg", "button_bg_hover", "button_bg_pressed", "button_bg_toggled",
             "button_icon", "button_icon_toggled", "tooltip_bg", "tooltip_text", "tooltip_delay",
             "scrollbar", "scrollbar_thumb", "tree_row_selected_bg", "tree_row_selected_bg_unfocused",
             "tree_row_hover_bg", "tree_expander", "tree_guide", "tree_python_marker", "ansi",
             "syntax_keyword", "syntax_keyword_constant", "syntax_soft_keyword", "syntax_builtin",
             "syntax_definition", "syntax_string", "syntax_number", "syntax_comment", "syntax_op",
             "syntax_prompt", "font", "font_size"):
    check(name in fields, f"Theme.{name} is a writable field")
for name in fields:
    doc = getattr(mcrfpy.Theme, name).__doc__ or ""
    check("(" in doc and "read-only" not in doc, f"Theme.{name} is documented with a type: {doc[:40]!r}")
colour_fields = [n for n in fields if isinstance(getattr(T, n), mcrfpy.Color)]
check(len(colour_fields) >= 40, f"{len(colour_fields)} colour fields")

# ---- colours: what Color() accepts, nothing else (#450) ---------------------------------
t = mcrfpy.Theme()
check(t is not T and isinstance(t, mcrfpy.Theme), "Theme() is a new theme")
t.text = (1, 2, 3)
check(t.text == mcrfpy.Color(1, 2, 3, 255), "a tuple sets a colour")
t.text = "red"
check(t.text == mcrfpy.Color("red"), "a colour name sets a colour")
t.text = mcrfpy.Color(4, 5, 6, 7)
check(t.text == mcrfpy.Color(4, 5, 6, 7), "a Color sets a colour, alpha kept")
c = t.text
c.r = 99
check(t.text.r == 4, "a colour read back is a value: changing it changes nothing")
raises(TypeError, lambda: setattr(t, "text", None), "None is not a colour")
raises(ValueError, lambda: setattr(t, "text", (300, 0, 0)), "out-of-range component refused")
check(t.text == mcrfpy.Color(4, 5, 6, 7), "a refused colour leaves the field unchanged")
raises(TypeError, lambda: delattr(t, "text"), "a field cannot be deleted")

# ---- floats -------------------------------------------------------------------------------
t.tooltip_delay = 0
check(t.tooltip_delay == 0.0, "tooltip_delay 0 (show at once)")
t.outline_thickness = 2
check(t.outline_thickness == 2.0, "an int sets a float field")
raises(ValueError, lambda: setattr(t, "padding", -1), "negative padding refused")
raises(ValueError, lambda: setattr(t, "caret_blink", math.nan), "nan refused")
raises(ValueError, lambda: setattr(t, "caret_blink", math.inf), "infinity refused")
raises(TypeError, lambda: setattr(t, "padding", "4"), "a str is not a float")

# ---- font, font_size ----------------------------------------------------------------------
f = mcrfpy.Font("assets/McRogueFaceMono-Regular.ttf")
t.font = f
check(t.font is f, "font keeps the Font's identity")
t.font = None
check(t.font is None, "font None restores the default font")
raises(TypeError, lambda: setattr(t, "font", "assets/McRogueFaceMono-Regular.ttf"), "a path is not a Font")
t.font_size = 24
check(t.font_size == 24, "font_size set")
for bad in (0, 2049, -3):
    raises(ValueError, lambda bad=bad: setattr(t, "font_size", bad), f"font_size {bad} refused")
raises(TypeError, lambda: setattr(t, "font_size", 12.0), "a float font_size refused")
raises(TypeError, lambda: setattr(t, "font_size", True), "a bool font_size refused")

# ---- ansi ---------------------------------------------------------------------------------
t.ansi = [(i, i, i) for i in range(16)]
check([c.r for c in t.ansi] == list(range(16)), "ansi set from 16 colours")
before = t.ansi
raises(ValueError, lambda: setattr(t, "ansi", [(0, 0, 0)] * 15), "15 colours refused")
raises(ValueError, lambda: setattr(t, "ansi", [(0, 0, 0)] * 15 + [(999, 0, 0)]), "a bad colour refused")
raises(TypeError, lambda: setattr(t, "ansi", "red"), "a str is not a palette")
check(t.ansi == before, "a refused palette leaves ansi unchanged (all or nothing)")

# ---- Theme(**fields) ----------------------------------------------------------------------
k = mcrfpy.Theme(text="blue", font_size=20, padding=8)
check(k.text == mcrfpy.Color("blue") and k.font_size == 20 and k.padding == 8.0, "Theme(**fields) sets them")
check(k.panel_bg == mcrfpy.Color(24, 24, 32, 220), "other fields are the defaults")
check(mcrfpy.Theme().panel_bg == mcrfpy.Color(24, 24, 32, 220), "Theme() starts from the defaults")
raises(TypeError, lambda: mcrfpy.Theme(colour="red"), "an unknown field is refused")
raises(TypeError, lambda: mcrfpy.Theme((1, 2, 3)), "positional arguments are refused")
raises(ValueError, lambda: mcrfpy.Theme(font_size=0), "a bad field value is refused at construction")

# ---- copy / update / reset ----------------------------------------------------------------
t.syntax_comment = (10, 20, 30)
d = t.copy()
check(isinstance(d, mcrfpy.Theme) and d is not t, "copy() is a new Theme")
check(all(getattr(d, n) == getattr(t, n) for n in fields), "copy() has every field")
d.syntax_comment = (1, 1, 1)
check(t.syntax_comment == mcrfpy.Color(10, 20, 30), "a copy is independent")
t.update(d)
check(all(getattr(d, n) == getattr(t, n) for n in fields), "update() copies every field")
raises(TypeError, lambda: t.update({"text": "red"}), "update() takes a Theme")
t.reset()
fresh = mcrfpy.Theme()
check(all(getattr(fresh, n) == getattr(t, n) for n in fields), "reset() restores every default")

# ---- the global, live ---------------------------------------------------------------------
saved = T.copy()
T.panel_bg = (1, 2, 3, 4)
check(mcrfpy.theme.panel_bg == mcrfpy.Color(1, 2, 3, 4), "a change to mcrfpy.theme is seen through mcrfpy.theme")
T.__init__(font_size=30)
check(mcrfpy.theme is T and T.font_size == 30 and T.panel_bg == mcrfpy.Color(24, 24, 32, 220),
      "re-running __init__ on mcrfpy.theme resets it in place (it stays the global)")
T.update(saved)
check(all(getattr(saved, n) == getattr(T, n) for n in fields), "update() restores the global from a copy")

if failures:
    print(f"FAIL: {len(failures)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
