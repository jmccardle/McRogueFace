# mcrf: objects=[Entity3D,Model3D,Scene,Viewport3D] verified=0.7.0-preview.1 status=ok
# glTF models - a static model on a mesh layer, an animated one on an entity
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

vp = mcrfpy.Viewport3D(pos=(32, 32), size=(640, 480), render_resolution=(320, 240),
                       bg_color=(50, 60, 80))
scene.children.append(vp)
vp.camera_pos = (0.3, 2.2, -0.3)
vp.camera_target = (3.0, 0.6, 3.0)
vp.set_grid_size(8, 8)
vp.add_mesh("ground", mcrfpy.Model3D.plane(8.0, 8.0, color=(90, 110, 90)), pos=(4.0, 0.0, 4.0))

# region: load
# Model3D(path) loads a glTF 2.0 file (.glb or .gltf); a missing or bad file raises
# RuntimeError. bounds is the model's box in its own units: check it to pick a scale.
crystal = mcrfpy.Model3D("assets/models/crystal.glb")
(lo, hi) = crystal.bounds
height = hi[1] - lo[1]                          # 1.25 units, standing on y = 0
vp.add_mesh("props", crystal, pos=(1.6, 0.0, 3.6), scale=1.0 / height, rotation=20.0)
vp.add_mesh("props", crystal, pos=(2.6, 0.0, 3.4), scale=0.5 / height, rotation=75.0)
# endregion

# region: animated
# A skinned model plays its clips on an Entity3D.
sprout_model = mcrfpy.Model3D("assets/models/sprout.glb")
print(sprout_model.bone_count, sprout_model.animation_clips)    # 3 ['idle', 'walk']
sprout = mcrfpy.Entity3D(pos=(3, 2))
vp.entities.append(sprout)
sprout.model = sprout_model
sprout.anim_clip = "walk"           # a clip name from animation_clips
sprout.anim_loop = True
# The model's origin is at its foot. An entity stands 0.5 above its cell, where the centre
# of the 1-unit placeholder cube goes: put the foot on the ground.
sprout.world_y = 0.0

# anim_time is the position in the clip, in seconds; the clock advances it unless
# anim_paused is set. A paused entity holds the pose of its anim_time.
still = mcrfpy.Entity3D(pos=(4, 1))
vp.entities.append(still)
still.model = sprout_model
still.anim_clip = "walk"
still.anim_paused = True
still.anim_time = 0.2               # the far end of the nod
still.rotation = 90.0
still.world_y = 0.0
# endregion
