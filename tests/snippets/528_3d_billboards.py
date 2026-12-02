# mcrf: objects=[Billboard,Model3D,Scene,Texture,Viewport3D] verified=0.4.1-dev status=ok
# Billboards - sprites from a sheet standing in a 3D scene
import math

import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

vp = mcrfpy.Viewport3D(pos=(32, 32), size=(640, 480), render_resolution=(320, 240),
                       bg_color=(40, 50, 70))
scene.children.append(vp)
vp.camera_pos = (-2.0, 3.0, -3.0)
vp.camera_target = (3.0, 0.5, 4.0)
vp.add_mesh("ground", mcrfpy.Model3D.plane(12.0, 12.0, color=(80, 100, 70)), pos=(3.0, 0.0, 4.0))

# region: billboards
# A sheet of 16 x 16 pixel sprites; sprite_index counts cells left to right, top to bottom.
sheet = mcrfpy.Texture("assets/kenney_tinydungeon.png", 16, 16)

# The quad is `scale` units square, centred on pos: lift it by half its size to stand
# on the ground. Texels with alpha below 0.5 are not drawn.
knight = mcrfpy.Billboard(texture=sheet, sprite_index=97, pos=(2.0, 0.5, 3.0), scale=1.0)
vp.add_billboard(knight)

# 'camera_y' (the default) turns about the vertical axis only, so it stays upright;
# 'camera' faces the camera fully, tilting as the camera looks down.
torch = mcrfpy.Billboard(texture=sheet, sprite_index=88, pos=(4.0, 0.5, 5.0), facing="camera")
vp.add_billboard(torch)

# 'fixed' does not turn at all: theta (yaw) and phi (tilt) in radians. Its front faces
# +Z at theta 0, and it is one-sided: from behind it is not drawn.
sign = mcrfpy.Billboard(texture=sheet, sprite_index=82, pos=(5.0, 0.5, 2.5),
                        facing="fixed")
sign.theta = math.radians(225)           # face back toward -X, -Z (the camera)
vp.add_billboard(sign)

# opacity fades the sprite over what is behind it.
ghost = mcrfpy.Billboard(texture=sheet, sprite_index=121, pos=(3.5, 0.5, 3.0))
ghost.opacity = 0.5
vp.add_billboard(ghost)

# A different cell later: an animation frame, a changed item.
knight.sprite_index = 98
# endregion
