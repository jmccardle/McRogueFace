# 3D: `Viewport3D`

A `Viewport3D` is a drawable that shows a small 3D world inside a 2D scene: terrain from a
`HeightMap`, placed models, voxel structures, entities that walk a grid, and camera-facing
sprites. It renders at a low internal resolution and scales the image up, unfiltered, for a
PS1-era look. This guide covers setting one up, each kind of content, lighting, the retro
options, testing, performance and the limits.

**Experimental.** The 3D classes (`Viewport3D`, `Entity3D`, `Model3D`, `Billboard`,
`VoxelGrid`, and the `VoxelPoint` / `VoxelRegion` / `EntityCollection3D` objects they return)
are not part of the 1.0 API freeze. They can change in a minor release.

The examples come from the snippet library (`tests/snippets/520_3d_hello.py` to
`533_3d_bone_animation.py`), where each one runs as a test; `tests/integration/guide_3d_recipes_test.py`
drives their callbacks and checks what the guide says they do. In the examples, `vp` is a
`Viewport3D` and `scene` a `Scene`.

| I want to | Read |
|---|---|
| see something in 3D | section 2 |
| point the camera, set the view distance | section 3 |
| make ground from a height map | section 4 |
| place models | sections 5 and 6 |
| pose or animate a skeleton, build a skinned model in code | section 6, "Bones" |
| move bones in held poses at a fixed rate (`hold=`) | section 6, "Held poses" |
| build with blocks, or drive a vehicle | section 7 |
| move characters on a grid, click to walk | section 8 |
| build a vehicle or a crane from parts | section 8, "Moving parts" |
| show sprites in 3D | section 9 |
| change the light | section 10 |
| test a 3D scene | section 12 |

---

## 1. The world

- **Axes.** Y is up. The ground is the X-Z plane. Looking along +Z (with Y up), +X is to
  your **left**: the coordinate system is right-handed.
- **Units.** World units are yours; one navigation cell is `vp.cell_size` units (default 1).
- **Draw order inside a viewport:** mesh layers (by `z_index`, lower first), then voxel
  layers (by `z_index`), then entities, then billboards. Depth testing sorts the opaque ones.
  Entities whose `color` has alpha below 255 are translucent: they draw after the opaque
  entities, farthest from the camera first (by the entity's origin; ties keep tree order),
  and write no depth, so what lies behind them shows through. Billboards do the same.
  Shells with one centre tie, so put the inner one first in the tree (water, then the glass
  around it): seen from outside, the outer shell is nearer and must blend over the inner.
- **Rotations** of entities, mesh instances and voxel grids follow one convention, in
  degrees: `rotation` (yaw) 0 faces +Z, and positive turns toward +X (counter-clockwise seen
  from above); `pitch` positive is nose up; `roll` positive is right side down. They apply
  as roll, then pitch, then yaw.
- **Only what you add is drawn.** An empty viewport is its `bg_color`.

---

## 2. Hello, 3D

<!-- snippet: 520_3d_hello region=hello -->
```python
# A Viewport3D is a drawable like a Frame: it has a position and a size on screen.
# It renders its world at render_resolution and scales that image up to its size.
vp = mcrfpy.Viewport3D(pos=(32, 32), size=(640, 480), render_resolution=(320, 240),
                       bg_color=(30, 30, 60))
scene.children.append(vp)

# The camera: where the eye is, the point it looks at, the vertical field of view.
# (The default light comes from this side: -X, -Z and above.)
vp.camera_pos = (-4.0, 3.0, -6.0)
vp.camera_target = (0.0, 0.0, 0.0)
vp.fov = 60.0

# A 2 x 2 x 2 cube at the world origin, on a mesh layer named "props".
cube = mcrfpy.Model3D.cube(2.0, color=(220, 90, 60))
vp.add_mesh("props", cube, pos=(0.0, 0.0, 0.0))
```
<!-- /snippet -->

`Model3D` primitives and files are uploaded to the GPU when they are made, so making one
needs OpenGL: a display (under `--headless` too; use `xvfb-run` on a machine without one).
Making one with no display raises `RuntimeError` (section 12).

`bg_color`, `fog_color`, `light_color` and the `color=` arguments take a `Color`, an
`(r, g, b)` or `(r, g, b, a)` tuple, or a colour name.

---

## 3. The camera, clipping and fog

The camera is three properties: `camera_pos` (the eye), `camera_target` (the point it looks
at) and `fov` (the vertical field of view, in degrees). The image's aspect ratio is the
viewport's display `size`.

- `vp.follow(entity, distance=10, height=5, smoothing=1.0)` puts the camera `distance`
  behind and `height` above an entity, looking the way it faces. It moves the camera once:
  call it every frame (from a `Timer`) to keep following. `smoothing` below 1 moves only that
  fraction of the way per call.
- `vp.orbit_camera(angle, distance, height)` puts the camera on a circle around the current
  `camera_target`, `height` above it, leaving the target unchanged. `angle` is a yaw in
  degrees, as `Entity3D.rotation` (0 faces +Z, positive turns toward +X); the camera goes
  behind that heading, so `vp.orbit_camera(e.rotation, d, h)` sits behind entity `e`.
- `camera_pos` and `camera_target` are not animatable; move them from a `Timer`. `fov`,
  `near_clip` and `far_clip` are (`vp.animate("fov", 90.0, 1.0)`).

**Clip planes.** Only what lies between `near_clip` (default 0.1) and `far_clip` (default
100) units from the camera is drawn. Both must be positive and `near_clip < far_clip`
(otherwise `ValueError`).

**Fog.** Each vertex is blended toward `fog_color` by its distance from the camera: not at
all before `fog_near` (default 10), entirely at `fog_far` (default 100), linearly between.
Fog is independent of the clip planes. If `fog_far` is beyond `far_clip`, things are cut off
while still visible; to make them fade out instead, keep `fog_far <= far_clip` and use the
background colour as the fog colour:

<!-- snippet: 521_3d_fog_and_clip region=fog -->
```python
# Nothing beyond far_clip is drawn. Fog blends each vertex toward fog_color by its
# distance from the camera: none before fog_near, all of it at fog_far. With
# fog_far at (or inside) far_clip and fog_color equal to bg_color, things fade
# out before they are cut off.
vp.near_clip = 0.1
vp.far_clip = 60.0
vp.fog_near = 15.0
vp.fog_far = 60.0
vp.bg_color = (90, 100, 120)
vp.fog_color = (90, 100, 120)
```
<!-- /snippet -->

Fog is always applied: `enable_fog = False` does not turn it off today (section 15). To have
no fog, set `fog_near` and `fog_far` beyond `far_clip`.

---

## 4. Terrain from a HeightMap

`build_terrain(layer, heightmap, y_scale, cell_size)` turns a `HeightMap` into a mesh on a
mesh layer: the map's sample `(x, z)` becomes the vertex `(x * cell_size, value * y_scale,
z * cell_size)`, so an N x M map makes (N - 1) x (M - 1) quads. It returns the vertex count.
`apply_terrain_colors(layer, r, g, b)` colours the vertices from three maps of the same size,
values 0 to 1.

<!-- snippet: 522_3d_terrain region=terrain -->
```python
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
```
<!-- /snippet -->

Terrain is a mesh only. Walking on it is the **navigation grid**: `apply_heightmap(hm,
y_scale)` sizes the grid to the map (one cell per sample) and sets each cell's `height` to
`value * y_scale`. `set_slope_cost(max_slope, cost_multiplier)` then marks a cell not
walkable when its height differs from one of its four neighbours by more than `max_slope`
world units, and otherwise sets its `cost` to `1 + difference * cost_multiplier` (pathfinding
prefers flat ground), and `apply_threshold(hm, min_height, max_height, walkable)` sets `walkable` on
the cells whose raw map value (0 to 1, before `y_scale`) is in a range (water, pits).
`vp.at(x, z)` returns a cell (`VoxelPoint`: `walkable`, `transparent`, `height`, `cost`), which
you can also edit. `cost` is what stepping onto the cell costs a path (1.0 normal, 0
impassable); any other cost is a finite number in [0.01, 1e6], and `cost`, `set_slope_cost`
(its multiplier and every cost it makes) and a voxel material's `path_cost` raise ValueError
outside it. Costs below 1 are fine: A* and Dijkstra scale their distance estimates by the
map's cheapest cost, so paths stay the cheapest and a radius-limited Dijkstra map stays exact.

<!-- snippet: 522_3d_terrain region=walkable -->
```python
# The navigation grid: one cell per heightmap sample, height = value * y_scale.
vp.cell_size = CELL
vp.apply_heightmap(hm, y_scale=Y_SCALE)
# A cell whose height differs from a neighbour's by more than max_slope is not walkable.
vp.set_slope_cost(max_slope=0.8)
```
<!-- /snippet -->

Use the same `cell_size` for `build_terrain` and `vp.cell_size`: the terrain mesh and the
grid are scaled separately.

**Gameplay queries.** The `HeightMap` you built from is the place to ask about the ground:

- height at any point: `hm.get_interpolated((x / cell_size, z / cell_size)) * y_scale`
  (bilinear between samples; the mesh splits each quad into two triangles, so inside a quad
  the two can differ slightly);
- `hm.get_slope((x, z))` and `hm.get_normal((x, z))` at a sample, in map units: they do not
  know `y_scale` or `cell_size`;
- a cell's grid height: `vp.at(x, z).height` (already scaled).

<!-- snippet: 522_3d_terrain region=query -->
```python
def ground_height(x, z):
    """World height of the terrain at world (x, z), between samples too."""
    return hm.get_interpolated((x / CELL, z / CELL)) * Y_SCALE


