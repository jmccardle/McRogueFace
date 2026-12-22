# mcrf: objects=[HeightMap,Model3D,Scene,Viewport3D] verified=0.7.0-preview.1 status=ok
# Terrain from a HeightMap - mesh, vertex colours, a walkable grid, and height queries
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

vp = mcrfpy.Viewport3D(pos=(32, 32), size=(640, 480), render_resolution=(320, 240),
                       bg_color=(120, 160, 200))
scene.children.append(vp)
vp.camera_pos = (-6.0, 14.0, -6.0)
vp.camera_target = (16.0, 0.0, 16.0)
vp.fog_color = (120, 160, 200)

# region: terrain
# Heights in 0..1. A 33 x 33 map gives 32 x 32 terrain quads.
hm = mcrfpy.HeightMap((33, 33))
hm.mid_point_displacement(0.5, seed=7)
hm.normalize(0.0, 1.0)

# Sample (x, z) of the map becomes the vertex (x * cell_size, h * y_scale, z * cell_size).
Y_SCALE = 6.0
CELL = 1.0
vp.build_terrain("ground", hm, y_scale=Y_SCALE, cell_size=CELL)

# Vertex colours come from three maps in 0..1 (red, green, blue), one value per sample.
r = mcrfpy.HeightMap((33, 33), fill=0.25)
g = mcrfpy.HeightMap((33, 33), fill=0.35)
g.add(hm).scale(0.6)             # higher ground is greener...
b = mcrfpy.HeightMap((33, 33), fill=0.15)
r.add(hm).scale(0.6)             # ...and lighter
vp.apply_terrain_colors("ground", r, g, b)
# endregion

# region: walkable
# The navigation grid: one cell per heightmap sample, height = value * y_scale.
vp.cell_size = CELL
vp.apply_heightmap(hm, y_scale=Y_SCALE)
# A cell whose height differs from a neighbour's by more than max_slope is not walkable.
vp.set_slope_cost(max_slope=0.8)
# endregion

# region: query
def ground_height(x, z):
    """World height of the terrain at world (x, z), between samples too."""
    return hm.get_interpolated((x / CELL, z / CELL)) * Y_SCALE


# Stand a marker on the ground at a point between samples.
x, z = 12.4, 20.7
marker = mcrfpy.Model3D.cube(0.6, color=(255, 230, 80))
vp.add_mesh("props", marker, pos=(x, ground_height(x, z) + 0.3, z))
# endregion
