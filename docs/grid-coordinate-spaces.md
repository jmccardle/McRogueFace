# Grid Coordinate Spaces & the Overlay Pattern

Clarifies which coordinate space `UIDrawable` children are positioned in depending on
their parent, and how to build screen-space UI (HUDs, dialogs) that sits on top of a
panning/zooming `Grid`. See issue #360.

## The short version

- **`Frame.children`** are positioned **frame-local**: relative to the Frame's
  top-left corner, in its local space, so they turn with the Frame's `rotation`
  about its `origin` (#812). A `Frame` has no camera and cannot pan its content, so
  an unrotated Frame's local space is screen space moved by its position.
- **`Grid.children`** are positioned in the grid's **pixel-world coordinates** — the
  same origin as `Entity` positions — **not** in the grid widget's on-screen pixels.
  They pan and zoom with the grid's camera (`grid.center`, `grid.zoom`), exactly like
  entities and tiles do. Grid contents are **pixel-scaled** (#812): a child's size is in
  grid pixels, and `zoom` makes those pixels larger, so a 32x32 `Frame` child is 64x64 on
  screen at `zoom` 2, as an entity's sprite is. Its hit area and `global_bounds` agree.

This is not an inconsistency to "fix": a `Frame` genuinely has no notion of a camera,
so there is no other coordinate space its children could reasonably use. A `Grid`
does have a camera, and its children are deliberately anchored to grid content (the
world), not to the viewport. Entities are positioned by cell; grid-world pixel
coordinates share that same origin, so a `Grid` child can be placed precisely next to
an entity (using `entity.pos`, itself documented as "pixel position relative to
grid") and will continue to track that entity's neighborhood as the camera moves.

The use case for `Grid.children` is **diegetic** UI: speech bubbles, damage numbers,
range indicators, path markers — things that belong to a place or an entity in the
world and should move/zoom with it.

```python
# A speech bubble anchored near an entity, in grid-world pixels.
# entity.pos is already "pixel position relative to grid" -- the same origin
# Grid.children use.
bubble = mcrfpy.Caption(text="Hello!", pos=(entity.pos.x, entity.pos.y - 20))
grid.children.append(bubble)
```

If you instead want UI that floats over the grid at a fixed screen position
regardless of where the camera is pointed — a health bar HUD, an inventory panel, a
modal dialog — **`Grid.children` is the wrong tool**, because those children would
pan and zoom right along with everything else and drift off screen.

Between the two: a label that follows a place in the world but keeps its on-screen size
at any `zoom` (a name tag that must stay legible). Make it a child of the overlay Frame
below, and set its `pos` to `overlay.to_local(marker.to_global((0, 0)))` whenever the
camera moves, where `marker` is a `Grid` child at the place it follows: `to_global`
takes the camera and zoom into account, and the label is not scaled.

## The overlay pattern

Put a `Frame` as a **sibling** of the `Grid` (not a child of it), sized and
positioned to match the `Grid`, and draw your screen-space UI as children of that
Frame instead. Give the overlay Frame a later `z_index` (or simply append it after
the Grid) so it draws on top.

```
Scene (or a container Frame)
├── Grid                      # pan, zoom, entities, diegetic children
│   ├── entities: positioned by cell
│   └── children: positioned in grid-world pixels (pan/zoom with camera)
└── Frame (overlay)           # same pos/size as the Grid, drawn after it
    └── children: positioned in frame-local coordinates (screen space)
```

```python
import mcrfpy

scene = mcrfpy.Scene("game")
ui = scene.children

grid = mcrfpy.Grid(grid_size=(40, 30), pos=(0, 0), size=(640, 480))
ui.append(grid)

# Diegetic marker: lives in the grid's world, pans/zooms with the camera.
marker = mcrfpy.Caption(text="!", pos=(160, 96))
grid.children.append(marker)

# Screen-space HUD: same pos/size as the grid, but its own children are
# frame-local, so they stay put no matter how grid.center/grid.zoom change.
overlay = mcrfpy.Frame(pos=(0, 0), size=(640, 480))
overlay.fill_color = mcrfpy.Color(0, 0, 0, 0)  # transparent container
ui.append(overlay)  # appended after grid -> draws on top

health_bar = mcrfpy.Frame(pos=(10, 10), size=(200, 20))
health_bar.fill_color = mcrfpy.Color(200, 40, 40)
overlay.children.append(health_bar)
```

Panning or zooming `grid` (`grid.center = ...`, `grid.zoom = ...`) moves `marker`
along with the world; `health_bar` never moves, because it belongs to `overlay`, not
to `grid`.

## Layer offsets (#701)

Every layer of a grid shares the grid's origin unless it has an **offset**: `layer.offset` is a
`Vector` in **grid cells**, fractions allowed, default `(0, 0)`, on `ColorLayer`, `TileLayer` and
`TerminalLayer`. The layer's cell `(x, y)` is drawn at grid cell `(x + offset.x, y + offset.y)`,
so it pans, zooms and turns with the camera like the rest of the grid, and at `zoom` 2 an offset
of `0.5` is half a cell, whatever the cell size in pixels.

The offset is a **drawing** property:

- `layer.at()`, `layer.set()`, `layer[x, y]`, `fill_rect`, `edit()` and the other data methods
  stay in the layer's own cells;
- `GridPoint` data (`grid.at(x, y)`: walkable, transparent, the layer values by name), FOV,
  pathfinding, the perspective overlay and the grid's `on_cell_click` / `on_cell_enter` stay on
  the grid's cells;
- a cell drawn outside the grid's `grid_size` is drawn if it is in view, as an entity outside
  the grid is; a layer keeps its own size.

Changing the offset recomposites the grid and repaints no cached chunk, so it is cheap to change
every frame. It animates like any `Vector` property:

```python
import mcrfpy

grid = mcrfpy.Grid(grid_size=(20, 15), pos=(0, 0), size=(320, 240),
                   texture=mcrfpy.default_texture)
clouds = mcrfpy.ColorLayer(z_index=1, name="clouds")
grid.add_layer(clouds)
clouds.fill_rect((2, 2), (4, 2), mcrfpy.Color(255, 255, 255, 96))

clouds.offset = (0.5, 0.25)                      # half a cell right, a quarter down
clouds.animate("offset", (3, 0), 2.0, delta=True)  # drift three cells right over 2 s
```

A `TerminalLayer` mapped from a pointer position by your own code (the `to_cell()` helper in
[terminal.md](terminal.md)) subtracts the offset: `x - term.offset.x`, `y - term.offset.y`.

## See also

- `Grid.children` / `Frame.children` docstrings (`mcrfpy.Grid.children.__doc__`,
  `mcrfpy.Frame.children.__doc__`) for the API-level statement of this contract.
- `Entity.draw_pos` / `Entity.cell_pos` for the cell-vs-pixel distinction on the
  entity side of the same coordinate system.

## Integer (cell) positions and non-finite numbers (#540)

**Cells.** Methods that take a cell (`grid.at(...)`, `layer.set(...)`, `fill_rect`, `compute_fov`,
`HeightMap.add(pos=...)`, `BSP(pos=...)`, `Entity.path_to`, pathfinding endpoints, ...) and the
entity cell properties (`Entity(grid_pos=...)`, `cell_pos`, `cell_x`, `cell_y`) accept a tuple,
list, `Vector`, any two-item sequence of numbers, or two separate numbers. Fractional components
are **floored** (toward negative infinity, not truncated), whatever the input shape:
`(2.7, 3.2)` and `Vector(2.7, 3.2)` are cell `(2, 3)`, and `Vector(-0.5, 1)` is cell `(-1, 1)`,
which then fails the caller's own bounds check like any other out-of-range cell. An entity's
fractional tile position (`draw_pos`) is floored to its cell the same way. Where an argument is a
size rather than a position the same rule applies, so `size=(2.5, 2)` means `(2, 2)`. A value
outside the range of a C `int` after flooring raises `OverflowError`. `bytes`, `bytearray`,
`memoryview`, `range` and `str` are not positions (`TypeError`). Not covered by the floor rule:
integer arguments that are not positions (counts, indices, `tile_size`, `sight_radius`, ...), which
keep their own rules.

**Positions, sizes and float properties.** `nan` and `inf` raise `ValueError`, and a finite value
beyond the range of a C `float` raises `OverflowError`, when set on any `Frame`, `Caption`,
`Sprite`, `Grid`, `Entity`, `Arc`, `Line` or `Circle` (and `Viewport3D` x/y/w/h) through a
constructor argument, a property (`pos`, `size`, `x`, `y`, `w`, `h`, `center`, `origin`, `rotation`,
`opacity`, margins, `scale`, `radius`, `thickness`, `zoom`, `grid_pos`, `grid_size`, ...),
`move()` / `resize()` (including a `move` whose result leaves float range), or an animation target
(`frame.animate("x", float("inf"), 1)`); `Scene.pos` and `default_transition_duration` follow the
same rule. Animation durations must be finite and not negative. `Grid.zoom` must be greater than
0. `HeightMap.add_hill` / `dig_hill` / `dig_bezier`, `get_dijkstra_map` / `find_path`
(`diagonal_cost`) and `apply_ranges` bounds reject non-finite or out-of-range values too.

Not covered: `Vector(...)` itself (a math type that may hold `inf`; it is rejected where it is
stored), `Grid(center_x=nan, center_y=nan)` (nan is the "default camera" sentinel; infinity is
rejected), `Sound` / `Music` volume and pitch, shader uniforms, 3D camera and entity floats, and
the other float parameters of `HeightMap` methods.