# Stand a marker on the ground at a point between samples.
x, z = 12.4, 20.7
marker = mcrfpy.Model3D.cube(0.6, color=(255, 230, 80))
vp.add_mesh("props", marker, pos=(x, ground_height(x, z) + 0.3, z))
```
<!-- /snippet -->

---

## 5. Placing models: mesh layers

A **mesh layer** is a named list of placed models. `vp.add_mesh(layer, model, pos, rotation,
scale, color, pitch, roll)` places one instance and returns its index; the layer is created
the first time a name is used. One `Model3D` can be placed any number of times.

- `scale` is one number or a per-axis `(sx, sy, sz)`.
- `color` multiplies the model's vertex colours for this instance (white leaves it as it is).
- `rotation`, `pitch`, `roll` are degrees (section 1); `pos` is where the model's own origin goes.

`Model3D.cube(size, color)`, `Model3D.plane(width, depth, segments, color)` and
`Model3D.sphere(radius, segments, rings, color)` (drawn inside out today, section 15) build
primitives centred on their origin, with `color` baked into their vertices (default white).
`Model3D.cylinder(radius, height, segments, color)` and `Model3D.cone(...)` (defaults 0.5, 1.0,
12) stand on the y axis, centred on the origin, capped, with flat-shaded sides.

`Model3D.from_mesh(vertices, faces, *, face_colors, vertex_colors, uvs, normals, smooth,
unlit, texture, name, bones, joints, weights)` builds a model from your own data (`bones`,
`joints` and `weights` make it skinned: section 6, "Bones"): `vertices` are `(x, y, z)` in the model's
own space (their origin is the pivot it is placed and rotated about), and each face is 3 or
more vertex indices forming a planar, convex polygon. Counter-clockwise seen from outside is
the front (+y up, +z forward, as everywhere here); back faces are not drawn, so a card meant to
be seen from both sides needs its face twice, once reversed. `face_colors` is one colour or
one per face, `vertex_colors` one per vertex; `smooth=True` averages normals over the faces
sharing a vertex; `normals=` gives one `(x, y, z)` per vertex instead (finite, not zero,
normalized for you), interpolated across each face, and cannot be combined with `smooth=True`
(`ValueError`). `uvs` gives one `(u, v)` per corner of each face, 0..1 across the whole
texture with `(0, 0)` its top-left pixel, or `None` for a face that stays untextured.
`Model3D.texture` (or `texture=`) is sampled nearest; the texel colour multiplies the
face/vertex colour and the per-draw tint. (On a glTF model it overrides the file's own
material textures; section 6.) A model without UVs refuses a texture; the
primitives all have UVs. `unlit` (True, or one bool per face) draws those faces at full
brightness, as billboards are, whatever `light_dir` says: lamps, screens, glowing pickups.
`Entity3D.unlit = True` does the same for a whole entity. Numbers may be anything with `__float__` (vertices) or `__index__`
(face indices), so numpy scalars work; a float index is a `TypeError`. For big meshes,
`vertices` and `normals` may be a C-contiguous float32 buffer (`array('f')`, a `memoryview`, a
numpy float32 array, 1-D or N x 3) and `faces` a uint32 buffer of triangles (3 per face);
a float64 or integer buffer converts by value instead, with the same finite and range
checks as the sequence path — except that `faces` takes integer formats only, so a float
buffer for `faces` is a `TypeError`, as is a buffer of any other format. Colours and
`uvs` take sequences only. Bad data raises `ValueError`, `IndexError` or `TypeError` naming the
offending index. `materials=[(name, texture or None), ...]` with `face_materials=` (one
material index per face) gives the model named materials, as a glTF file would
(`material_names`, `textures`): each material's texture is drawn on its faces with UVs
(clamped), and faces of different materials become separate submeshes, so an entity can flip
one material's cell (section 8). Names are unique, not empty and not all digits; a face of a
textured material needs UVs. `texture=` stays the override drawn over every material while set.

<!-- snippet: 523_3d_meshes region=primitives -->
```python
# Primitives are built centred on their own origin. color is baked into the model.
floor = mcrfpy.Model3D.plane(16.0, 16.0, segments=4, color=(90, 110, 90))
box = mcrfpy.Model3D.cube(1.0)                   # white: tinted per placement below
```
<!-- /snippet -->

<!-- snippet: 523_3d_meshes region=place -->
```python
# add_mesh(layer, model, pos, rotation, scale, color, pitch, roll) places one instance;
# the layer is created on first use. One model can be placed any number of times.
vp.add_mesh("ground", floor, pos=(2.0, 0.0, 3.0))
vp.add_mesh("props", box, pos=(0.0, 0.5, 0.0), color=(230, 80, 60))
# a long beam: per-axis scale (sx, sy, sz), turned 30 degrees (yaw) toward +X
vp.add_mesh("props", box, pos=(3.0, 0.25, 0.0), scale=(0.5, 0.5, 3.0), rotation=30.0,
            color=(80, 160, 230))
# a ramp: nose (+Z end) up 20 degrees
vp.add_mesh("props", box, pos=(0.0, 0.6, 4.0), scale=(1.5, 0.2, 3.0), pitch=20.0,
            color=(220, 200, 90))
# a banked plank: right side down 30 degrees
vp.add_mesh("props", box, pos=(4.0, 1.0, 5.0), scale=(2.0, 0.2, 1.0), roll=30.0,
            color=(170, 100, 200))
