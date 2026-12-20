"""A scene transition whose render targets cannot be created raises (#755).

SceneTransition::start() used to ignore sf::RenderTexture::create()'s result: the switch
"succeeded" and the transition drew from targets that did not exist. A game resolution
wider than any texture can be (here 100000 px) makes the creation fail. The activation
must raise RuntimeError, start no transition and leave the current scene as it was; a
transition at a normal size afterwards still works, and so does an immediate switch at
the oversized resolution, which needs no target.
"""
import sys

import mcrfpy

a = mcrfpy.Scene("t755_a")
a.activate()
b = mcrfpy.Scene("t755_b")
original = mcrfpy.window.game_resolution
mcrfpy.window.game_resolution = (100000, 64)

for how in ("activate", "current_scene"):
    try:
        if how == "activate":
            b.activate(transition=mcrfpy.Transition.FADE, duration=0.5)
        else:
            mcrfpy.default_transition = mcrfpy.Transition.FADE
            mcrfpy.default_transition_duration = 0.5
            try:
                mcrfpy.current_scene = b
            finally:
                mcrfpy.default_transition = mcrfpy.Transition.NONE
                mcrfpy.default_transition_duration = 0.0
    except RuntimeError as e:
        msg = str(e)
        assert "render target" in msg and "100000x64" in msg, msg
    else:
        print(f"FAIL: {how} with an impossible transition target did not raise")
        sys.exit(1)
    assert mcrfpy.current_scene is a, f"{how}: scene changed anyway: {mcrfpy.current_scene!r}"
    mcrfpy.step(1.0)  # no transition was started, so nothing completes into b
    assert mcrfpy.current_scene is a, f"{how}: a transition ran: {mcrfpy.current_scene!r}"

b.activate()  # immediate: no render target needed
assert mcrfpy.current_scene is b, mcrfpy.current_scene
a.activate()

mcrfpy.window.game_resolution = original
b.activate(transition=mcrfpy.Transition.FADE, duration=0.1)
for _ in range(20):
    mcrfpy.step(0.016)
assert mcrfpy.current_scene is b, f"normal transition did not complete: {mcrfpy.current_scene!r}"

print("PASS")
sys.exit(0)
