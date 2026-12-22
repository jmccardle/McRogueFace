# mcrf: objects=[Entity3D,Model3D,Scene,Viewport3D] verified=0.7.0-preview.1 status=ok
# Entity3D children - a vehicle built from parts that move with it
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

vp = mcrfpy.Viewport3D(pos=(32, 32), size=(640, 480), render_resolution=(320, 240),
                       bg_color=(30, 30, 40))
scene.children.append(vp)
vp.camera_pos = (2.0, 6.0, 1.5)
vp.camera_target = (6.5, 0.0, 6.0)
vp.add_mesh("ground", mcrfpy.Model3D.plane(12.0, 12.0, segments=12, color=(70, 90, 70)),
            pos=(6.0, 0.0, 6.0))
vp.set_grid_size(12, 12)

# region: build
# A vehicle is a tree of entities. The root, "car", has no model: it is a group node that
# draws nothing itself and stands on the navigation grid. Its parts are its children.
box = mcrfpy.Model3D.cube(1.0)               # white; each part tints it with color


def part(name, color, scale):
    e = mcrfpy.Entity3D(color=color, scale=scale)
    e.model = box
    e.name = name
    return e


car = mcrfpy.Entity3D(pos=(3, 6))
car.name = "car"
vp.entities.append(car)

body = part("body", (200, 60, 50), (1.2, 0.5, 2.4))
car.children.append(body)
body.world_y = 0.15                          # a child's world_x/y/z are relative to car

wheels = []
for x, z in ((-0.7, -0.8), (0.7, -0.8), (-0.7, 0.8), (0.7, 0.8)):
    wheel = part("wheel", (40, 40, 40), (0.3, 0.6, 0.6))
    car.children.append(wheel)
    wheel.world_x, wheel.world_y, wheel.world_z = x, -0.2, z
    wheels.append(wheel)

# A crane: "arm" is another group node, pitched; its beam and its hook are its children, so
# the hook sits at the end of the beam whatever the pitch. A scale reaches a node's children
# too, which is why the beam's long scale is on the beam and not on arm.
arm = mcrfpy.Entity3D(pitch=40.0)
car.children.append(arm)
arm.world_y, arm.world_z = 0.55, -0.9
beam = part("beam", (230, 200, 60), (0.12, 0.12, 1.6))
arm.children.append(beam)
beam.world_z = 0.8
hook = part("hook", (230, 230, 230), (0.2, 0.2, 0.2))
arm.children.append(hook)
hook.world_z = 1.6

print("car draws nothing itself:", car.model is None)
print("car children:", [c.name for c in car.children])
print("hook's parent chain:", hook.parent.name, "->", arm.parent.name)
print("car is a root of the viewport:", car.parent is None and car.viewport is vp)
# endregion

# region: owner
# An entity has one owner: a viewport, or one parent. Appending it somewhere else moves it.
spare = part("spare", (40, 40, 40), (0.3, 0.6, 0.6))
car.children.append(spare)
arm.children.append(spare)                   # the crane picks it up: out of car.children
print("spare moved to the crane:", spare.parent.name, "| still on car:", spare in car.children)
vp.entities.append(spare)                    # ...a root belongs to the viewport
print("spare is a root now:", spare.parent is None and spare in vp.entities)
car.children.append(spare)                   # ...and back on the car
print("spare is back on the car:", spare.parent is car and spare not in vp.entities)
spare.world_y, spare.world_z = 0.2, -1.5

# A cycle would make an entity its own ancestor; it raises, and nothing changes.
for target in (hook.children, car.children):
    try:
        target.append(car)
    except ValueError as e:
        print("a cycle raises ValueError:", e)
print("nothing changed:", car.parent is None and hook.parent is arm)
# endregion

# region: frames
# world_x/y/z, rotation, pitch, roll and scale of a child are relative to its parent.
# to_world(point) says where a point of the entity's own space is in the world.
print("rear wheel in the world:", tuple(round(v, 3) for v in wheels[3].to_world()))
car.rotation = 90.0                          # turn the whole car: +Z (ahead) is now +X
print("after turning the car:", tuple(round(v, 3) for v in wheels[3].to_world()))
print("the wheel's own values did not change:", round(wheels[3].world_x, 3))
car.scale = 2.0                              # a parent's scale reaches its children
print("after doubling the car:", tuple(round(v, 3) for v in wheels[3].to_world()))
car.scale = 1.0
# endregion

# region: grid
# A child has no cell: the navigation grid and pos/grid_pos belong to roots.
for action in ("pos", "teleport", "follow_path"):
    try:
        if action == "pos":
            wheels[0].pos
        elif action == "teleport":
            wheels[0].teleport(1, 1)
        else:
            wheels[0].follow_path([(1, 1)])
    except RuntimeError as e:
        print(f"a child has no {action}:", e)
print("the root has a cell:", car.pos)
# endregion

# region: reparent
# A root moved into children keeps where it stood, as its offset from the new parent: the
# middle of its cell. Set the offset after appending. Moved back to vp.entities, the entity
# snaps to the cell it had before, whatever its offset was.
crate = part("crate", (150, 110, 70), (0.6, 0.6, 0.6))
vp.entities.append(crate)
crate.teleport(8, 2)
print("crate placed:", crate.world_pos)
car.children.append(crate)
print("crate on the car, same place:", crate.world_pos)
crate.world_x, crate.world_y, crate.world_z = 0.0, 0.7, 0.0
vp.entities.append(crate)
print("crate back on the grid:", crate.pos, crate.world_pos)
# endregion

# region: flags
# unlit is not inherited: a child is lit unless it says otherwise.
body.unlit = True                            # the body shows its colours flat
print("unlit is per entity:", body.unlit, wheels[0].unlit, beam.unlit)

# Entity3D(viewport=vp) attaches the new entity to vp.entities, as append does.
post = mcrfpy.Entity3D(pos=(9, 9), scale=(0.3, 1.5, 0.3), color=(200, 200, 200), viewport=vp)
post.model = box
print("post attached on construction:", post.viewport is vp and post in vp.entities)
# endregion

# region: speed
# move_speed is the seconds one cell step takes (the same on a 2D Entity). 0 is instant: the
# walk is done on the next update. Negative and non-finite values raise ValueError.
for bad in (-0.1, float("nan")):
    try:
        car.move_speed = bad
    except ValueError as e:
        print(f"move_speed = {bad} raises ValueError:", e)
car.move_speed = 0.0
car.follow_path([(4, 6), (5, 6), (6, 6)])
print("walk queued:", car.is_moving)
mcrfpy.step(0.016)
print("one update later:", car.pos, "| still moving:", car.is_moving)
# endregion