```
<!-- /snippet -->

`add_mesh` returns a `MeshInstance` handle. Its `pos`, `rotation`, `pitch`, `roll`, `scale`,
`color` and `visible` are writable, and `remove()` takes that one instance out. Each instance
has an `id` that stays the same for its life and is never reused, so removing one never
disturbs another; `layer.mesh(id)` gets a handle back from a stored id. Once an instance is
removed (or its layer's `clear_meshes()` runs), its handle and id raise `ValueError`. For
things that walk, path-find or animate, use an `Entity3D` (section 8); for blocky structures,
a `VoxelGrid` (section 7).

<!-- snippet: 523_3d_meshes region=layers -->
```python
# A layer is an object: vp.add_layer(name) gets or makes it, vp.layer(name) finds it,
# vp.layers lists them. Layers draw in z_index order (lower first).
effects = vp.add_layer("effects", z_index=10)
# add_mesh returns a MeshInstance handle: move, recolour, hide or remove that one prop.
spark = effects.add_mesh(box, pos=(0.0, 2.0, 0.0), scale=0.4, color=(255, 255, 0))
spark.pos = (1.0, 2.5, 0.0)      # move it
spark.color = "orange"           # recolour it
spark.visible = False            # hide it
spark.remove()                   # remove it; every other instance keeps its id
effects.clear_meshes()           # empty the layer, keep it
vp.remove_layer(effects)         # remove the layer (by object, or by name)
```
<!-- /snippet -->

Mesh layers follow the 2D layer model (`Grid.add_layer` / `layer()` / `layers` /
`remove_layer`). A `MeshLayer` can be built on its own, `mcrfpy.MeshLayer(name="ground",
z_index=0)`, given terrain and props, and attached later with `vp.add_layer(layer)`; a named
layer replaces any layer of the same name. `layer.viewport` says where it is (setting it moves
the layer; `None` detaches it). A layer removed from its viewport keeps its terrain and
instances and can be attached again. `vertex_count` and `mesh_count` are live.

Terrain is drawn as a grid of chunks, and chunks outside the camera frustum are skipped (#618).
`layer.chunk_size` is the chunk side in cells (default 16; 0 draws the terrain in one call with
no culling), `layer.culling` turns the frustum test off while keeping the chunks, and
`layer.chunk_count` reads how many chunks there are. None of them changes the picture.
`vp.terrain_stats` reports the viewport's last render as `{'draws', 'chunks_total',
'chunks_visible', 'chunks_culled'}`; `mcrfpy.get_metrics()` has the sum over all viewports as
`mesh_terrain_draws` and `mesh_chunks_*`. Mesh instances are not culled. The name-taking
viewport methods do what the layer's own methods do: `build_terrain(name, ...)` and
`add_mesh(name, ...)` make the layer (z_index 0) on first use, while `clear_meshes(name)` and
`apply_terrain_colors(name, ...)` raise `ValueError` for an unknown name, as `remove_layer(name)`
raises `KeyError`.

---

## 6. glTF models and animation

`Model3D(path)` loads a glTF 2.0 file (`.glb` or `.gltf`). A file that cannot be opened or
parsed raises `RuntimeError`; one whose contents do not hold together raises `ValueError` naming
the file and the part at fault: an accessor or an image that runs past its data, fewer normals
than vertices, an index that names no vertex, a buffer with no data. So a damaged file, or one
from a player's mod, is an exception to catch, never a crash. A fault in something the loader does
not read (see below) does not stop the load. Read `bounds` (`((min_x, min_y, min_z), (max_x, max_y, max_z))`, in the file's
units) to choose a scale.

<!-- snippet: 524_3d_gltf region=load -->
```python
# Model3D(path) loads a glTF 2.0 file (.glb or .gltf); a missing file raises RuntimeError.
# bounds is the model's box in its own units: check it to pick a scale.
crystal = mcrfpy.Model3D("assets/models/crystal.glb")
(lo, hi) = crystal.bounds
height = hi[1] - lo[1]                          # 1.25 units, standing on y = 0
vp.add_mesh("props", crystal, pos=(1.6, 0.0, 3.6), scale=1.0 / height, rotation=20.0)
vp.add_mesh("props", crystal, pos=(2.6, 0.0, 3.4), scale=0.5 / height, rotation=75.0)
```
<!-- /snippet -->

A model with a skeleton (`has_skeleton`, `animation_clips`) plays its clips on an
`Entity3D`: set `anim_clip` to a clip name, and `anim_loop`, `anim_speed`, `anim_paused`
as you like. `auto_animate` with `walk_clip` and `idle_clip` switches between two clips as
the entity moves and stops; `on_anim_complete(entity, clip)` is called when a clip that does
not loop ends.

<!-- snippet: 524_3d_gltf region=animated -->
```python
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
```
<!-- /snippet -->

Each channel of a clip moves between its keys the way the file's sampler says. `LINEAR` blends
(rotations the shorter way round). `STEP` holds each key's value until the time of the next key,
so a model animated in stepped keys keeps its held poses. `CUBICSPLINE` follows a smooth curve
through the keys, shaped by the tangents stored with them. Before the first key and after the
last, a channel keeps that key's value; the clip lasts until its latest key. In a looping `STEP`
clip the last key is where the clip wraps, so its value is not seen: end the clip with a key
that repeats the first value to give the pose before it its full time. A sampler whose keys and
values do not fit together (a wrong number of values for its interpolation, a wrong type, key
times that go backwards or are not finite) raises `ValueError` naming the file, the clip and
the channel.

A skinned model with no clip playing (no usable `anim_clip`: unset, empty, or naming no clip) draws its rest pose.

**What the loader reads:** mesh vertices (position, normal, `TEXCOORD_0`, vertex colour), the
skin, the animation clips, and from each material its base colour: `baseColorFactor`, which
multiplies the vertex colour, and `baseColorTexture`, drawn on that material's meshes
(nearest sampling, like every 3D texture). A texture may be a PNG or a JPEG, embedded in the
`.glb`, a `data:` URI, or a file named relative to the `.gltf` (percent-encoding is decoded).
The texture's sampler decides what UVs outside 0..1 do: `REPEAT` (glTF's default),
`CLAMP_TO_EDGE` or `MIRRORED_REPEAT`, per axis; its filters are ignored. A material with
`KHR_materials_unlit` draws its meshes unlit. A texture that cannot be used raises
`RuntimeError` naming the file and the material: a missing file, an image that does not
decode, a type other than PNG or JPEG (KTX2, WebP), a `texCoord` other than 0, a
`KHR_texture_transform`, or a textured material on a primitive without `TEXCOORD_0`. Nothing
falls back to white.

`material_names` and `textures` list the materials by glTF index (`''` for a material with no
name; `None` for one with no texture; materials naming one image share one `Texture`).
Setting `Model3D.texture` overrides them: that texture is drawn on every mesh with UVs (the
materials' factors and wraps still apply), and setting it back to `None` restores each mesh's
own. Metallic, roughness, normal, occlusion and emissive maps, `alphaMode` and every other
material property are ignored; a texel with alpha below 0.5 is cut out, as on every 3D
texture.

The loader does **not** apply the transforms of the file's scene nodes to its meshes. A skin is
the exception, as glTF defines it: a joint's transform includes every node above it, joint or
not, so Blender's "Armature" node turns, scales and (in a clip) animates the skeleton below it,
while a skinned mesh's own node is ignored. A model without materials draws in its vertex colours, white when it has none (tint
it with `color`). A model authored Z-up, or rotated by its scene node, needs a `pitch` or
`rotation` to stand up.

The two models in this example ship with the engine, in `assets/models/`: `crystal.glb`, a
static faceted mesh with UVs and vertex colours, and `sprout.glb`, a skinned stalk with three
joints (`root`, `mid`, `tip`) and the clips `idle` (2 s, a gentle sway) and `walk` (0.8 s, a
strong nod). Both stand on y = 0 with +Y up. They are the project's own work, written by
`tools/build_sample_models.py`; read it for a small, complete example of a skinned glTF file.

### Bones: posing a skeleton from code

A skeleton is a tree of bones: each bone has a transform relative to its parent, so turning a
bone carries every bone below it. A skinned model's vertices each follow up to 4 bones, mixed
by weight, so the mesh bends where the bones meet.

A skinned model's skeleton is readable from Python: `bone_names` (by bone index),
`bone_parents` (each bone's parent index, -1 for a root), `bone_rest` (each bone's rest pose
relative to its parent, as `(translation, rotation, scale)`) and `bone_index(name)`. Only the
skin's joints are bones: a file's other nodes above them (Blender's "Armature") move the
skeleton, but are not listed, are not part of `bone_rest` and cannot be posed. An
`Entity3D` holding the model can pose any bone, and a pose works whether a clip plays or not.

**Rotations are quaternions `(x, y, z, w)`, w last,** as in glTF (not `(w, x, y, z)`). A
turn of `a` radians about a unit axis `(ax, ay, az)` is
`(ax * sin(a/2), ay * sin(a/2), az * sin(a/2), cos(a/2))`; the identity is `(0, 0, 0, 1)`. A
quaternion you pass is made unit length; a zero one raises `ValueError`.
The sprout examples below share this setup: `sprout_at(x)` stands a sample sprout side-on at
`x`, `ease` is the easing their animations use, and `turn(axis, degrees)` makes a quaternion.

<!-- snippet: 533_3d_bone_animation region=setup -->
```python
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
```
<!-- /snippet -->

**A skinned model built in code.** `Model3D.from_mesh(..., bones=, joints=, weights=)` makes
the model skinned. `bones` is one `(name, parent[, translation[, rotation[, scale]]])` per
bone: the rest pose, relative to the parent, whose index must be -1 (a root) or an earlier
bone's. Names are unique, not empty and not all digits (see the index rule below); at most 64
bones. The vertices are given in the rest pose. `joints` gives each vertex 1 to 4 bone
indices and `weights` as many weights (0 or more, not all zero, normalised to sum 1). As with
the other arrays, `joints` and `weights` may be buffers, 4 values per vertex.

<!-- snippet: 532_3d_tentacle region=build -->
```python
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
```
<!-- /snippet -->

**Posing.** `entity.set_bone_pose(bone, rotation=, translation=, scale=)` poses one bone
(a name or an index), relative to its parent bone; give any of the three components.
`get_bone_pose(bone)` returns `(rotation, translation, scale)`, `None` for a component the
pose does not set. `clear_bone_pose(bone)` drops one bone's pose, and `clear_bone_pose()`
every bone's. A pose is the entity's own: entities sharing a model each hold their own. It is
kept when `anim_clip` changes, and dropped when the entity's `model` changes.

**A pose replaces, it does not add.** Each component a pose sets takes the place of the rest
value (and of the clip's): it is not an offset from it. A bone's rest translation is usually
its distance from its parent, so on the tentacle `translation=(0, 0.1, 0)` would put bone 3
0.1 above bone 2 instead of 0.5, and squash that segment. To move a bone from where it rests,
start from `bone_rest`:

<!-- snippet: 532_3d_tentacle region=rest -->
```python
# A pose REPLACES the rest value of each component it sets; it is not added to it. Bone 3
# rests 0.5 above bone 2, so translation=(0, 0.1, 0) would put it 0.1 above bone 2 and
# squash that segment. To move a bone from where it rests, start from bone_rest:
(t, rotation, scale) = tentacle_model.bone_rest[3]
tentacle.set_bone_pose(3, translation=(t[0], t[1] + 0.15, t[2]))   # bone 3 and up rise 0.15
```
<!-- /snippet -->

For a pose that changes every frame, `set_bone_poses(indices, rotations=, translations=,
scales=)` sets many bones in one call: `indices` are bone indices, and each component given
has 4 (rotation) or 3 floats per index. Each may be a sequence of tuples or a C-contiguous
buffer (`array('f')`, a numpy float32 array, 1-D or N x 4 / N x 3), which is read as it is
(float64 and integer buffers are converted by value). If anything is wrong, it raises and
sets nothing. Fill the buffers in place and a frame allocates nothing;
`tests/benchmarks/bone_pose_bench.py` times a 54-bone skeleton posed this way every frame.

<!-- snippet: 532_3d_tentacle region=pose -->
```python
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
```
<!-- /snippet -->

**Layers, per component.** What a bone draws is its rest pose, replaced by the playing clip
where the clip has a channel, replaced by the entity's pose where the pose sets one. Each of
rotation, translation and scale is decided on its own: a pose that sets only a rotation leaves
the clip's translation and scale in place, and every bone the pose does not name plays the
clip as before. Clear the pose and the clip (or, with no clip, the rest pose) shows through.

<!-- snippet: 533_3d_bone_animation region=override -->
```python
# A pose goes over a playing clip, one component of one bone at a time: this sprout walks,
# but its tip's rotation is ours. The tip's translation and scale, and the other bones,
# still come from the clip.
walker = sprout_at(-1.2)
walker.anim_clip = "walk"
walker.anim_loop = True
walker.set_bone_pose("tip", rotation=turn("x", -70))
print(walker.get_bone_pose("tip"))      # ((-0.574, 0.0, 0.0, 0.819), None, None), rounded
```
<!-- /snippet -->

**Animating bones.** `animate()` takes three properties per bone:
`"bone[NAME].rotation"` (a quaternion target, slerped along the shortest path),
`"bone[NAME].translation"` and `"bone[NAME].scale"` (`(x, y, z)` targets, interpolated
linearly). They write the pose layer, as `set_bone_pose` would. `NAME` is a bone name or an
index. **A `NAME` of digits only is always an index:** `bone[2]` is the third bone, even if
some other bone is named `"2"`. A glTF file may have such names; reach those bones with
`Model3D.bone_index("2")`, which looks up names only. `from_mesh` refuses an all-digit name,
so a model you build has none. However it was written, the animation's property, and what its
callback receives, is spelt with the index: `"bone[2].rotation"`.

<!-- snippet: 533_3d_bone_animation region=index -->
```python
# bone[NAME] takes a bone's name or its index (its place in bone_names). A NAME of digits
# only is always an index: bone[2] is "tip" here.
nodder = sprout_at(0.0)
nodder.set_bone_pose(2, rotation=turn("x", -40))         # bent one way...
nodder.animate("bone[2].rotation", turn("x", 40), 1.5, ease)    # ...nods to the other
print(sprout_model.bone_index("tip"))   # 2: the index of a name (also for a bone named "12")
```
<!-- /snippet -->

The same properties are steps of an `mcrfpy.AnimationChain` or `mcrfpy.AnimationGroup`, so a
looping motion is one call that the engine runs with no Python per frame, and that needs no
reference kept:

<!-- snippet: 533_3d_bone_animation region=breathe -->
```python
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
```
<!-- /snippet -->

**Held poses (a pose rate).** Late-90s characters move in held poses: the bones change about
12 times a second while the game draws at 60. Pass `hold=` (seconds) to `animate()`, to an
`AnimationChain` or `AnimationGroup` (every step that sets none takes it, nested chains and
groups included), or to one step as a trailing dict, `(entity, "bone[mid].scale", (1, 1, 1),
1.2, ease, {"hold": 1/12})`. The animation then shows its value sampled only at whole multiples
of `hold` on the engine's animation clock (the time frames have advanced animations by, from 0
at startup), and keeps it in between: a rotation shows the slerp at that moment. So every
animation with the same hold changes on the same frames, however long it is and whenever it
started, and a rig of separate bone animations steps as one character. Until the first multiple
after its start an animation shows its start value; its end value lands exactly when it ends,
on or off the grid, and callbacks, conflict modes and step claims work as without a hold.
`hold` must be finite and at least a microsecond (else `ValueError`); `None` is continuous.
Under `mcrfpy.step(1/60)` a hold of `1/12` changes the pose on every fifth frame.

**Who owns a bone component.** An animation holds the bone component it animates (one bone's
rotation, translation or scale; a name and its index are the same component). Writing that
component yourself, with `set_bone_pose`, `set_bone_poses` or `clear_bone_pose`, stops the
`animate()` animation holding it.

**Chains and groups** claim a bone component only while one of their steps is animating it;
delays, callables and the time between steps leave it free. If anything else takes that
component while a step holds it (an `animate()` on it, `set_bone_pose()`, `set_bone_poses()`
or `clear_bone_pose()`, or one of the chain's own callables), only that step is cancelled: it
stops writing, its time still runs out, and the rest of the chain (later steps on the same
bone included, and the next pass of a loop) runs on schedule. An
`animate(..., conflict_mode='queue')` waits for the current step to end, then goes next; if
the chain's next step on that component starts at the same moment, that step is the one
cancelled, and the chain carries on. (A queued animation of duration 0 writes its value and
runs its callback between the two steps; it takes no time, so it cancels neither.)
`conflict_mode='error'` raises only while a step holds the component.

---

## 7. Voxels

A `VoxelGrid((width, height, depth), cell_size)` is a box of voxels, each holding a
material id (0-255; 0 is air). `add_material(name, color, transparent=False)` returns the
next id. Voxel `(x, y, z)` fills `(x, y, z) * cell_size` to `(x + 1, y + 1, z + 1) *
cell_size` in the grid's own space.

- One voxel: `set(x, y, z, id)`, `get(x, y, z)` (out of range: `set` does nothing, `get`
  returns 0).
- Bulk, with inclusive corners: `fill(id)`, `clear()`, `fill_box(min, max, id)`,
  `fill_box_hollow(min, max, id, thickness)`, `fill_sphere(center, radius, id)`,
  `fill_cylinder(base, radius, height, id)`, `fill_noise(min, max, id, threshold, scale,
  seed)`. Material 0 carves.
- Prefabs: `copy_region(min, max)` returns a `VoxelRegion`; `paste_region(region, pos,
  skip_air=True)` stamps it, into this grid or another.
- Files: `save(path)` / `load(path)` (`.mcvg`, run-length encoded) and `to_bytes()` /
  `from_bytes(data)`. `load` and `from_bytes` replace the grid's size, cell size, materials
  and voxels, and raise instead of returning `False`: `ValueError` for data that is not a
  valid grid (the message names the file), `OSError` for a file that cannot be read. A failed
  load leaves the grid as it was.
- Size limits: each dimension is 1 to 16384 and `width * height * depth` is at most
  268,435,456 (2**28; one byte per voxel, so 256 MiB). `VoxelGrid(size=...)`, `load` and
  `from_bytes` all refuse anything else with `ValueError`. Bulk-fill and paste coordinates may
  be any integers that fit a C `int` (outside the grid they write nothing; a larger Python
  int is `OverflowError`); `fill_noise`'s `scale` must be finite and at most 65536 in
  magnitude.

`vp.add_voxel_layer(grid, z_index)` shows a grid. Its mesh is rebuilt, and sent to the GPU
once, on the next draw after any change; a grid whose voxels did not change costs no upload,
however it is moved or rotated. `greedy_meshing = True` merges flat runs of one material into
large faces, which cuts the vertex count by a large factor on walls and floors.

<!-- snippet: 525_3d_voxels region=build -->
```python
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
```
<!-- /snippet -->

Voxels draw in their material's colour, lit like everything else. A material's `transparent`
flag means "do not hide the faces next to it" (meshing) and "lets sight through" (navigation):
the voxel itself is still drawn opaque.

`project_voxel_to_nav(grid, headroom, reference=None)` derives the navigation grid from
voxels: a column's floor is its highest standing voxel, a solid voxel with at least
`headroom` voxels of air above it (the grid's top counts as no air), whose top is at or below
`reference`. A column with a floor is walkable, its `height` is the floor's top and its `cost`
the floor material's `path_cost` (0: impassable); a column without one is not walkable.
`reference` is a world Y (the grid's offset included, as cell heights are) and picks the
storey: with the default, None (no limit), a room with open sky above its roof projects the
roof, so pass a height at or above the storey's floor and below the next one up (a cell's
`height`, or an entity's foot height, passed back selects its storey). One navigation grid
holds one storey at a time: project again with another `reference` to walk upstairs. A column is marked not `transparent` only if an opaque voxel sits
at eye level, `headroom` voxels above a floor (or the grid's top layer, if that is lower). For a
walkable column that floor is its own, where an entity stands, so a raised walkway or a plateau
(rim included) is see-through; for a column with no standing room on top, it is the lowest
floor among the column and its eight neighbours. A floor, a knee-high step or a ceiling lets
sight through; a wall or pillar rising from the floor, without standing room on top, does not.
Sight is one value per column, the same for every viewer: a wall low enough to stand on is a
walkway, and does not block a viewer on the ground beside it either.
Sight is judged per storey too: every floor is taken under the same `reference`.
`project_all_voxels_to_nav(headroom, reference=None)` does every voxel layer in `z_index`
order, with one `reference` for all of them.

<!-- snippet: 525_3d_voxels region=nav -->
```python
# Walkability from the voxels: a column's floor is its highest solid voxel with `headroom`
# voxels of air above it. This room has no roof; for one that has, pass reference= (a world
# height at or above the floor, below the roof) or the roof is projected as the floor.
vp.set_grid_size(16, 16)
vp.project_voxel_to_nav(room, headroom=2)
```
<!-- /snippet -->

### Moving a voxel model: a vehicle

`offset` is where the grid's origin (the corner of voxel `(0, 0, 0)`) sits in the world;
`rotation`, `pitch` and `roll` turn the grid about that corner. To turn a vehicle about its
middle, set the offset to where the middle carries the corner:

<!-- snippet: 526_3d_vehicle region=model -->
```python
# A small car: 4 wide (X), 2 high (Y), 6 long (Z), its nose toward +Z.
car = mcrfpy.VoxelGrid((4, 2, 6), cell_size=0.5)
body = car.add_material("body", color=(210, 60, 50))
cab = car.add_material("cab", color=(60, 70, 90))
car.fill_box((0, 0, 0), (3, 0, 5), body)
car.fill_box((0, 1, 1), (3, 1, 3), cab)
vp.add_voxel_layer(car)
```
<!-- /snippet -->

<!-- snippet: 526_3d_vehicle region=place -->
```python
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
```
<!-- /snippet -->

Driving is a `Timer` that reads the held keys from `mcrfpy.keyboard` (`keyboard[key]` is
True while the key is held; `keyboard.pressed` is the set of held keys) and calls `place()`:

<!-- snippet: 526_3d_vehicle region=drive -->
```python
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
```
<!-- /snippet -->

A `VoxelGrid` has no `animate()`: move it from a `Timer`, as here. For something that must run once
per frame, override `Scene.update(dt)` instead of a 16 ms `Timer` ([input.md](input.md), "Frame order").

---

## 8. Entities

An `Entity3D` is an object on the viewport's navigation grid. Give the viewport a grid
first (`set_grid_size(width, depth)`, or `apply_heightmap` / `project_voxel_to_nav`), then
append entities to `vp.entities`. An entity draws its `model`, and `color` multiplies the
model's colours (default white). With no `model` it draws nothing: give it `Model3D.cube()`
for a 1-unit cube.

**Flipbook cells.** `sprite_index` (default `None`) picks one cell of the model's texture,
the texture read as a sprite sheet: cells counted left to right, top to bottom, at the
`Texture`'s sprite size, as a billboard counts them (section 9). The model's 0..1 UVs then
span that cell instead of the whole texture, and sampling stays inside it, so neighbouring
cells never bleed in; faces without UVs are unchanged. It is per entity: entities sharing one
model each draw their own cell, so a face, a screen or a control panel changes frames by
assigning or animating `sprite_index` (an int, or a frame list such as `[0, 1, 2, 1]`), with
no model swap. `None` draws the whole texture. A cell is counted in the texture each submesh
actually draws (`Model3D.texture` when set, else its material's, section 6), and
`sprite_index` applies to every textured submesh, so every one of those textures must have
it: an index one of them lacks raises `IndexError` naming it, and an int on an entity whose
model has no texture raises `ValueError`; with no model the index is stored and checked when a
model is assigned. `animate()` to an int needs a starting cell (from `None` it raises
`ValueError`; a frame list needs none). If a shared model's `texture` is later replaced by one
without that cell, the submeshes that lost it are not drawn, and a warning on stderr names the
index and the cell count (once).

**Cells per material.** On a character, `sprite_index` would put the body into the face cell
too. `entity.set_material_cell("face", 3)` flips only the submeshes of material `face` to cell
3 of the texture that material draws, leaving the rest of the model alone; `None` clears it,
and `material_cell("face")` reads it back (an int or `None`; `material_cells` is a read-only
dict of them all). A material is named as in `Model3D.material_names`, or by index (a string
of digits is an index, as for `bone[NAME]`). Per entity again: two heroes sharing one model
blink independently. A material's own cell wins for that material; `sprite_index` applies to
the materials without one. Animate it as `"material[face].sprite_index"`, an int or a frame
list, with `hold=` for a stepped blink. An unknown name raises `KeyError`, an index or a cell
out of range `IndexError`, and a material with no texture or no faces with UVs `ValueError`;
with no model the cell is stored and checked when a model is assigned (a model without that
material, or whose texture lacks the cell, is refused). A glTF texture is a single cell (its
whole image), so a glTF material's cells come from an atlas set as `Model3D.texture`, whose
sprite size counts them; `from_mesh(materials=[(name, texture), ...], face_materials=[...])`
builds a model whose materials carry their own atlases (section 5).

An entity's cell is `pos` (`(x, z)`, integers). It stands in the middle of the cell, at the
cell's `height` + 0.5 (the centre of a 1-unit model such as `Model3D.cube()`): `world_pos` is
`((x + 0.5) * cell_size, height + 0.5, (z + 0.5) * cell_size)`.

- `teleport(x, z)` jumps to a cell.
- `follow_path(path)` walks a list of cells, one cell after another, `move_speed` seconds per
  cell (default 0.2, 5 cells per second; the same contract as a 2D `Entity.move_speed`: 0 is
  instant, a negative value raises `ValueError`). A new
  path **replaces** the steps still queued: the step in progress finishes, then the entity
  walks the new path (`follow_path(path, append=True)` queues it behind them instead). Every
  step must be a cell of the entity's viewport grid (ValueError naming the first that is not,
  and nothing is queued); an entity in no viewport queues its steps unchecked. `pos`
  is always the cell being walked to (it changes at once when a step starts), `world_pos`
  follows it smoothly, and `is_moving` is True until the last step ends. `clear_path()` drops
  the queued steps; the current one finishes.
- Assigning `pos` queues one move straight to that cell (in a line, not around walls).
- `path_to(x, z)` is the cheapest A* path (a list of cells) around cells that are not
  walkable, each step costing the cell's `cost` (diagonal steps allowed). `follow_path` also
  takes the `AStarPath` that `entity.find_path(target)` returns.
- The navigation queries are the 2D `Grid`'s, with a cell `(x, z)` read as `(x, y)`:
  `vp.find_path(start, end, diagonal_cost=1.41, heuristic=None, weight=1.0)` returns an
  `AStarPath` (or None), `vp.get_dijkstra_map(root)` a `DijkstraMap`, both over the cells'
  `cost`. There is no `collide=` (it names an entity label; `Entity3D` has none), and a
  Dijkstra map is not cached.
- `place_blocking(grid_pos, footprint)` marks a rectangle of cells blocked (walls, props).

<!-- snippet: 527_3d_entities region=grid -->
```python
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
```
<!-- /snippet -->

The walk and skeletal animation run on the simulation clock, with timers and `animate()`:
every frame, and in `mcrfpy.step(dt)` by exactly `dt` (one long step walks across as many
cells as that time covers). They run whether the viewport is drawn or not, and drawing it
(a screenshot included) never advances them.

**Free positioning.** For anything that is not grid-stepped, set `world_x`, `world_y` and
`world_z` (floats, animatable). The cell (`pos`) does not follow: it is what pathfinding and
field of view use. A later grid move puts the entity back on its cell.

<!-- snippet: 527_3d_entities region=free -->
```python
# Anything that is not grid-stepped (a projectile, a hovering drone) is placed in world
# units with world_x / world_y / world_z, which animate() also drives.
drone = mcrfpy.Entity3D(pos=(0, 0), color=(255, 200, 60), scale=0.5)
drone.model = cube
vp.entities.append(drone)
drone.world_x, drone.world_y, drone.world_z = 9.5, 2.5, 2.5
drone.animate("world_z", 9.5, 4.0, mcrfpy.Easing.EASE_IN_OUT, loop=True)
```
<!-- /snippet -->

**Facing and size.** `rotation`, `pitch` and `roll` follow section 1; `scale` is a number
or a per-axis `(x, y, z)` (reading `scale` gives the X scale; `scale_x`/`scale_y`/`scale_z`
read and animate each axis).

<!-- snippet: 527_3d_entities region=facing -->
```python
# rotation is yaw in degrees: 0 faces +Z, positive turns toward +X. pitch: nose up.
# roll: right side down. color multiplies the model's colours (white = unchanged).
arrow = mcrfpy.Model3D.cube(1.0)
scout = mcrfpy.Entity3D(pos=(8, 9), color=(255, 120, 120), scale=(0.4, 0.4, 1.2))
vp.entities.append(scout)
scout.model = arrow
scout.rotation = 90.0                      # its long axis now points along +X
```
<!-- /snippet -->

**Click to walk.** `screen_to_world(x, y, y_plane=0.0)` casts a ray through a point of the
viewport, in its display pixels from its top-left corner, and returns where it meets the
horizontal plane `y = y_plane`, or None. It does not hit terrain or models: pass the ground
height you expect as `y_plane`.

<!-- snippet: 527_3d_entities region=click -->
```python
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
```
<!-- /snippet -->

**Field of view.** `vp.compute_fov((x, z), radius=0, light_walls=True, algorithm=FOV.BASIC)`
computes it exactly as the 2D `Grid.compute_fov` does (radius 0 is unlimited) and returns None;
`vp.is_in_fov(x, z)` reads it back. Per entity, `entity.update_visibility()` computes from the
entity's cell, and `entity.at(x, z)` returns `{"visible": ..., "discovered": ...}` for that
entity (discovered = ever seen).

`vp.entities` is a list-like `EntityCollection3D`: `append`, `extend`, `remove`, `pop`,
`find(name)`, `len()`, indexing (negative too) and iteration.

### Moving parts: children

An entity can own other entities. `entity.children` is a collection like `vp.entities`
(`append`, `extend`, `remove`, `pop`, `clear`, `find(name)`, `len()`, indexing, iteration), and
`child.parent` (read-only) is the owner, or None. Only roots are in `vp.entities` and on the
navigation grid; a child draws and moves with its parent. This is how to build a vehicle, a
crane or a character: one tree per object.

**A group node.** An entity with no `model` draws nothing (`Model3D.cube()` is the way to get a
cube). It is still a node: its children draw, and a model-less parent never hides them from
frustum culling, because each child is culled by its own bounds (a model-less entity's own are
a point). So the root of a tree is usually a model-less handle that stands on the grid, and
the visible parts hang under it. A visible entity with no model **and** no children draws
nothing at all, which is usually a mistake, so the first one a frame draws (its origin in view)
prints one warning on stderr, naming it and its position (once per run, not per entity); it
does not raise, because a group may get its model or children after its first frame.

<!-- snippet: 531_3d_moving_parts region=build -->
```python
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
```
<!-- /snippet -->

**One owner.** An entity is in one place: a viewport, or one parent's `children`. Appending it
somewhere else moves it, whether it was a root or a child. Appending an entity to its own
children, or to a descendant's, would make it its own ancestor: that raises `ValueError` and
changes nothing. Removing a root from the viewport takes its children with it.

<!-- snippet: 531_3d_moving_parts region=owner -->
```python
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
```
<!-- /snippet -->

**Parent-relative values.** A child's `world_x`/`world_y`/`world_z`, `rotation`, `pitch`,
`roll` and `scale` are relative to its parent, and so is what `animate()` drives: spin a
wheel with `wheel.animate("pitch", ...)` and it turns on the car, wherever the car is. They
compose down the tree, the scale included, so give a node with children a plain scale and put
a squashed one on a leaf, as the crane's beam does. `to_world(point=(0, 0, 0))` returns where a
point of the entity's own space is in the world (a tuple of floats).

<!-- snippet: 531_3d_moving_parts region=frames -->
```python
# world_x/y/z, rotation, pitch, roll and scale of a child are relative to its parent.
# to_world(point) says where a point of the entity's own space is in the world.
print("rear wheel in the world:", tuple(round(v, 3) for v in wheels[3].to_world()))
car.rotation = 90.0                          # turn the whole car: +Z (ahead) is now +X
print("after turning the car:", tuple(round(v, 3) for v in wheels[3].to_world()))
print("the wheel's own values did not change:", round(wheels[3].world_x, 3))
car.scale = 2.0                              # a parent's scale reaches its children
print("after doubling the car:", tuple(round(v, 3) for v in wheels[3].to_world()))
car.scale = 1.0
```
<!-- /snippet -->

**No cell for a child.** A child is placed by its offset, not by a cell. `pos` and `grid_pos`
(read or assign), `teleport()`, `path_to()`, `follow_path()`, `at()` and `update_visibility()`
raise `RuntimeError` on one. Walk the root; its children go along. Becoming a child drops any
path the entity was following.

<!-- snippet: 531_3d_moving_parts region=grid -->
```python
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
```
<!-- /snippet -->

**Moving between owners.** A root that becomes a child keeps where it stood: its offset from
the new parent is the position it had in the world, the middle of its cell. So set the offset
*after* appending. A child moved back to `vp.entities` is a root again and snaps to the cell
it had before, whatever its offset was.

<!-- snippet: 531_3d_moving_parts region=reparent -->
```python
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
```
<!-- /snippet -->

**Flags are not inherited.** `unlit` belongs to one entity: unlit parts and lit parts can share
a tree. `color` is the same, and each part tints its own model. `Entity3D(viewport=vp)` puts the new entity in `vp.entities`, as `append` does.

<!-- snippet: 531_3d_moving_parts region=flags -->
```python
# unlit is not inherited: a child is lit unless it says otherwise.
body.unlit = True                            # the body shows its colours flat
print("unlit is per entity:", body.unlit, wheels[0].unlit, beam.unlit)

