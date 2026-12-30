# mcrf: objects=[Scene,Viewport3D,VoxelGrid] verified=0.7.0-preview.3 status=ok
# VoxelGrid - materials, bulk fills, a voxel layer, and walkability from voxels
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

vp = mcrfpy.Viewport3D(pos=(32, 32), size=(640, 480), render_resolution=(320, 240),
                       bg_color=(20, 20, 30))
scene.children.append(vp)
vp.camera_pos = (-4.0, 14.0, -6.0)
vp.camera_target = (8.0, 0.0, 8.0)

# region: build
# A 16 x 6 x 16 grid of 1-unit voxels. Each voxel holds a material id; 0 is air.
room = mcrfpy.VoxelGrid((16, 6, 16), cell_size=1.0)
stone = room.add_material("stone", color=(120, 115, 110))
moss = room.add_material("moss", color=(70, 120, 60))
glass = room.add_material("glass", color=(150, 200, 255, 120), transparent=True)

room.fill_box((0, 0, 0), (15, 0, 15), stone)                 # floor
room.fill_box_hollow((0, 0, 0), (15, 5, 15), stone)          # four walls (and a roof)
room.fill_box((1, 5, 1), (14, 5, 14), 0)                     # take the roof off again
room.fill_box((6, 1, 0), (9, 3, 0), glass)                   # a window in the south wall
room.fill_sphere((11, 1, 11), 3, moss)                       # a mossy mound
room.set(4, 1, 4, stone)                                     # one block
room.fill_box((7, 1, 7), (8, 3, 8), stone)                   # a pillar
room.greedy_meshing = True     # merge coplanar faces: far fewer vertices

vp.add_voxel_layer(room)
# endregion

# region: nav
# Walkability from the voxels: a column's floor is its highest solid voxel with `headroom`
# voxels of air above it. This room has no roof; for one that has, pass reference= (a world
# height at or above the floor, below the roof) or the roof is projected as the floor.
vp.set_grid_size(16, 16)
vp.project_voxel_to_nav(room, headroom=2)
# endregion
