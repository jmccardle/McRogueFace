# mcrf: objects=[Entity3D,Model3D,Scene,Viewport3D] verified=0.4.1-dev status=ok
# glTF models - a static model on a mesh layer, an animated one on an entity
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

vp = mcrfpy.Viewport3D(pos=(32, 32), size=(640, 480), render_resolution=(320, 240),
                       bg_color=(50, 60, 80))
scene.children.append(vp)
vp.camera_pos = (-1.5, 2.5, -2.0)
vp.camera_target = (2.5, 0.5, 2.5)
vp.set_grid_size(8, 8)
vp.add_mesh("ground", mcrfpy.Model3D.plane(8.0, 8.0, color=(90, 110, 90)), pos=(4.0, 0.0, 4.0))

# region: load
# Model3D(path) loads a glTF 2.0 file (.glb or .gltf); a missing or bad file raises
# RuntimeError. bounds is the model's box in its own units: check it to pick a scale.
duck = mcrfpy.Model3D("assets/models/Duck.glb")
(lo, hi) = duck.bounds
size = max(h - l for l, h in zip(lo, hi))       # about 165 units across
vp.add_mesh("props", duck, pos=(1.5, 0.0, 3.0), scale=1.0 / size, rotation=135.0)
# endregion

# region: animated
# A skinned model plays its clips on an Entity3D.
walker = mcrfpy.Model3D("assets/models/CesiumMan.glb")
man = mcrfpy.Entity3D(pos=(3, 2))
vp.entities.append(man)
man.model = walker
man.anim_clip = walker.animation_clips[0]   # this file has one clip, "animation_0"
man.anim_loop = True
# The file stands the figure up with a rotation on its scene node, which the loader does
# not apply (it reads the meshes and skin only): its +Z is up. Tilt it nose-up by 90
# degrees, and put its feet (its origin) on the ground: an entity stands 0.5 above its
# cell, where the centre of a 1-unit model (Model3D.cube) goes.
man.pitch = 90.0
man.world_y = 0.0
# endregion