# Entity3D(viewport=vp) attaches the new entity to vp.entities, as append does.
post = mcrfpy.Entity3D(pos=(9, 9), scale=(0.3, 1.5, 0.3), color=(200, 200, 200), viewport=vp)
post.model = box
print("post attached on construction:", post.viewport is vp and post in vp.entities)
```
<!-- /snippet -->

**Walking speed.** `move_speed` is the seconds a one-cell step takes, as on a 2D `Entity`
(default 0.2). 0 is instant: a path completes on the next update, and `is_moving` is False
afterwards. A negative or non-finite value raises `ValueError`.

<!-- snippet: 531_3d_moving_parts region=speed -->
```python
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
```
<!-- /snippet -->

The tree is walked recursively, so a chain of very many levels fails: tens of thousands of
levels work here (50,000 tried), a hundred thousand crash the process (filed as #695). Real objects are a few
levels deep.

---

## 9. Billboards

A `Billboard` is a sprite in 3D: a square quad, `scale` units on a side, centred on `pos`,
showing one cell of a sprite sheet. Add it with `vp.add_billboard(b)`; `remove_billboard`,
`clear_billboards`, `get_billboard(i)` and `billboard_count()` manage the list.

<!-- snippet: 528_3d_billboards region=billboards -->
```python
# A sheet of 16 x 16 pixel sprites; sprite_index counts cells left to right, top to bottom.
sheet = mcrfpy.Texture("assets/kenney_tinydungeon.png", 16, 16)

