"""#577 TerminalLayer mouse selection: drag to select (Shift+drag while the program reports the
mouse), selected_text(), on_select, clear_selection(), what clears a selection, and the highlight."""
import atexit
import gc
import os
import shutil
import sys
import tempfile
import weakref

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _png  # noqa: E402
import mcrfpy  # noqa: E402
from mcrfpy import automation  # noqa: E402

errors = []
TMP = tempfile.mkdtemp(prefix="mcrf577_")
atexit.register(shutil.rmtree, TMP, True)


def test(name, cond, msg=""):
    if cond:
        print(f"  PASS: {name}")
    else:
        errors.append(name)
        print(f"  FAIL: {name} {msg}")


FONTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "fonts")
FONT = mcrfpy.Font(os.path.join(FONTS, "DejaVuSansMono-Bold.ttf"))
TEX = mcrfpy.Texture.from_font(FONT, 16, codepoints=[(0x20, 0x7E), (0x6F22, 0x6F22)])
CW, CH = TEX.sprite_width, TEX.sprite_height

B = mcrfpy.MouseButton
S = mcrfpy.InputState
K = mcrfpy.Key
REPORT = b"\x1b[?1000h\x1b[?1006h"


class Term:
    def __init__(self, cols=20, rows=4, text=b"hello world\r\nsecond line", scrollback=100):
        self.out = []
        self.sel = []
        self.t = mcrfpy.TerminalLayer(texture=TEX, grid_size=(cols, rows), scrollback=scrollback,
                                      on_output=self.out.append)
        self.t.on_select = self.sel.append
        if text:
            self.t.write(text)
        self.out.clear()

    def sent(self):
        b = b"".join(self.out)
        self.out.clear()
        return b

    def drag(self, a, b, mods=""):
        self.t.mouse(a, B.LEFT, S.PRESSED, mods=mods)
        self.t.mouse(b, mods=mods)
        self.t.mouse(b, B.LEFT, S.RELEASED, mods=mods)


# --- API surface -------------------------------------------------------------------------------
print("=== API ===")
m = Term()
test("no selection: selected_text() is None", m.t.selected_text() is None)
test("on_select round-trips", m.t.on_select == m.sel.append)
m.t.on_select = None
test("on_select None", m.t.on_select is None)
try:
    m.t.on_select = 5
    test("non-callable on_select raises TypeError", False)
except TypeError:
    test("non-callable on_select raises TypeError", True)
d = mcrfpy.TerminalLayer(texture=TEX)
test("a layer with no size has no selection", d.selected_text() is None)
d.clear_selection()   # no size: nothing to clear, does not raise
test("clear_selection on a layer with no size is a no-op", d.selected_text() is None)

# --- reporting off: a plain drag selects ---------------------------------------------------
print("=== reporting off ===")
m = Term()
m.drag((0.1, 0), (4.9, 0))
test("drag selects", m.t.selected_text() == "hello", repr(m.t.selected_text()))
test("on_select gets the text once", m.sel == ["hello"], repr(m.sel))
test("nothing sent to the program", m.sent() == b"")
m.t.mouse((3, 1), B.LEFT, S.PRESSED, mods="")
test("a press clears the selection", m.t.selected_text() is None)
m.t.mouse((3, 1), B.LEFT, S.RELEASED, mods="")
test("a click (no drag) makes no selection and calls nothing", m.t.selected_text() is None and m.sel == ["hello"])

m = Term()
m.drag((4.9, 0), (0.1, 0))
test("a drag right-to-left selects the same cells", m.t.selected_text() == "hello", repr(m.t.selected_text()))
m = Term()
m.drag((6.1, 0), (5.9, 1))
test("multi-line: rows joined by a newline", m.t.selected_text() == "world\nsecond", repr(m.t.selected_text()))
m = Term(text=b"hi\r\nthere")
m.drag((0.1, 0), (19.9, 1))
test("trailing blanks of each row are trimmed", m.t.selected_text() == "hi\nthere", repr(m.t.selected_text()))
m = Term(text=b"hi")
m.drag((0.1, 0), (19.9, 3))
test("blank rows at the end are dropped", m.t.selected_text() == "hi", repr(m.t.selected_text()))
m = Term(text=b"")
m.drag((0.1, 1), (5.9, 1))
test("a selection of blanks is the empty string, not None", m.t.selected_text() == "", repr(m.t.selected_text()))
test("and on_select gets ''", m.sel == [""], repr(m.sel))
m = Term(cols=10, text=b"abcdefghijKLMNO")
m.drag((0.1, 0), (4.9, 1))
test("a soft-wrapped line comes out as one line", m.t.selected_text() == "abcdefghijKLMNO", repr(m.t.selected_text()))
m = Term(text="a漢b".encode())
m.drag((0.1, 0), (3.9, 0))
test("a wide character comes out once", m.t.selected_text() == "a漢b", repr(m.t.selected_text()))
m = Term()
m.drag((0.1, 0), (99, 0))
test("a drag past the edge is clamped to the layer", m.t.selected_text() == "hello world", repr(m.t.selected_text()))

