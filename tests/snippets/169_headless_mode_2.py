# mcrf: objects=[Color,Frame,Scene] verified=0.7.0-preview.1 status=ok
import mcrfpy
from mcrfpy import automation

scene = mcrfpy.Scene("test")
ui = scene.children

frame = mcrfpy.Frame(pos=(100, 100), size=(200, 200),
                      fill_color=mcrfpy.Color(255, 0, 0))
ui.append(frame)
mcrfpy.current_scene = scene

# A screenshot draws the scene as it is now, then saves it (no timer or frame needed)
automation.screenshot("/tmp/red_frame.png")

# Change to green
frame.fill_color = mcrfpy.Color(0, 255, 0)

# The next screenshot draws again, so it shows green
automation.screenshot("/tmp/green_frame.png")