# The quad is `scale` units square, centred on pos: lift it by half its size to stand
# on the ground. Texels with alpha below 0.5 are not drawn.
knight = mcrfpy.Billboard(texture=sheet, sprite_index=97, pos=(2.0, 0.5, 3.0), scale=1.0)
vp.add_billboard(knight)

# 'camera_y' (the default) turns about the vertical axis only, so it stays upright;
# 'camera' faces the camera fully, tilting as the camera looks down.
torch = mcrfpy.Billboard(texture=sheet, sprite_index=88, pos=(4.0, 0.5, 5.0), facing="camera")
vp.add_billboard(torch)

# 'fixed' does not turn at all: theta (yaw) and phi (tilt) in degrees. Its front faces
# +Z at theta 0, and it is one-sided: from behind it is not drawn.
sign = mcrfpy.Billboard(texture=sheet, sprite_index=82, pos=(5.0, 0.5, 2.5),
                        facing="fixed")
sign.theta = 225                         # face back toward -X, -Z (the camera)
vp.add_billboard(sign)

# opacity fades the sprite over what is behind it.
ghost = mcrfpy.Billboard(texture=sheet, sprite_index=121, pos=(3.5, 0.5, 3.0))
ghost.opacity = 0.5
vp.add_billboard(ghost)

