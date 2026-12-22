# mcrf: objects=[Key,Model3D,Scene,Timer,Viewport3D,VoxelGrid] verified=0.7.0-preview.1 status=ok
# A voxel vehicle - moving and turning a VoxelGrid with offset, rotation, pitch and roll
import math

import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

vp = mcrfpy.Viewport3D(pos=(32, 32), size=(640, 480), render_resolution=(320, 240),
                       bg_color=(110, 150, 200))
scene.children.append(vp)
vp.fog_color = (110, 150, 200)
vp.add_mesh("ground", mcrfpy.Model3D.plane(200.0, 200.0, segments=20, color=(80, 120, 70)),
            pos=(0.0, 0.0, 0.0))
post = mcrfpy.Model3D.cube(1.0, color=(200, 190, 160))
for i in range(-5, 6):
    vp.add_mesh("ground", post, pos=(i * 8.0, 1.0, 12.0), scale=(1.0, 2.0, 1.0))

# region: model
# A small car: 4 wide (X), 2 high (Y), 6 long (Z), its nose toward +Z.
car = mcrfpy.VoxelGrid((4, 2, 6), cell_size=0.5)
body = car.add_material("body", color=(210, 60, 50))
cab = car.add_material("cab", color=(60, 70, 90))
car.fill_box((0, 0, 0), (3, 0, 5), body)
car.fill_box((0, 1, 1), (3, 1, 3), cab)
vp.add_voxel_layer(car)
# endregion

# region: place
# A VoxelGrid turns about its offset, which is the corner of voxel (0, 0, 0). To turn a
# vehicle about its own middle, put the offset where the middle would carry it.
HALF_W = car.width * car.cell_size / 2      # 1.0
HALF_L = car.depth * car.cell_size / 2      # 1.5


def place(x, z, yaw, pitch=0.0, roll=0.0):
    """Put the car's middle at world (x, 0, z), facing `yaw` degrees."""
    a = math.radians(yaw)
    # The corner sits at -HALF_W, -HALF_L from the middle; turn that by yaw
    # (rotation=0 faces +Z, positive turns toward +X).
    cx = -HALF_W * math.cos(a) - HALF_L * math.sin(a)
    cz = HALF_W * math.sin(a) - HALF_L * math.cos(a)
    car.offset = (x + cx, 0.0, z + cz)
    car.rotation = yaw
    car.pitch = pitch            # nose up
    car.roll = roll              # right side down


state = {"x": 0.0, "z": 0.0, "yaw": 0.0, "speed": 0.0}
place(0.0, 0.0, 0.0)
# endregion

# region: drive
# Every tick: W/S accelerate, A/D steer, read from mcrfpy.keyboard (held keys).
# Looking along +Z, +X is to the left, so steering right is a negative yaw.
def drive(timer, runtime):
    kb = mcrfpy.keyboard
    if kb[mcrfpy.Key.W]:
        state["speed"] = min(state["speed"] + 0.02, 0.4)
    elif kb[mcrfpy.Key.S]:
        state["speed"] = max(state["speed"] - 0.02, -0.2)
    else:
        state["speed"] *= 0.95
    steer = (1.0 if kb[mcrfpy.Key.A] else 0.0) - (1.0 if kb[mcrfpy.Key.D] else 0.0)
    state["yaw"] += steer * 3.0 * min(1.0, abs(state["speed"]) * 5)
    a = math.radians(state["yaw"])
    state["x"] += math.sin(a) * state["speed"]          # forward is (sin yaw, 0, cos yaw)
    state["z"] += math.cos(a) * state["speed"]
    # lean: nose up while accelerating, right side down while steering right
    place(state["x"], state["z"], state["yaw"],
          pitch=8.0 * (1 if kb[mcrfpy.Key.W] else 0), roll=-10.0 * steer)
    # a chase camera behind and above the car
    vp.camera_pos = (state["x"] - math.sin(a) * 8.0, 4.0, state["z"] - math.cos(a) * 8.0)
    vp.camera_target = (state["x"], 0.5, state["z"])


driver = mcrfpy.Timer("drive", drive, 16)
drive(driver, 0)
# endregion
