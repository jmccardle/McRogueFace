# mcrf: objects=[AnimationChain,AnimationGroup,Easing,Entity3D,Model3D,Scene,Viewport3D] verified=0.7.0-preview.3 status=ok
# Bone animation - a looping breath as one AnimationChain, and a pose over a playing clip
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

vp = mcrfpy.Viewport3D(pos=(32, 32), size=(640, 480), render_resolution=(320, 240),
                       bg_color=(50, 60, 80))
scene.children.append(vp)
vp.camera_pos = (0.0, 1.4, -3.2)
vp.camera_target = (0.0, 0.6, 0.0)
vp.add_mesh("ground", mcrfpy.Model3D.plane(6.0, 6.0, color=(90, 110, 90)), pos=(0.0, 0.0, 0.0))

# region: setup
import math

# Three sprouts, turned side-on so that a turn about the bones' X axis shows.
sprout_model = mcrfpy.Model3D("assets/models/sprout.glb")
ease = mcrfpy.Easing.EASE_IN_OUT


def sprout_at(x):
    e = mcrfpy.Entity3D(model=sprout_model)
    vp.entities.append(e)
    e.world_x, e.world_y, e.world_z = x, 0.0, 0.0
    e.rotation = 90.0
    return e


# A rotation is a quaternion (x, y, z, w), w last as in glTF. A turn of `degrees` about an axis:
def turn(axis, degrees):
    h = math.radians(degrees) / 2
    x, y, z = {"x": (1, 0, 0), "y": (0, 1, 0), "z": (0, 0, 1)}[axis]
    return (x * math.sin(h), y * math.sin(h), z * math.sin(h), math.cos(h))


print(sprout_model.bone_names, sprout_model.bone_parents)  # ('root', 'mid', 'tip') (-1, 0, 1)
print(sprout_model.bone_rest[1])    # mid: ((0.0, 0.5, 0.0), (0.0, 0.0, 0.0, 1.0), (1.0, 1.0, 1.0))
# endregion

# region: breathe
# A looping breath, started once and run by the engine: it starts full (the upper stalk
# swollen, the bud lifted), breathes out, breathes in, and again. Each step is what
# animate() takes, and starts from wherever the bone is.
breather = sprout_at(1.2)
breather.set_bone_pose("mid", scale=(1.4, 1.15, 1.4))
breather.set_bone_pose("tip", rotation=turn("x", -25))
mcrfpy.AnimationChain(
    mcrfpy.AnimationGroup(
        (breather, "bone[mid].scale", (1.0, 1.0, 1.0), 1.2, ease),
        (breather, "bone[tip].rotation", turn("x", 0), 1.2, ease)),
    mcrfpy.AnimationGroup(
        (breather, "bone[mid].scale", (1.4, 1.15, 1.4), 1.2, ease),
        (breather, "bone[tip].rotation", turn("x", -25), 1.2, ease)),
    loop=True,
).start()
# endregion

# region: override
# A pose goes over a playing clip, one component of one bone at a time: this sprout walks,
# but its tip's rotation is ours. The tip's translation and scale, and the other bones,
# still come from the clip.
walker = sprout_at(-1.2)
walker.anim_clip = "walk"
walker.anim_loop = True
walker.set_bone_pose("tip", rotation=turn("x", -70))
print(walker.get_bone_pose("tip"))      # ((-0.574, 0.0, 0.0, 0.819), None, None), rounded
# endregion

# region: index
# bone[NAME] takes a bone's name or its index (its place in bone_names). A NAME of digits
# only is always an index: bone[2] is "tip" here.
nodder = sprout_at(0.0)
nodder.set_bone_pose(2, rotation=turn("x", -40))         # bent one way...
nodder.animate("bone[2].rotation", turn("x", 40), 1.5, ease)    # ...nods to the other
print(sprout_model.bone_index("tip"))   # 2: the index of a name (also for a bone named "12")
# endregion
