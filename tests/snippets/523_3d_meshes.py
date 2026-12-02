# mcrf: objects=[Model3D,Scene,Viewport3D] verified=0.4.1-dev status=ok
# Mesh layers - placing Model3D primitives with colour, per-axis scale and rotation
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

vp = mcrfpy.Viewport3D(pos=(32, 32), size=(640, 480), render_resolution=(320, 240),
                       bg_color=(40, 40, 50))
scene.children.append(vp)
vp.camera_pos = (-6.0, 7.0, -8.0)
vp.camera_target = (2.0, 0.0, 3.0)

# region: primitives
# Primitives are built centred on their own origin. color is baked into the model.
floor = mcrfpy.Model3D.plane(16.0, 16.0, segments=4, color=(90, 110, 90))
box = mcrfpy.Model3D.cube(1.0)                   # white: tinted per placement below
# endregion

# region: place
# add_mesh(layer, model, pos, rotation, scale, color, pitch, roll) places one instance;
# the layer is created on first use. One model can be placed any number of times.
vp.add_mesh("ground", floor, pos=(2.0, 0.0, 3.0))
vp.add_mesh("props", box, pos=(0.0, 0.5, 0.0), color=(230, 80, 60))
# a long beam: per-axis scale (sx, sy, sz), turned 30 degrees (yaw) toward +X
vp.add_mesh("props", box, pos=(3.0, 0.25, 0.0), scale=(0.5, 0.5, 3.0), rotation=30.0,
            color=(80, 160, 230))
# a ramp: nose (+Z end) up 20 degrees
vp.add_mesh("props", box, pos=(0.0, 0.6, 4.0), scale=(1.5, 0.2, 3.0), pitch=20.0,
            color=(220, 200, 90))
# a banked plank: right side down 30 degrees
vp.add_mesh("props", box, pos=(4.0, 1.0, 5.0), scale=(2.0, 0.2, 1.0), roll=30.0,
            color=(170, 100, 200))
# endregion

# region: layers
# Layers draw in z_index order (lower first) and can be cleared or removed whole.
vp.add_layer("effects", z_index=10)
vp.add_mesh("effects", box, pos=(0.0, 2.0, 0.0), scale=0.4, color=(255, 255, 0))
vp.clear_meshes("effects")       # empty it, keep the layer
vp.remove_layer("effects")       # remove it
# endregion