# --- reporting on: Shift bypasses it ---------------------------------------------------------
print("=== reporting on ===")
m = Term(text=REPORT + b"hello world")
m.drag((0.1, 0), (4.9, 0))
test("a plain drag is reported, not selected", m.t.selected_text() is None and m.sent() != b"")
m.drag((0.1, 0), (4.9, 0), mods="shift")
test("Shift+drag selects", m.t.selected_text() == "hello", repr(m.t.selected_text()))
test("Shift+drag sends nothing", m.sent() == b"")
test("on_select called", m.sel == ["hello"], repr(m.sel))
m.t.mouse((1, 1), B.LEFT, S.PRESSED, mods="")
test("a reported press clears the selection", m.t.selected_text() is None)
m.t.mouse((1, 1), B.LEFT, S.RELEASED, mods="")
m.sent()
m.drag((0.1, 0), (4.9, 0), mods="shift")
m.t.scroll((1, 1), (0, 1), mods="")
test("a wheel step does not clear it", m.t.selected_text() == "hello")
m.t.mouse((1, 1), B.RIGHT, S.PRESSED, mods="shift")
test("a press of another button clears it", m.t.selected_text() is None)

# Shift+drag over scrolled-back content while scroll_on_input would swallow a plain press (#573)
m = Term(cols=10, rows=3, text=REPORT + b"\r\n".join(b"line%d" % i for i in range(10)))
m.t.scroll_history(3)
view = m.t.screen_text().split("\n")
m.t.mouse((0.1, 0), B.LEFT, S.PRESSED, mods="")
test("(#573) a plain press while scrolled back is still swallowed", m.sent() == b"" and m.t.selected_text() is None)
m.t.mouse((0.1, 0), B.LEFT, S.RELEASED, mods="")
m.drag((0.1, 0), (4.9, 1), mods="shift")
test("Shift+drag selects scrolled-back rows", m.t.selected_text() == view[0] + "\n" + view[1],
     f"{m.t.selected_text()!r} vs {view[:2]!r}")
test("it does not snap to live", m.t.scroll_offset == 3)
test("and sends nothing", m.sent() == b"")
m.t.scroll_history(-3)
test("scrolling does not clear it", m.t.selected_text() == view[0] + "\n" + view[1])
m.t.write(b"\r\nmore\r\nmore")
test("output elsewhere does not clear it; it follows its rows into history",
     m.t.selected_text() == view[0] + "\n" + view[1], repr(m.t.selected_text()))

# --- what else clears it -----------------------------------------------------------------------
print("=== clearing ===")
for name, act in [("text()", lambda t: t.text("x")),
                  ("a key press that sends bytes", lambda t: t.key(K.UP, S.PRESSED)),
                  ("paste()", lambda t: t.paste("x")),
                  ("clear_selection()", lambda t: t.clear_selection()),
                  ("a full reset (RIS)", lambda t: t.write(b"\x1bc"))]:
    m = Term()
    m.drag((0.1, 0), (4.9, 0))
    act(m.t)
    test(f"{name} clears it", m.t.selected_text() is None, repr(m.t.selected_text()))
for name, act in [("a modifier key alone", lambda t: t.key(K.LEFT_SHIFT, S.PRESSED)),
                  ("a key release", lambda t: t.key(K.UP, S.RELEASED)),
                  ("focus()", lambda t: t.focus(True))]:
    m = Term()
    m.drag((0.1, 0), (4.9, 0))
    act(m.t)
    test(f"{name} does not clear it", m.t.selected_text() == "hello", repr(m.t.selected_text()))
m = Term()
m.drag((0.1, 0), (4.9, 0))
m.t.resize(30, 4)
test("resize keeps it (the text reflows with it)", m.t.selected_text() == "hello", repr(m.t.selected_text()))

# The program switches screens mid-drag: the drag ends, nothing is selected or reported.
m = Term()
m.t.mouse((0.1, 0), B.LEFT, S.PRESSED, mods="")
m.t.write(b"\x1b[?1049hALT SCREEN")
m.t.mouse((4.9, 0), mods="")
m.t.mouse((4.9, 0), B.LEFT, S.RELEASED, mods="")
test("a screen switch mid-drag selects nothing", m.t.selected_text() is None and m.sel == [], repr(m.sel))

