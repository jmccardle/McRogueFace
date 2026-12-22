# mcrf: objects=[Model3D,Scene,Viewport3D] verified=0.7.0-preview.1 status=ok
# Lighting - one directional light plus ambient
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

box = mcrfpy.Model3D.cube(1.6, color=(230, 230, 230))
views = []
for i in range(3):
    vp = mcrfpy.Viewport3D(pos=(16 + i * 330, 32), size=(320, 240), render_resolution=(160, 120),
                           bg_color=(25, 25, 35))
    vp.camera_pos = (-2.5, 2.0, -3.0)
    vp.camera_target = (0.0, 0.0, 0.0)
    vp.add_mesh("props", box, pos=(0.0, 0.0, 0.0), rotation=20.0)
    scene.children.append(vp)
    views.append(vp)
default_light, sunset, flat = views

# region: lighting
# Each vertex colour is multiplied by
#     ambient_color + light_color * max(dot(normal, -light_dir), 0)
# Defaults: light_dir (0.5, -0.7, 0.5) normalised (down, toward +X and +Z), white light,
# 0.3 grey ambient. So tops are lit, and faces toward +X or +Z get only the ambient.

# A low, warm light from the camera's side and a cool ambient:
sunset.light_dir = (1.0, -0.3, 1.0)            # normalised for you
sunset.light_color = (255, 170, 110)
sunset.ambient_color = (40, 50, 90)

# No shading at all: white ambient, black light. Colours draw as they are.
flat.light_color = (0, 0, 0)
flat.ambient_color = (255, 255, 255)

# The colours animate (light_dir does not):
sunset.animate("ambient_color", (90, 90, 120), 3.0)
# endregion
