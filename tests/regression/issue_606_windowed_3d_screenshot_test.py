"""#606 -- windowed automation.screenshot() of a scene with a Viewport3D shows the 3D frame.

Before the fix the windowed screenshot was entirely black: the screenshot renders into an
offscreen RenderTexture (#568), and Viewport3D's blit ended by binding framebuffer 0 (the
window) instead of the one that was bound, so the blit sprite and everything drawn after
the viewport went to the window's back buffer, not to the screenshot.

Each case runs in a child engine (_vp3d_capture_child.py) WINDOWED: the suite runs under
Xvfb, so a display exists. The 'after' case also reads the real window back from the X
server after a screenshot and some normal frames, to show the window is still right.
"""
import os
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _vp3d_capture_common as common  # noqa: E402

common.run_cases(windowed=True, cases=("basic", "twice", "clip", "cache", "after"))
common.finish()