# A different cell later: an animation frame, a changed item.
knight.sprite_index = 98
```
<!-- /snippet -->

- `facing`: `"camera_y"` (default) turns about the vertical axis to face the camera, staying
  upright; `"camera"` faces the camera fully; `"fixed"` uses `theta` and `phi` (degrees) and
  is drawn from the front only.
- `sprite_index` counts the sheet's cells left to right, top to bottom; the sheet's cell
  size is the `Texture`'s sprite size. The quad is square whatever the cell's shape.
- `opacity` (0 to 1) blends the sprite over what is behind it. Texels with alpha below 0.5
  are not drawn at all.
- With no `texture`, a billboard is a white square.

Billboards are drawn in the order they were added, after everything else, without writing
depth, so where two overlap the one added later is in front, whatever their distance. They
are shaded by the light like a flat surface (section 15 has a caveat).

---

## 10. Lighting

There is one directional light and an ambient term. Every vertex colour is multiplied by

```
ambient_color + light_color * max(dot(normal, -light_dir), 0)
```

computed per vertex (Gouraud) for mesh layers, terrain, voxels, entities and billboards.

| Property | Default | Notes |
|---|---|---|
| `light_dir` | `(0.5, -0.7, 0.5)` normalised | the direction the light travels; normalised when set; a zero or non-finite vector raises `ValueError`; not animatable |
| `light_color` | white | animatable |
| `ambient_color` | 0.3 grey (reads as `(77, 77, 77)`) | animatable |

With the defaults, tops are lit and faces toward +X or +Z get only the ambient. Point the
camera from the -X / -Z side, or turn the light.

<!-- snippet: 529_3d_lighting region=lighting -->
```python
# Each vertex colour is multiplied by
#     ambient_color + light_color * max(dot(normal, -light_dir), 0)
# Defaults: light_dir (0.5, -0.7, 0.5) normalised (down, toward +X and +Z), white light,
# 0.3 grey ambient. So tops are lit, and faces toward +X or +Z get only the ambient.

