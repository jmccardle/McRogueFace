# mcrf: objects=[HeightMap,Scene,Viewport3D] verified=0.7.0-preview.1 status=ok
# The PS1 look - render resolution, vertex snapping and dithering
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

hm = mcrfpy.HeightMap((17, 17))
hm.mid_point_displacement(0.6, seed=3)
hm.normalize(0.0, 1.0)


def make_view(x):
    vp = mcrfpy.Viewport3D(pos=(x, 32), size=(480, 360), bg_color=(90, 110, 150))
    vp.camera_pos = (-3.0, 7.0, -3.0)
    vp.camera_target = (8.0, 1.0, 8.0)
    vp.fog_color = (90, 110, 150)
    vp.build_terrain("ground", hm, y_scale=3.0, cell_size=1.0)
    g = mcrfpy.HeightMap((17, 17), fill=0.3)
    g.add(hm).scale(0.7)
    vp.apply_terrain_colors("ground", mcrfpy.HeightMap((17, 17), fill=0.3), g,
                            mcrfpy.HeightMap((17, 17), fill=0.2))
    scene.children.append(vp)
    return vp


retro = make_view(16)
clean = make_view(520)

# region: ps1
# The 3D image is rendered at render_resolution and scaled up, unfiltered, to the
# viewport's size: 160 x 120 shown at 480 x 360 gives 3 x 3 screen pixels per texel.
retro.render_resolution = (160, 120)
retro.enable_vertex_snap = True    # vertices snap to the render_resolution pixel grid
retro.enable_dither = True         # 4 x 4 ordered dither before the 5-bit colour step

# A cleaner look: full resolution, no snapping, no dither.
clean.render_resolution = (480, 360)
clean.enable_vertex_snap = False
clean.enable_dither = False
# endregion
