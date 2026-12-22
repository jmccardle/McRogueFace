# mcrf: objects=[Model3D,Scene,Viewport3D] verified=0.7.0-preview.1 status=ok
# Fog and the far clip plane - a row of pillars fading into the distance
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

vp = mcrfpy.Viewport3D(pos=(32, 32), size=(640, 480), render_resolution=(320, 240))
scene.children.append(vp)
vp.camera_pos = (0.0, 3.0, -4.0)
vp.camera_target = (0.0, 1.0, 20.0)

# A long road with pillars on both sides, receding along +Z.
road = mcrfpy.Model3D.plane(8.0, 200.0, color=(70, 80, 60))
vp.add_mesh("world", road, pos=(0.0, 0.0, 100.0))
pillar = mcrfpy.Model3D.cube(1.0, color=(200, 180, 140))
for i in range(25):
    for x in (-3.0, 3.0):
        vp.add_mesh("world", pillar, pos=(x, 3.0, i * 6.0), scale=(1.0, 6.0, 1.0))

# region: fog
# Nothing beyond far_clip is drawn. Fog blends each vertex toward fog_color by its
# distance from the camera: none before fog_near, all of it at fog_far. With
# fog_far at (or inside) far_clip and fog_color equal to bg_color, things fade
# out before they are cut off.
vp.near_clip = 0.1
vp.far_clip = 60.0
vp.fog_near = 15.0
vp.fog_far = 60.0
vp.bg_color = (90, 100, 120)
vp.fog_color = (90, 100, 120)
# endregion