# A low, warm light from the camera's side and a cool ambient:
sunset.light_dir = (1.0, -0.3, 1.0)            # normalised for you
sunset.light_color = (255, 170, 110)
sunset.ambient_color = (40, 50, 90)

# No shading at all: white ambient, black light. Colours draw as they are.
flat.light_color = (0, 0, 0)
flat.ambient_color = (255, 255, 255)

# The colours animate (light_dir does not):
sunset.animate("ambient_color", (90, 90, 120), 3.0)
```
<!-- /snippet -->

There are no shadows, no point or spot lights, and no specular highlights.

---

## 11. The PS1 look

| Property | Default | Effect |
|---|---|---|
| `render_resolution` | `(320, 240)` | the size the 3D image is rendered at, then scaled up to the viewport's `size` with no filtering |
| `enable_vertex_snap` | True | vertices snap to the `render_resolution` pixel grid: the PS1 "wobble" when things move |
| `enable_dither` | True | a 4 x 4 ordered dither before the colour step |
| `enable_affine` | True | has no effect today (section 15) |
| `enable_fog` | True | has no effect today (section 15) |

Colours are always reduced to 5 bits per channel (32 levels), dither or not.

<!-- snippet: 530_3d_ps1_look region=ps1 -->
```python
# The 3D image is rendered at render_resolution and scaled up, unfiltered, to the
# viewport's size: 160 x 120 shown at 480 x 360 gives 3 x 3 screen pixels per texel.
retro.render_resolution = (160, 120)
retro.enable_vertex_snap = True    # vertices snap to the render_resolution pixel grid
retro.enable_dither = True         # 4 x 4 ordered dither before the 5-bit colour step

# A cleaner look: full resolution, no snapping, no dither.
clean.render_resolution = (480, 360)
clean.enable_vertex_snap = False
clean.enable_dither = False
```
<!-- /snippet -->

### Decals and coplanar layers

A thin layer lying on a surface (a decal, a painted band, an eye's iris on a flat face) fights
the surface for the depth test. Under `enable_vertex_snap` a small lift does not fix it: snap
moves each vertex up to half a texel sideways without changing its depth, which tilts each
triangle's depth plane. Two meshes with different triangles get different errors, largest
where the surface is oblique to the camera or `render_resolution` is low, so a lift that clears
the worst angle visibly floats at the best one.

Give the layer a `depth_bias` instead. While that entity's model draws, its depth is pulled
toward the camera by a slope-scaled offset (`glPolygonOffset(b, b)`), which grows with the same
screen-space slope as the snap error. Negative is toward the camera; use -1 for a layer on a
surface and one more step for each layer stacked on that. It is per entity: a child does not
inherit its parent's. The value is ignored by the headless build, which draws nothing.

<!-- source: tests/regression/issue_737_depth_bias_test.py region=layers -->
```python
# An eye on a flat face: the iris lies on the face, the pupil on the iris. Each stacked
# layer is pulled one more step toward the camera. Children do not inherit depth_bias.
face = mcrfpy.Entity3D()
iris = mcrfpy.Entity3D(depth_bias=-1.0)
pupil = mcrfpy.Entity3D(depth_bias=-2.0)
face.children.append(iris)
face.children.append(pupil)
```
<!-- /source -->

---

## 12. Testing 3D

- **Screenshots include 3D**, headless and windowed alike: `automation.screenshot(path)`
  draws the scene at that moment and saves it. No `step()` is needed first.
- **A display is needed** to draw and to make a `Model3D` or a `Texture`, also under
  `--headless`: run under `xvfb-run` on a machine without one. With no display at all,
  `Model3D(...)`, `Model3D.cube(...)`, `Texture(...)` and `automation.screenshot()` raise `RuntimeError`;
  building a `Viewport3D`, terrain, voxel grids, billboards, entities, the navigation grid,
  pathfinding and field of view all work.
- If OpenGL cannot be started when a viewport is first drawn, that draw raises
  `RuntimeError` (as a callback error, so the run fails) instead of drawing nothing.
- `mcrfpy.step(dt)` advances an entity's walk and skeletal animation by `dt`, like timers and
  animations; a screenshot draws the state as it is and advances nothing. A walk of n cells
  takes n * `move_speed` seconds of `step()`.

A complete headless test, from `tests/integration/guide_3d_testing_example_test.py`:

<!-- source: tests/integration/guide_3d_testing_example_test.py region=example -->
```python
import sys

import mcrfpy
from mcrfpy import automation
from _png import read_png        # tests/regression/_png.py: a stdlib-only PNG reader

scene = mcrfpy.Scene("check")
mcrfpy.current_scene = scene
vp = mcrfpy.Viewport3D(pos=(0, 0), size=(160, 120), render_resolution=(160, 120),
                       bg_color=(0, 0, 0))
scene.children.append(vp)
vp.camera_pos = (0.0, 0.0, 5.0)
vp.camera_target = (0.0, 0.0, 0.0)
# Exact colours: no dither, no lighting (white ambient, black light).
vp.enable_dither = False
vp.light_color = (0, 0, 0)
vp.ambient_color = (255, 255, 255)
vp.add_mesh("props", mcrfpy.Model3D.cube(2.0, color=(255, 0, 0)), pos=(0.0, 0.0, 0.0))

# The screenshot draws the scene now, 3D included, headless or not; no step() needed.
automation.screenshot("cube.png")
w, h, channels, pixels = read_png("cube.png")


def pixel(x, y):
    i = (y * w + x) * channels
    return tuple(pixels[i:i + 3])