m = Term()
m.drag((0.1, 0), (4.9, 0))
m.t.write(b"\x1b[?1049h")
test("switching to the alternate screen clears it", m.t.selected_text() is None)
m.t.write(b"\x1b[?1049l")
test("and it does not come back on the way out", m.t.selected_text() is None)

m = Term(cols=10, rows=2, text=b"first", scrollback=1)
m.drag((0.1, 0), (4.9, 0))
m.t.write(b"\r\n" + b"\r\n".join(b"row%d" % i for i in range(100)))
test("output that moves it into history keeps it", m.t.selected_text() == "first", repr(m.t.selected_text()))
m.t.write(b"\r\n" + b"\r\n".join(b"row%d" % i for i in range(10000)))
test("it is gone once its rows are pruned from the scrollback", m.t.selected_text() is None, repr(m.t.selected_text()))
test("and on_select was not called again", m.sel == ["first"], repr(m.sel))

m = Term(text=b"hello")
m.t.mouse((0.1, 0), B.LEFT, S.PRESSED, mods="")
m.t.write(b"\x1bcafter reset")
m.t.mouse((4.9, 0), mods="")
m.t.mouse((4.9, 0), B.LEFT, S.RELEASED, mods="")
test("a reset mid-drag: the drag goes on over the new screen", m.t.selected_text() == "after", repr(m.t.selected_text()))

# --- on_select errors and re-entrancy -----------------------------------------------------------
print("=== callbacks ===")


class Boom(Exception):
    pass


def boom(text):
    raise Boom(text)


m = Term()
m.t.on_select = boom
m.t.mouse((0.1, 0), B.LEFT, S.PRESSED, mods="")
m.t.mouse((4.9, 0), mods="")
try:
    m.t.mouse((4.9, 0), B.LEFT, S.RELEASED, mods="")
    test("an exception in on_select propagates out of mouse()", False)
except Boom as e:
    test("an exception in on_select propagates out of mouse()", str(e) == "hello")
test("the selection stays after a failing on_select", m.t.selected_text() == "hello")

m = Term()
m.t.on_select = lambda text: m.t.clear_selection()
m.drag((0.1, 0), (4.9, 0))
test("on_select may clear the selection", m.t.selected_text() is None)

c = mcrfpy.TerminalLayer(texture=TEX, grid_size=(4, 1))
c.on_select = lambda s, c=c: None
cref = weakref.ref(c)
del c
gc.collect()
test("cycle layer -> on_select -> layer is collected", cref() is None)

# --- highlight ---------------------------------------------------------------------------------
print("=== highlight ===")
m = Term(cols=8, rows=2, text=b"")
m.t.show_cursor = False
sc = mcrfpy.Scene("t577")
bg = mcrfpy.ColorLayer(z_index=-3, name="bg")
g = mcrfpy.Grid(grid_size=(8, 2), pos=(0, 0), size=(8 * CW, 2 * CH), texture=TEX, layers=[bg, m.t])
g.center = (8 * CW / 2, 2 * CH / 2)
bg.fill(mcrfpy.Color(0, 0, 255))
sc.children.append(g)
mcrfpy.current_scene = sc


def shot(name):
    path = os.path.join(TMP, name + ".png")
    mcrfpy.step(0)
    automation.screenshot(path)
    return _png.read_png(path, crop_w=8 * CW, crop_h=2 * CH)


def px(img, cx, cy):
    w, h, ch, data = img
    i = ((cy * CH + CH // 2) * w + cx * CW + CW // 2) * ch
    return tuple(data[i:i + 3])


img = shot("before")
test("an unselected blank cell shows what is under the layer", px(img, 1, 0) == (0, 0, 255), px(img, 1, 0))
m.drag((0.1, 0), (2.9, 0))
img = shot("selected")
test("a selected blank cell is drawn inverted (default fg)", px(img, 1, 0) == (255, 255, 255), px(img, 1, 0))
test("cells outside the selection are not", px(img, 4, 0) == (0, 0, 255), px(img, 4, 0))
m.t.clear_selection()
img = shot("cleared")
test("clearing removes the highlight", px(img, 1, 0) == (0, 0, 255), px(img, 1, 0))

if errors:
    print(f"FAIL: {len(errors)} failed: {errors}")
    sys.exit(1)
print("PASS")
sys.exit(0)
