"""#619: voxel layers were re-uploaded to the GPU on every frame, even when unchanged.

Viewport3D::renderVoxelLayers pushed every visible grid's whole vertex array into one shared
VBO (glBufferData) each frame. Each VoxelGrid now owns its vertex buffer and uploads only
when its mesh was rebuilt: glBufferSubData when the new mesh fits the buffer's storage,
glBufferData (a reallocation) only when it grew.

Observed through get_metrics(), cumulative since process start:
  voxel_uploads               uploads of voxel vertices (either call)
  voxel_upload_bytes          vertex bytes those uploads carried
  voxel_buffer_reallocations  uploads that had to (re)allocate buffer storage
  voxel_grids_drawn           voxel grid draw calls
and per grid through VoxelGrid.gpu_upload_count.

step() never draws; a screenshot draws exactly one frame.
"""
import gc
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

failures = []
SHOT = os.path.join(tempfile.gettempdir(), "issue619_%d.png" % os.getpid())
VERTEX_BYTES = 48  # MeshVertex: position 3f, texcoord 2f, normal 3f, color 4f


def check(label, got, want):
    if got == want:
        print(f"  PASS: {label}: {got}")
    else:
        print(f"  FAIL: {label}: got {got}, want {want}")
        failures.append(label)


def metrics():
    m = mcrfpy.get_metrics()
    return (m["voxel_uploads"], m["voxel_upload_bytes"],
            m["voxel_buffer_reallocations"], m["voxel_grids_drawn"])


def draw():
    """Draw one frame; return (png bytes, uploads, bytes, reallocations, draws) for that frame."""
    before = metrics()
    mcrfpy.step(0)  # the screenshot shows the last complete frame; draw this one (#529)
    automation.screenshot(SHOT)
    after = metrics()
    with open(SHOT, "rb") as f:
        png = f.read()
    return (png,) + tuple(a - b for a, b in zip(after, before))


def make_viewport(scene):
    vp = mcrfpy.Viewport3D(pos=(0, 0), size=(320, 240), render_resolution=(320, 240),
                           camera_pos=(14.0, 12.0, -10.0), camera_target=(6.0, 3.0, 4.0),
                           bg_color=mcrfpy.Color(10, 10, 30))
    scene.children.append(vp)
    return vp


def make_grid(color, offset=(0.0, 0.0, 0.0)):
    vg = mcrfpy.VoxelGrid((8, 8, 8), cell_size=1.0)
    a = vg.add_material("a", color)
    b = vg.add_material("b", mcrfpy.Color(250, 250, 40))
    vg.fill_box((1, 0, 1), (6, 3, 6), a)
    vg.offset = offset
    return vg, a, b


def new_scene(name):
    scene = mcrfpy.Scene(name)
    mcrfpy.current_scene = scene
    return scene


print("1. a static grid uploads once, then nothing")
scene = new_scene("issue619_static")
vp = make_viewport(scene)
vg, a, b = make_grid(mcrfpy.Color(200, 60, 50))
vp.add_voxel_layer(vg)
check("nothing uploaded before the first frame", vg.gpu_upload_count, 0)
first, up, by, re, dr = draw()
check("first frame: one upload", up, 1)
check("first frame: the whole mesh", by, vg.vertex_count * VERTEX_BYTES)
check("first frame: it allocated the buffer", re, 1)
check("first frame: drawn once", dr, 1)
check("mesh is not empty", vg.vertex_count > 0, True)
totals = [0, 0, 0, 0]
same = True
for _ in range(10):
    png, *d = draw()
    totals = [t + x for t, x in zip(totals, d)]
    same = same and png == first
check("10 more frames: uploads, bytes, reallocations", totals[:3], [0, 0, 0])
check("10 more frames: still drawn every frame", totals[3], 10)
check("10 more frames: identical pixels", same, True)
check("per-grid count", vg.gpu_upload_count, 1)

print("2. moving and rotating a grid is not an upload")
moved_ok = True
ups = 0
for i in range(5):
    vg.offset = (0.5 * i, 0.0, 0.0)
    vg.rotation = 10.0 * i
    png, up, by, re, dr = draw()
    ups += up + by
    moved_ok = moved_ok and dr == 1
check("5 transformed frames: uploads + bytes", ups, 0)
check("5 transformed frames: drawn", moved_ok, True)
check("transform changed the picture", png != first, True)
vg.offset = (0.0, 0.0, 0.0)
vg.rotation = 0.0
png, up, by, re, dr = draw()
check("back at the origin: same pixels, no upload", (png == first, up), (True, 0))