ok = pixel(80, 60) == (255, 0, 0) and pixel(2, 2) == (0, 0, 0)
print("PASS" if ok else f"FAIL: centre {pixel(80, 60)}, corner {pixel(2, 2)}")
sys.exit(0 if ok else 1)
```
<!-- /source -->

To look at a scene script without writing a test, `--screenshot` draws what the scripts set
up, saves it and exits (status 0 if the file was written; a script that raised fails the run
first):

```bash
xvfb-run -a mcrogueface --headless --exec tests/snippets/520_3d_hello.py --screenshot hello.png
```

---

## 13. Performance

- **Render resolution** is the main cost lever: the fragment work scales with
  `render_resolution`, not with the viewport's display size.
- **Culling.** Entities and billboards outside the view are skipped (a sphere test around
  their position, radius twice their scale). Mesh layers, terrain and voxel layers are not
  culled: all of their triangles are sent every frame, so a large terrain costs the same
  wherever the camera looks. Split big worlds into layers you can `remove_layer` or hide, or
  keep `far_clip` short (clipped triangles are still sent, but cost no fragment work).
- **Voxels.** Use `greedy_meshing` for walls and floors; a change re-meshes and re-uploads
  the whole grid on the next draw (once, however many voxels changed), so prefer several
  small grids to one big one that changes often. An unchanged grid is only drawn: moving it
  with `offset` / `rotation` is free. `vertex_count` (after a draw or `rebuild_mesh()`) shows
  the mesh size, `gpu_upload_count` how often the grid was uploaded, and
  `mcrfpy.get_metrics()` has the totals: `voxel_uploads`, `voxel_upload_bytes`,
  `voxel_buffer_reallocations`, `voxel_grids_drawn`.

---

## 14. Platforms

Desktop (Linux, Windows) is where this guide's behaviour is tested. The web build runs the same
3D code and the same shader source on WebGL 2; snippets 520-533 are compared with the desktop
by the snippet diff (a triage tool, not a gate; 532-533 have not been diffed on web yet), and `run_wasm_tests.py::viewport3d_pixels`
checks one scene's pixels: see `docs/web-parity-matrix.md`.

---

## 15. Limits

Known limits of the current 3D system. Some are bugs to be fixed; they are listed so you are
not surprised.

- **No shadows**, one directional light, no point or spot lights, no specular, no
  per-pixel lighting.
- **`enable_fog = False` and `enable_affine` have no effect.** Fog is always applied, and
  texture mapping is always perspective-correct.
- **`light_dir`, `camera_pos` and `camera_target` are not animatable;** a `VoxelGrid` and a
  `Billboard` have no `animate()`. Drive them from a `Timer`.
- **A deep entity tree crashes:** `children` nest recursively, and a chain of about 100,000
  levels overflows the stack (section 8, "Moving parts"). Filed as #695.
- **An entity always stands 0.5 above its cell's height**, the height of the cell's corner
  sample, not of its middle; on a slope it can float or sink, and a model whose origin is at
  its feet floats by 0.5 (set `world_y`; a grid move resets it).
- **Entities are culled by a sphere of radius `2 * scale_x` around their position,** not by
  their model's size: a model much larger than that, or a long `scale_z`, can disappear while
  part of it is on screen.
- **A Dijkstra distance is a sum of whole hundredths,** each step's cost truncated (as
  libtcod does): fine costs such as 0.015 round down, and a very long path over costs near
  1e6 can overflow the field's 32-bit hundredths.
- **One storey per projection:** the navigation grid holds one floor per column, so a
  building's storeys are walked one at a time (`reference=`), and a path never climbs from one
  to the next.
- **`apply_threshold` does nothing** when the heightmap's size differs from the grid's; it
  does not raise.
- **`screen_to_world` returns None for a hit whose x, y and z are all negative,** and it only
  hits a horizontal plane, not terrain or models.
- **`Model3D.sphere` is drawn inside out** (its triangles face inward): its outline is right,
  but you see its far inside surface, lit from the wrong side.
- **Camera-facing billboards** (`"camera"`) are shaded as if they faced away from the camera.
- **Billboards are not sorted by distance** (section 9) and are always square.
- **Voxel materials** draw opaque whatever their alpha; `sprite_index` on a material is
  stored but voxels are not textured.
- **glTF:** no node transforms. Of materials, only the base colour (`baseColorFactor`,
  `baseColorTexture` as PNG or JPEG through `TEXCOORD_0`, its sampler's wrap) and
  `KHR_materials_unlit` are read; no PBR maps, `alphaMode`, `KHR_texture_transform`, KTX2 or
  WebP (the last three raise, section 6).
- **`hold=` does not step a glTF clip (`anim_clip`):** it steps `animate()` and chain or group
  steps (section 6, "Held poses"). A clip steps when its own keys are authored as `STEP`.
- **A glTF material texture is one sprite cell** (its whole image): cells per material on a
  glTF model come from a `Model3D.texture` atlas, which then covers every material
  (section 8). `from_mesh` materials take any `Texture`.
- **At most 64 bones** in a skinned model, glTF or `from_mesh`; more raise `ValueError`.
- **Mesh instances** cannot be moved or removed one at a time (section 5).
- **Some drawable properties raise `TypeError` on a `Viewport3D`:** `parent`, `bounds`,
  `global_bounds`, `global_position`, `hovered`, and the hover callbacks `on_enter`,
  `on_exit`, `on_move`. `pos`, `size`, `visible`, `z_index`, `opacity` and `on_click` work.
  Put a viewport directly in a scene's children when you need its screen position (it is
  then `vp.x`, `vp.y`), as in section 8.
- **Web build:** unverified for this batch (section 14).

---

## 16. API at a glance

| Class | Main members |
|---|---|
| `Viewport3D` | `camera_pos`, `camera_target`, `fov`, `near_clip`, `far_clip`, `follow()`, `orbit_camera()`, `screen_to_world()`; `bg_color`, `fog_color`, `fog_near`, `fog_far`; `light_dir`, `light_color`, `ambient_color`; `render_resolution`, `enable_vertex_snap`, `enable_dither`; `terrain_stats`; `add_layer()`, `layer()`, `layers`, `remove_layer()`, `add_mesh()`, `clear_meshes()`, `build_terrain()`, `apply_terrain_colors()`; `add_voxel_layer()`, `remove_voxel_layer()`, `voxel_layer_count()`; `entities`; `add_billboard()`, `remove_billboard()`, `clear_billboards()`, `get_billboard()`, `billboard_count()`; navigation: `set_grid_size()`, `grid_size`, `cell_size`, `at()`, `apply_heightmap()`, `apply_threshold()`, `set_slope_cost()`, `place_blocking()`, `project_voxel_to_nav()`, `project_all_voxels_to_nav()`, `clear_voxel_nav_region()`, `find_path()`, `get_dijkstra_map()`, `compute_fov()`, `is_in_fov()` |
| `Entity3D` | `pos`, `teleport()`, `path_to()`, `find_path()`, `follow_path()`, `clear_path()`, `move_speed`, `is_moving`; `children`, `parent`, `to_world()`, `unlit`, `depth_bias`; `world_x`, `world_y`, `world_z`, `world_pos`; `rotation`, `pitch`, `roll`, `scale`, `color`, `visible`, `model`, `sprite_index`, `set_material_cell()`, `material_cell()`, `material_cells`; `anim_clip`, `anim_loop`, `anim_speed`, `anim_paused`, `auto_animate`, `walk_clip`, `idle_clip`, `on_anim_complete`; `set_bone_pose()`, `set_bone_poses()`, `get_bone_pose()`, `clear_bone_pose()`; `update_visibility()`, `at()`; `animate()` |
| `Model3D` | `Model3D(path)`, `cube()`, `plane()`, `sphere()`; `bounds`, `vertex_count`, `triangle_count`, `has_skeleton`, `animation_clips`; `from_mesh()`; `bone_count`, `bone_names`, `bone_parents`, `bone_rest`, `bone_index()`; `texture`, `material_names`, `textures` |
| `VoxelGrid` | `add_material()`, `get_material()`, `set()`, `get()`, `fill*()`, `copy_region()`, `paste_region()`, `save()`, `load()`, `to_bytes()`, `from_bytes()`; `offset`, `rotation`, `pitch`, `roll`, `visible`, `greedy_meshing`, `vertex_count`, `gpu_upload_count`, `rebuild_mesh()` |
| `MeshLayer` | `MeshLayer(name, z_index, viewport)`; `name`, `z_index`, `visible`, `vertex_count`, `mesh_count`, `chunk_size`, `culling`, `chunk_count`, `viewport`; `build_terrain()`, `apply_terrain_colors()`, `add_mesh()`, `mesh()`, `clear_meshes()` |
| `MeshInstance` | `id`, `layer`, `model`, `pos`, `rotation`, `pitch`, `roll`, `scale`, `color`, `visible`; `remove()` |
| `Billboard` | `texture`, `sprite_index`, `pos`, `scale`, `facing`, `theta`, `phi`, `opacity`, `visible` |
| `mcrfpy.keyboard` | `keyboard[key]`, `pressed` |

Full signatures: `docs/API_REFERENCE_DYNAMIC.md`, `help(mcrfpy.Viewport3D)`, and the type
stubs (`stubs/mcrfpy.pyi`).
