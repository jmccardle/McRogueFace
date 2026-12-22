"""A slide after a fade drew the outgoing scene with the fade's last colour (found by #732 S2).

SceneTransition kept its two sprites between transitions and only a fade set their colour, so a
slide after a fade on the same window drew the outgoing scene at whatever alpha the fade's last
drawn frame left (half, or nothing at all). A slide draws both scenes whole.
"""
import sys

import mcrfpy

W = 1024
w = mcrfpy.window


def px(b, x, y):
    i = (y * W + x) * 4
    return tuple(b[i:i + 4])


a = mcrfpy.Scene("fade_slide_a")
b = mcrfpy.Scene("fade_slide_b")
b.children.append(mcrfpy.Frame(pos=(0, 0), size=(100, 100), fill_color=(10, 200, 250)))
a.activate()
b.activate(mcrfpy.Transition.FADE, 1.0)
mcrfpy.step(0.5)
w.screenshot()            # the fade drawn mid-way: its sprites now carry half alpha
mcrfpy.step(1.0)
assert mcrfpy.current_scene is b
a.activate(mcrfpy.Transition.SLIDE_RIGHT, 1.0)
mcrfpy.step(0.5)
shot = w.screenshot()
got = px(shot, W // 2 + 10, 10)   # the outgoing scene, moved right by half the width
if got != (10, 200, 250, 255):
    print("FAIL: the outgoing scene of a slide after a fade is drawn %r, not whole" % (got,))
    sys.exit(1)
print("PASS")
sys.exit(0)
