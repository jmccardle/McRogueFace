# 2D / 3D API parity matrix

The 3D API (`Viewport3D`, `Entity3D`, mesh/voxel/billboard layers) is meant to read as the
2D API (`Grid`, `Entity`, tile/colour layers) plus one axis. This page is the living record
of where that holds, where it does not yet, and where it deliberately does not.

**The rule.** A 2D cell `(x, y)` is the 3D cell `(x, z)`; `y` is up in 3D. Where the 2D API
already has a name, signature, default, error message and behaviour for an idea, the 3D API
uses the same ones. A difference is allowed only where the third axis genuinely changes the
problem, and the reason is written in this file. The 2D grid API is frozen for 1.0; the 3D
API is experimental and is the side that moves.

Consult this page before adding a 3D binding (copy the 2D shape) and before assuming a 2D
habit works in 3D. When you close a gap or add a divergence, update the row and its test.

Status words: **same** (one contract, gated by a shared test), **same shape** (same names,
content differs for a stated reason), **diverges** (deliberate, reason given),
**gap** (should be the same and is not yet; issue cited), **3D only** / **2D only**
(no counterpart makes sense).

## Coordinates and units

| Idea | 2D | 3D | Status | Why / test |
|---|---|---|---|---|
| Logical cell | `(x, y)`, y down the screen | `(x, z)` on the nav grid, y up | same | the nav grid is a 2D grid; every cell-taking call reads `(x, z)` as 2D reads `(x, y)` |
| Render space | pixels from the grid's top-left | world units; cell `(x, z)` spans `(x, z) * cell_size` to `(x+1, z+1) * cell_size` | diverges | pixels have no meaning under perspective; convert only where you draw |
| Angles | degrees (`rotation`, `camera_rotation`) | degrees (`rotation`, `pitch`, `roll`, `fov`, `orbit_camera`, `Billboard.theta/phi`, mesh and voxel rotation) | same | `tests/regression/issue_642_646_657_camera_test.py` (#657) |
| Yaw | `rotation` clockwise on screen | `rotation`: 0 faces +Z, positive turns toward +X | same shape | "clockwise" needs a viewing direction; from above, +Z toward +X is the 3D reading |

## World and view

| Idea | 2D | 3D | Status | Why / issue |
|---|---|---|---|---|
| World / view split | one `GridData`, many `GridView`s | `Viewport3D` owns nav grid, layers and entities | gap | #661 (design: a `World3D`, or the 3D world is a `GridData` plus height) |
| View is a drawable | `Grid` has `parent`, `bounds`, `global_bounds`, hover callbacks | `Viewport3D` has the same members | same | `tests/regression/issue_633_viewport3d_drawable_members_test.py` sweeps every drawable type |
| Child transform | a drawable's `children` take its placement: `Frame.children` its `pos`, `origin` and `rotation`; `Grid.children` its camera, `camera_rotation` and `zoom` (pixel-scaled), on every draw path | `Entity3D.children` take the parent's position, rotation and scale | same | #812: before 0.7.0 a rotated 2D Frame's children stayed upright unless it drew through a texture. To keep a 2D child upright, make it a sibling. `tests/regression/issue_812_children_turn_test.py`, `issue_812_grid_zoom_children_test.py` |
| Cell query | `grid.at(x, y) -> GridPoint` | `vp.at(x, z) -> VoxelPoint` | same shape | both have `walkable`, `transparent`, `entities`, `grid_pos`; `VoxelPoint` adds `height`, `cost` (3D inputs); `GridPoint` adds layer attributes (cell-shaped layers are 2D only) |
| Entity's view of a cell | `Entity.at() -> GridPoint` | `Entity3D.at() -> dict` (`visible`, `discovered`) | gap | part of perspective, see #661 |

## Entities

| Idea | 2D `Entity` | 3D `Entity3D` | Status | Why / issue |
|---|---|---|---|---|
| Collection | `grid.entities`: full list protocol | `vp.entities`, `Entity3D.children`: the same protocol, messages and move semantics | same | `tests/unit/entity_collection_parity_test.py` runs one body against all three (#658) |
| Logical cell | `grid_pos` (teleports on write) | `grid_pos` and `pos` (a write starts a walk); `teleport()` snaps | **gap** | #660: same name, different contract. Decide first |
| Drawn position | `draw_pos` (fractional cells, animatable) | none | gap | #660 |
| Render-space position | `pos`, `x`, `y` (pixels) | `world_pos` (read), `world_x/y/z` (write) | gap | #660: `pos = (x, y, z)` in world units |
| Height | none | y from the terrain under the cell | 3D only | the reason #660 needs a height rule; see also #639 |
| Engine-driven walk | behaviours; or animate `draw_pos` yourself | `follow_path(path, append=False)`, `clear_path()`, `is_moving` | gap (reverse) | #665: a walk verb on `Entity`; #660 decides its shape |
| `move_speed` | seconds per behaviour move | seconds per one-cell step | same meaning | #634. Domain differs (2D allows 0 and negatives): #669 |
| Clock | Animations and `grid.step()` on the simulation clock | walks and skeletal animation on the simulation clock; a draw or screenshot advances nothing | same | `tests/regression/issue_634_entity3d_sim_clock_test.py` |
| Path | `path_to(x, y) -> list`, `find_path(target, ...) -> AStarPath` | `path_to(x, z) -> list`, `find_path(target, ...) -> AStarPath` | same | `tests/unit/nav_parity_2d_3d_test.py` (#659) |
| Rotation, scale | none | `rotation`, `pitch`, `roll`, `scale`, `scale_x/y/z` | gap (reverse) | #665: `Entity.rotation`, `scale`; pitch, roll, `scale_z` are 3D only |
| Hierarchy | none | `children`, `parent`, `to_world()` | gap (reverse) | #665 |
| Look | `texture`, `sprite_index`, `shader`, uniforms, `opacity` | `model`, `color`, `unlit`, `visible` | diverges | a sprite is not a mesh. `opacity` should still exist on both; `Entity3D.sprite_index` is stored but never drawn (#664) |
| Clips | animate a `sprite_index` list | `anim_clip`, `idle_clip`, `walk_clip`, `auto_animate`, `on_anim_complete` | gap (reverse) | #665 |
| Turn system | `grid.step()`, `turn_order`, `set_behavior`, `labels`, `step` trigger | none | gap | cell logic with no 3D content; free under #661 option B, so not filed separately |
| Perspective | `sight_radius`, perspective masks, fog-of-war layers | `update_visibility()` only | gap | #661, #434 |

## Navigation

| Idea | 2D (`GridData`) | 3D (`Viewport3D`) | Status | Why / test |
|---|---|---|---|---|
| `find_path` | `(start, end, diagonal_cost=1.41, collide=None, heuristic=None, weight=1.0) -> AStarPath \| None` | same, without `collide` | same shape | `collide` names an entity label and `Entity3D` has no labels yet: the parameter is absent, not ignored. `nav_parity_2d_3d_test.py` |
| `get_dijkstra_map` | `-> DijkstraMap` | same type, without `collide` | same shape | same test; both sides implement `src/NavSource.h`. Its queries (`distance`, `path_from`, `step_from`, `is_exact`, `descent_step`) take an `Entity` / `Entity3D` as the position; an `Entity3D` under `find_path`'s rules (in the map's viewport, not a child). Cost-0 cells are impassable to the greedy steps beyond the field too |
| `compute_fov` / `is_in_fov` | `(pos, radius=0, light_walls=True, algorithm=FOV.BASIC) -> None` | same | same | same test, every algorithm and `light_walls` value |
| Step cost | always 1 | `VoxelPoint.cost` (slope, voxel material); 0 is impassable | 3D only | height and material are extra inputs to the same call (#636). A cost is 0 or within [0.01, 1e6] (ValueError at every setter); costs below 1 keep A* and radius-limited Dijkstra exact (estimates scaled by the cheapest cost, #670). `issue_670_nav_cost_bounds_test.py` |
| Voxel projection | none | `project_voxel_to_nav` / `project_all_voxels_to_nav` (floor: the highest standing voxel at or below `reference`; opacity judged at eye level: above a walkable column's own floor, else the lowest neighbouring floor) | 3D only | a volume has to be flattened to cells; `tests/regression/issue_637_voxel_floor_fov_test.py`; a roof or an upper storey: `reference=` picks the storey, one per projection (#670, `issue_670_voxel_floor_storey_test.py`) |
| `entities_in_radius` | yes | none | gap | #661 |

## Layers

| Idea | 2D | 3D | Status | Why / issue |
|---|---|---|---|---|
| A layer is an object you hold | `TileLayer`, `ColorLayer` | `MeshLayer` | same | `tests/regression/issue_645_meshlayer_object_test.py` |
| Attach / find / list / detach | `add_layer(obj)`, `layer(name)`, `layers`, `remove_layer(name_or_layer)` | the same four on `Viewport3D` | same | #645. 3D also keeps `add_layer(name, z_index)` (an explicit `z_index` moves an existing layer of that name) and name-taking `add_mesh` / `build_terrain` / `clear_meshes`: gap, #664 asks whether to delete them (2D removed its string form) |
| Detached layer | keeps working; `layer.grid` is None | keeps working; `layer.viewport` is None | same | #645 |
| Contents | one value per cell: `fill`, `set((x, y), v)` | world-space geometry: terrain, `add_mesh(...) -> MeshInstance` | diverges | 3D geometry is not cell-shaped; nothing cell-like is invented for it |
| Items in a layer | a cell value | `MeshInstance`: `pos`, `rotation`, `scale`, `color`, `visible`, `remove()`, stable `id` | 3D only | #620 |
| `z_index` | paint order | accepted; opaque geometry is ordered by the depth buffer | **gap** | #664: define it (transparent pass order) or drop it. Default also differs (2D -1, 3D 0) |
| Voxel grids, billboards | n/a | separate lists and method families | gap | #664: one `layers` list, or billboards as entities; #671 |

## Camera and input

| Idea | 2D | 3D | Status | Why / issue |
|---|---|---|---|---|
| Camera model | orthographic: `center`, `zoom`, `camera_rotation` in map pixels | perspective: `camera_pos`, `camera_target`, `fov` in world units | **diverges** | two models, not one (akb brief 344): a shared camera object would only share a name |
| Animating the camera | every field | `fov`, clip planes, fog, colours; not `camera_pos` / `camera_target` | gap | #662 (needs a 3-vector animation value) |
| Follow | re-animate `center` | `follow(entity, distance, height, smoothing)`, one-shot per call | gap | #662: one persistent follow on both |
| Point at a cell | `center_camera((x, y))` | none | gap | #662 |
| Bounds | none | none | gap (both) | #662 (`camera_bounds`, `view_rect`) |
| Orbit | n/a | `orbit_camera(angle, distance, height)` around `camera_target` | 3D only | #657 |
| Screen to world | callbacks only | `screen_to_world(x, y, y_plane)` | gap (both) | #662: `screen_to_cell` / `cell_to_screen` on both, `world_to_screen` in 3D |
| Cell callbacks | `on_cell_click`, `on_cell_enter`, `on_cell_exit`, `hovered_cell` | none | gap | #663. The names carry over; the pick does not: a 2D point is one cell, a 3D ray can hit terrain, an entity, a voxel or sky, so 3D needs a stated pick rule |
| Diegetic UI | `Grid.children` in world space (scaled by `zoom`, #812) | none | gap | needs `world_to_screen` (#662) and a depth rule |

## 3D only, with no 2D reading

Lighting (`light_dir`, `light_color`, `ambient_color`), fog, `render_resolution`, vertex snap
and dithering, `Model3D`, skeletal animation, `VoxelGrid`, `HeightMap` terrain, `unlit`.

## Tracking

Epic: #666. Design decisions that change what the remaining gaps cost, in order: #660 (names),
#661 (world shape), then #662, #663, #664, #665.
