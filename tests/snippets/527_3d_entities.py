# mcrf: objects=[Easing,Entity3D,InputState,Model3D,MouseButton,Scene,Viewport3D] verified=0.7.0-preview.1 status=ok
# Entity3D - grid-stepped movement, paths, free positioning, colour and facing
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

vp = mcrfpy.Viewport3D(pos=(32, 32), size=(640, 480), render_resolution=(320, 240),
                       bg_color=(30, 30, 40))
scene.children.append(vp)
vp.camera_pos = (-3.0, 10.0, -4.0)
vp.camera_target = (6.0, 0.0, 6.0)
vp.add_mesh("ground", mcrfpy.Model3D.plane(12.0, 12.0, segments=12, color=(70, 90, 70)),
            pos=(6.0, 0.0, 6.0))

# region: grid
# Entities live on the viewport's navigation grid: cell (x, z) is the square from
# (x, z) * cell_size to (x + 1, z + 1) * cell_size.
vp.set_grid_size(12, 12)
vp.cell_size = 1.0
vp.place_blocking((5, 2), (1, 8))          # a wall: cells x=5, z=2..9
for z in range(2, 10):
    vp.add_mesh("walls", mcrfpy.Model3D.cube(1.0, color=(140, 130, 120)), pos=(5.5, 0.5, z + 0.5))

# An entity draws its model, tinted by color; with no model it draws nothing. It stands in
# the middle of its cell, 0.5 above the cell's height, which suits a 1-unit cube.
cube = mcrfpy.Model3D.cube(1.0)
hero = mcrfpy.Entity3D(pos=(2, 5), color=(80, 200, 255))
hero.model = cube
vp.entities.append(hero)

hero.teleport(2, 6)                        # jump to a cell
path = hero.path_to(9, 6)                  # A* around blocked cells: [(x, z), ...]
hero.follow_path(path)                     # walk it, one cell after another
# endregion

# region: free
# Anything that is not grid-stepped (a projectile, a hovering drone) is placed in world
# units with world_x / world_y / world_z, which animate() also drives.
drone = mcrfpy.Entity3D(pos=(0, 0), color=(255, 200, 60), scale=0.5)
drone.model = cube
vp.entities.append(drone)
drone.world_x, drone.world_y, drone.world_z = 9.5, 2.5, 2.5
drone.animate("world_z", 9.5, 4.0, mcrfpy.Easing.EASE_IN_OUT, loop=True)
# endregion

# region: facing
# rotation is yaw in degrees: 0 faces +Z, positive turns toward +X. pitch: nose up.
# roll: right side down. color multiplies the model's colours (white = unchanged).
arrow = mcrfpy.Model3D.cube(1.0)
scout = mcrfpy.Entity3D(pos=(8, 9), color=(255, 120, 120), scale=(0.4, 0.4, 1.2))
vp.entities.append(scout)
scout.model = arrow
scout.rotation = 90.0                      # its long axis now points along +X
# endregion

# region: click
# Click the ground to walk there: screen_to_world() casts a ray from a point of the
# viewport (in its own display pixels) to the plane y = y_plane.
def on_click(pos, button, action):
    if button != mcrfpy.MouseButton.LEFT or action != mcrfpy.InputState.PRESSED:
        return
    # pos is in window pixels; the viewport is a direct child of the scene, so its own
    # (x, y) is its top-left corner on screen.
    hit = vp.screen_to_world(pos.x - vp.x, pos.y - vp.y)
    if hit is None:
        return
    cell = (int(hit[0] // vp.cell_size), int(hit[2] // vp.cell_size))
    if 0 <= cell[0] < vp.grid_size[0] and 0 <= cell[1] < vp.grid_size[1]:
        hero.follow_path(hero.path_to(*cell))   # replaces the old route


vp.on_click = on_click
# endregion
