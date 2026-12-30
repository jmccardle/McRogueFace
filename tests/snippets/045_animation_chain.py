# mcrf: objects=[AnimationChain,Caption,Color,Easing,Frame,Scene] verified=0.7.0-preview.3 status=ok
# Animation Chain - Sequential animations, run by the engine
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

scene.children.append(mcrfpy.Frame(
    pos=(0, 0), size=(1024, 768),
    fill_color=mcrfpy.Color(30, 30, 40)
))

frame = mcrfpy.Frame(
    pos=(100, 100), size=(100, 100),
    fill_color=mcrfpy.Color(255, 100, 100)
)
scene.children.append(frame)

status = mcrfpy.Caption(text="Step 1: Moving right", pos=(380, 620))
scene.children.append(status)

def say(text):
    # A callable step: one Python call, when the chain reaches it
    return lambda: setattr(status, "text", text)

ease = mcrfpy.Easing.EASE_IN_OUT

# One fire-and-forget call: the engine runs every step, then starts over.
# A zero-duration step sets a property instantly (no Python involved).
mcrfpy.AnimationChain(
    say("Step 1: Moving right"),
    (frame, "fill_color", (255, 100, 100), 0),
    (frame, "x", 824, 1.0, ease),
    say("Step 2: Moving down"),
    (frame, "fill_color", (100, 255, 100), 0),
    (frame, "y", 568, 1.0, ease),
    say("Step 3: Moving left"),
    (frame, "fill_color", (100, 100, 255), 0),
    (frame, "x", 100, 1.0, ease),
    say("Step 4: Moving up - Complete!"),
    (frame, "fill_color", (255, 255, 100), 0),
    (frame, "y", 100, 1.0, ease),
    mcrfpy.delay(5.0),   # 4s of motion + 5s pause, as before
    loop=True,
).start()
