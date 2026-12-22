# mcrf: objects=[Caption,Frame,Scene] verified=0.7.0-preview.1 status=ok
# A transparent window: the desktop shows through what the scene leaves clear
import mcrfpy

window = mcrfpy.window
try:
    window.transparent = True      # the clear becomes (0, 0, 0, 0)
except RuntimeError as why:        # no compositing manager: carry on opaque, say why
    print(why)

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

# A translucent card: half the desktop shows through it
card = mcrfpy.Frame(pos=(312, 234), size=(400, 300), fill_color=(20, 30, 60, 160),
                    outline=2, outline_color=(120, 160, 255))
scene.children.append(card)
card.children.append(mcrfpy.Caption(text="Hello, desktop", pos=(24, 20),
                                    fill_color=(255, 220, 100)))
card.children.append(mcrfpy.Caption(text="Outside this card: the desktop.",
                                    pos=(24, 64), fill_color=(220, 220, 230)))

# An opaque badge on the card, and a faint glow beside it
card.children.append(mcrfpy.Frame(pos=(24, 120), size=(120, 120), fill_color=(200, 80, 60)))
card.children.append(mcrfpy.Frame(pos=(168, 120), size=(200, 120), fill_color=(255, 255, 255, 40)))
