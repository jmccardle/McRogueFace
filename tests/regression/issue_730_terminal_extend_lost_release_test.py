"""#730 (review): a Shift+press selection extension whose left release is lost ends cleanly.

A Shift+left press with a selection present extends it, and motion keeps moving its end until the
left release. If that release is lost, the extension used to stay on: a press of another button
left it running, so every later motion was swallowed by it (never reported to the program), and the
selection was never completed. Now any button press, and focus loss (term.focus(False)), complete
the extension (on_select gets the extended text) before the event is handled as usual.
"""
import os
import sys

import mcrfpy

errors = []


def test(name, cond, msg=""):
    print(("  PASS: " if cond else "  FAIL: ") + name + ("" if cond else f" {msg}"))
    if not cond:
        errors.append(name)


FONTS = os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "assets", "fonts")
FONT = mcrfpy.Font(os.path.join(FONTS, "DejaVuSansMono-Bold.ttf"))
TEX = mcrfpy.Texture.from_font(FONT, 16, codepoints=[(0x20, 0x7E)])
B = mcrfpy.MouseButton
S = mcrfpy.InputState
ANY_MOTION = b"\x1b[?1003h\x1b[?1006h\x1b[?1004h"   # report every motion (SGR) and focus


class Term:
    def __init__(self):
        self.out, self.sel = [], []
        self.t = mcrfpy.TerminalLayer(texture=TEX, grid_size=(20, 4), on_output=self.out.append)
        self.t.on_select = self.sel.append
        self.t.write(b"hello world\r\nsecond line")
        self.out.clear()

    def sent(self):
        b = b"".join(self.out)
        self.out.clear()
        return b

    def extend_and_lose_release(self):
        self.t.mouse((0.1, 0), B.LEFT, S.PRESSED)
        self.t.mouse((4.9, 0))
        self.t.mouse((4.9, 0), B.LEFT, S.RELEASED)
        assert self.t.selected_text() == "hello", self.t.selected_text()
        self.t.write(ANY_MOTION)
        self.sent()
        self.t.mouse((10.5, 0), B.LEFT, S.PRESSED, mods="shift")   # extends; its release is lost
        self.t.mouse((10.5, 0), mods="shift")


print("=== another button's press ===")
m = Term()
m.extend_and_lose_release()
test("the extension moved the end", m.t.selected_text() == "hello world", repr(m.t.selected_text()))
m.sel.clear()
m.t.mouse((3, 1), B.RIGHT, S.PRESSED)
test("a right press completes the extension (on_select gets the extended text)",
     m.sel == ["hello world"], repr(m.sel))
m.t.mouse((3, 1), B.RIGHT, S.RELEASED)
m.sent()
m.t.mouse((6, 1))
test("later motion is reported to the program, not swallowed by the extension", m.sent() != b"", "")

print("=== focus loss ===")
m = Term()
m.extend_and_lose_release()
m.sel.clear()
m.t.focus(False)
test("focus loss completes the extension", m.sel == ["hello world"], repr(m.sel))
test("the selection stays", m.t.selected_text() == "hello world", repr(m.t.selected_text()))
m.sent()
m.t.mouse((6, 1))
test("later motion is reported, the selection's end stays",
     m.sent() != b"" and m.t.selected_text() == "hello world", repr(m.t.selected_text()))

if errors:
    print(f"FAIL: {len(errors)} failure(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