print("3. an edit is exactly one re-upload")
vg.set(3, 3, 3, b)  # recolour a top-face voxel: same vertex count
count = vg.vertex_count
edited, up, by, re, dr = draw()
check("recolour: one upload", up, 1)
check("recolour: fits the buffer, no reallocation", re, 0)
check("recolour: bytes", by, vg.vertex_count * VERTEX_BYTES)
check("recolour: picture changed", edited != first, True)
png, up, by, re, dr = draw()
check("frame after the edit: no upload, same pixels", (up, by, png == edited), (0, 0, True))
vg.set(3, 4, 3, a)  # a voxel on top: the mesh grows
grown, up, by, re, dr = draw()
check("mesh grew", vg.vertex_count > count, True)
check("growth: one upload, one reallocation", (up, re), (1, 1))
check("growth: bytes", by, vg.vertex_count * VERTEX_BYTES)
vg.set(3, 4, 3, 0)  # shrink again: reuses the larger storage
png, up, by, re, dr = draw()
check("shrink: one upload, no reallocation", (up, re), (1, 0))
check("shrink: bytes are the smaller mesh", by, vg.vertex_count * VERTEX_BYTES)
check("shrink: pixels match the recoloured frame", png == edited, True)
vg.set(3, 3, 3, a)
png, up, by, re, dr = draw()
check("edit undone: pixels match the first frame", (png == first, up), (True, 1))
vg.set(3, 3, 3, b)
vg.set(3, 3, 3, a)
vg.set(2, 2, 2, a)
png, up, by, re, dr = draw()
check("three set() calls in one frame: one upload", up, 1)
n = vg.gpu_upload_count
vg.set(3, 3, 3, b)
vg.rebuild_mesh()  # meshes on the CPU now: the upload must still happen at the next draw
png, up, by, re, dr = draw()
check("rebuild_mesh() before the draw: uploaded, right pixels", (up, png == edited), (1, True))
check("per-grid count followed", vg.gpu_upload_count, n + 1)

print("4. rendering after partial uploads equals a fresh grid's")
scene2 = new_scene("issue619_fresh")
vp2 = make_viewport(scene2)
fresh, a2, b2 = make_grid(mcrfpy.Color(200, 60, 50))
fresh.set(3, 3, 3, b2)
vp2.add_voxel_layer(fresh)
png, up, by, re, dr = draw()
check("fresh grid in the edited state: same pixels as the edited grid", png == edited, True)
check("fresh grid: one upload", (up, fresh.gpu_upload_count), (1, 1))

print("5. several grids are tracked independently")
scene3 = new_scene("issue619_multi")
vp3 = make_viewport(scene3)
made = [make_grid(mcrfpy.Color(200, 60, 50), (0.0, 0.0, 0.0)),
        make_grid(mcrfpy.Color(60, 200, 50), (9.0, 0.0, 0.0)),
        make_grid(mcrfpy.Color(60, 50, 200), (0.0, 0.0, 9.0))]
made[1][0].fill_box((1, 4, 1), (6, 6, 6), made[1][1])  # different meshes
for g, _, _ in made:
    vp3.add_voxel_layer(g)
multi, up, by, re, dr = draw()
check("three grids: three uploads, three draws", (up, dr), (3, 3))
check("three grids: bytes", by, sum(g.vertex_count for g, _, _ in made) * VERTEX_BYTES)
check("meshes differ", made[0][0].vertex_count != made[1][0].vertex_count, True)
png, up, by, re, dr = draw()
check("next frame: nothing uploaded, same pixels", (up, by, png == multi), (0, 0, True))
made[1][0].set(3, 6, 3, made[1][2])
png, up, by, re, dr = draw()
check("edit the second grid: one upload of that grid's bytes",
      (up, by), (1, made[1][0].vertex_count * VERTEX_BYTES))
check("per-grid counts", [g.gpu_upload_count for g, _, _ in made], [1, 2, 1])
check("picture changed", png != multi, True)
made[1][0].set(3, 6, 3, made[1][1])
png, up, by, re, dr = draw()
check("undone: the three grids render as before", png == multi, True)

print("6. a hidden grid is neither uploaded nor drawn; removal and deletion are safe")
made[2][0].visible = False
made[2][0].set(2, 3, 2, made[2][2])
png, up, by, re, dr = draw()
check("hidden and edited: no upload, two draws", (up, dr), (0, 2))
made[2][0].visible = True
png, up, by, re, dr = draw()
check("shown again: its pending edit uploads once", (up, dr), (1, 3))
check("removed", vp3.remove_voxel_layer(made[0][0]), True)
png, up, by, re, dr = draw()
check("after remove_voxel_layer: two draws, no upload", (up, dr), (0, 2))
vp3.add_voxel_layer(made[0][0])
png, up, by, re, dr = draw()
check("re-added: its buffer is still valid, no upload", (up, dr), (0, 3))
made[0][0].clear()
png, up, by, re, dr = draw()
check("emptied grid: nothing to upload or draw", (up, by, dr), (0, 0, 2))
vp3.remove_voxel_layer(made[1][0])
del made[1:]
gc.collect()
png, up, by, re, dr = draw()
check("a grid was deleted (its buffer freed): the remaining one still draws", (up, dr), (0, 1))

print("7. one grid in two viewports shares one buffer")
scene4 = new_scene("issue619_shared")
vpa = make_viewport(scene4)
vpb = mcrfpy.Viewport3D(pos=(320, 0), size=(320, 240), render_resolution=(320, 240),
                        camera_pos=(-6.0, 9.0, 14.0), camera_target=(4.0, 2.0, 4.0),
                        bg_color=mcrfpy.Color(30, 10, 10))
scene4.children.append(vpb)
shared, sa, sb = make_grid(mcrfpy.Color(200, 60, 50))
vpa.add_voxel_layer(shared)
vpb.add_voxel_layer(shared)
png, up, by, re, dr = draw()
check("two viewports: one upload, two draws", (up, dr), (1, 2))
shared.set(3, 3, 3, sb)
png, up, by, re, dr = draw()
check("edit: one upload, two draws", (up, dr), (1, 2))

if os.path.exists(SHOT):
    os.remove(SHOT)
if failures:
    print(f"FAIL: {len(failures)} check(s): {failures}")
    sys.exit(1)
print("PASS")
sys.exit(0)
