# mcrf: objects=[Entity3D,Model3D,Scene,Timer,Viewport3D] verified=0.7.0-preview.3 status=ok
# Skinned models in code - a tentacle built with Model3D.from_mesh, posed every frame
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

vp = mcrfpy.Viewport3D(pos=(32, 32), size=(640, 480), render_resolution=(320, 240),
                       bg_color=(20, 30, 50))
scene.children.append(vp)
vp.camera_pos = (0.0, 2.0, -5.0)
vp.camera_target = (0.0, 1.5, 0.0)
vp.add_mesh("ground", mcrfpy.Model3D.plane(8.0, 8.0, color=(60, 80, 70)), pos=(0.0, 0.0, 0.0))

# region: build
# A tentacle: a square tube 3 units tall in 6 segments, on a chain of 6 bones up +Y.
SEGMENTS = 6
LENGTH = 0.5            # one segment, and each bone's offset from its parent

# One (name, parent, translation, rotation, scale) per bone: the rest pose, relative to the
# parent; rotation and scale may be left off (and translation). Parent -1 is a root; any other
# parent is an earlier bone.
bones = [("seg0", -1)] + [("seg%d" % i, i - 1, (0.0, LENGTH, 0.0)) for i in range(1, SEGMENTS)]

# The vertices are given in the rest pose: a ring of 4 corners where each bone starts, and one
# at the tip, narrowing as it goes up. A ring between two segments is shared half and half by
# the bones on either side of it, so the tube bends smoothly at the joints.
vertices, joints, weights = [], [], []
for ring in range(SEGMENTS + 1):
    y = ring * LENGTH
    half = 0.25 * (1.0 - 0.75 * ring / SEGMENTS)
    for x, z in ((-half, -half), (half, -half), (half, half), (-half, half)):
        vertices.append((x, y, z))
        if ring == 0:
            joints.append((0,)); weights.append((1.0,))
        elif ring == SEGMENTS:
            joints.append((SEGMENTS - 1,)); weights.append((1.0,))
        else:
            joints.append((ring - 1, ring)); weights.append((0.5, 0.5))

# Four sides per segment (counter-clockwise seen from outside), banded, and a cap on the tip.
faces, colors = [], []
for seg in range(SEGMENTS):
    lo, hi = 4 * seg, 4 * (seg + 1)
    for c in range(4):
        n = (c + 1) % 4
        faces.append((lo + c, hi + c, hi + n, lo + n))
        colors.append((190, 80, 170) if seg % 2 == 0 else (230, 140, 200))
tip = 4 * SEGMENTS
faces.append((tip, tip + 3, tip + 2, tip + 1))
colors.append((250, 200, 230))

tentacle_model = mcrfpy.Model3D.from_mesh(vertices, faces, face_colors=colors, name="tentacle",
                                          bones=bones, joints=joints, weights=weights)
print(tentacle_model.bone_names)        # ('seg0', 'seg1', 'seg2', 'seg3', 'seg4', 'seg5')
print(tentacle_model.bone_parents)      # (-1, 0, 1, 2, 3, 4)
print(tentacle_model.bone_index("seg3"))    # 3

tentacle = mcrfpy.Entity3D(model=tentacle_model)
vp.entities.append(tentacle)
tentacle.world_x, tentacle.world_y, tentacle.world_z = 0.0, 0.0, 0.0
# endregion

# region: rest
# A pose REPLACES the rest value of each component it sets; it is not added to it. Bone 3
# rests 0.5 above bone 2, so translation=(0, 0.1, 0) would put it 0.1 above bone 2 and
# squash that segment. To move a bone from where it rests, start from bone_rest:
(t, rotation, scale) = tentacle_model.bone_rest[3]
tentacle.set_bone_pose(3, translation=(t[0], t[1] + 0.15, t[2]))   # bone 3 and up rise 0.15
# endregion

# region: pose
import array
import math

# One call poses every bone: set_bone_poses(indices, rotations=...) takes bone indices and one
# quaternion (x, y, z, w) per index. Here both are buffers, filled in place every frame, so a
# frame allocates nothing; lists of tuples work too.
indices = array.array("I", range(SEGMENTS))
rotations = array.array("f", [0.0] * (4 * SEGMENTS))


def sway(t):
    """A wave running up the tentacle: each bone turns about Z, relative to its parent."""
    for i in range(SEGMENTS):
        angle = 0.3 * math.sin(2.0 * t - 0.9 * i)          # radians
        rotations[4 * i + 2] = math.sin(angle / 2)          # a turn of `angle` about Z is
        rotations[4 * i + 3] = math.cos(angle / 2)          # (0, 0, sin(a/2), cos(a/2))
    tentacle.set_bone_poses(indices, rotations=rotations)


sway(0.0)
swaying = mcrfpy.Timer("sway", lambda timer, runtime: sway(runtime / 1000.0), 16)
# endregion
