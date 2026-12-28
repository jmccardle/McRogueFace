# Grid cell sizes, stretching and clean pixels

How a grid decides the size of its cells, how sprites are stretched into them, and which
combinations of sizes and scales give exact pixels. Tested by `tests/unit/grid_cell_sizes_test.py`
and `tests/unit/grid_cell_sizes_window_scale_test.py` (#455; the window scale),
`tests/regression/issue_454_view_texture_cell_size_test.py` (#454) and
`tests/regression/issue_480_stretch_sprites_test.py` (#480). Every code fence below runs as written
in `tests/integration/grid_cell_sizes_guide_recipes_test.py`.

## Two cell sizes: the data's and the view's

A `GridData` calculates; a `GridView` (also spelled `Grid`) draws it. Each has a cell size.

| | Where | Used for |
|---|---|---|
| **Calculation cell size** | `GridData.cell_size` (also `grid.cell_size` on a view, read and written through) | entity pixel `x` / `y` / `pos`, anything the data computes in pixels |
| **Render cell size** | `GridView.render_cell_size` (read-only) | drawing; the view's camera (`center`, `center_camera`), its default size, hit testing (`on_cell_click`, `hovered_cell`), its children's positions |

`GridData.cell_size` follows the data's texture (its sprite size) until you assign one; an assigned
size is kept when the texture changes. With no texture and no size, it reads 1x1 until a view first
draws the grid and assigns `mcrfpy.default_texture` (with a `TextureWarning`).

A view's render cell size is the first of:

1. `view.view_cell_size`, if set;
2. the sprite size of `view.view_texture`, if set;
3. the data's `cell_size`.

A view with neither (every `Grid` you did not give a `view_*` setting) draws at the data's size, so
for one grid with one view there is a single cell size and nothing here changes how you use it.

Entities and layers store **cells** (`cell_pos`, `draw_pos`, layer indices), so a view can draw the
same data at any size without changing it.

## Textures: own, view, data, default

Each layer and entity drawn in a view uses the first texture it finds:

1. its own (`layer.texture`, `entity.texture`);
2. the view's `view_texture`;
3. the data's `texture`;
4. `mcrfpy.default_texture`, assigned to the **data** with a `TextureWarning` the first time a
   view draws a grid that has no texture anywhere.

Assigning any of them restyles everything that inherits from it on the next frame: one
`grid.texture = night` changes the ground, inheriting layers and inheriting entities.

A view whose `view_texture` is a different object from its data's texture warns once
(`TextureWarning`): either the same file was loaded twice (share one `Texture`), or the view
overrides the data's look (intended for a minimap; filter the warning:
`warnings.filterwarnings("ignore", category=mcrfpy.TextureWarning)`).

### Example: a minimap

<!-- recipe: minimap -->
```python
import warnings

biome = mcrfpy.default_texture                      # 16x16 sprites
high_contrast = biome.hsl_shift(0.0, 0.0, 0.25)     # the same sprites, lighter
data = mcrfpy.GridData(grid_size=(80, 50), texture=biome)
main = mcrfpy.GridView(grid=data, pos=(0, 0), size=(640, 480))
warnings.filterwarnings("ignore", category=mcrfpy.TextureWarning)   # intended override
mini = mcrfpy.GridView(grid=data, pos=(660, 0),
                       view_texture=high_contrast, view_cell_size=(4, 4))
# mini is 320x200: every cell drawn as a 4x4 square from high_contrast; the camera,
# clicks and center_camera() on mini work in its 4-pixel cells.
```

## Stretching sprites into cells

Sprites are drawn **stretched to the render cell size**:

- **TileLayer:** each tile fills exactly one cell: the factor is `cell / that layer's texture's
  sprite size`, per layer (#480).
- **Entities:** the factor is `cell / the inherited texture's sprite size`, even for an entity with
  its own texture, so a 16x24 hero on 16x16 tiles stays 1.5 cells tall at any cell size.
  `sprite_offset` is in texture pixels and stretches with the sprite.
- **Texture display bounds (#235):** the factor uses the texture's *sprite* size, not
  `display_size`. A cropped sprite keeps its share of the cell and is drawn at the cell's top-left;
  `display_origin` does not offset it.
- **Children of a view** (Captions, Frames) are not stretched by the cell size; they draw at their
  own size in grid pixels, which `zoom` scales like everything else in the grid (#812), and move
  with the camera.

## Getting exact pixels

Every texture, layer chunk, cached Frame, shader intermediate and screenshot target is drawn with
nearest-neighbour sampling (the render device's default for every texture and render target,
desktop and web; only font glyph pages are smoothed). So **no colour that is not in the source ever appears**: there
is no blur at any factor.

What a factor changes is whether every cell gets the same number of pixels:

| Factor | Where it comes from | Result |
|---|---|---|
| render cell / sprite size | `cell_size`, `view_cell_size`, texture | integer: every sprite pixel becomes an equal block. Non-integer: some rows/columns are one pixel wider than others. Below 1 (a minimap): whole rows and columns are dropped, and 1-px strokes can vanish. |
| `zoom` | the view | the same rules on top. The chunk is drawn at the cell stretch, then scaled by zoom, so two non-integer factors compound. |
| camera rotation | `camera_rotation` | 90/180/270 are exact (a non-square cell turns: 8x16 becomes 16x8 on screen). Other angles stay unblurred but edges are jagged. |
| window scale | `Window.scaling_mode` | `"center"`: 1:1. `"fit"` (default): scaled by the window height / game height (or width), usually non-integer -- size the window to a whole multiple of the game resolution for exact pixels. `"stretch"`: different factors on x and y. |

For clean pixels, keep every factor in the chain a whole number: sprite size → cell size →
`zoom` → window scale. Non-square cells (8x14, 8x16 code-page-437 fonts) are fine anywhere in that
chain. For example, 16-pixel sprites at `zoom` 2 in a game resolution half the window's size: every
sprite pixel is a 4x4 block on screen, and positions in game coordinates (clicks, `on_cell_click`,
`automation.click`) still count 32 per cell.

<!-- recipe: clean_chain -->
```python
w = mcrfpy.window
w.scaling_mode = "fit"
w.game_resolution = (w.resolution[0] // 2, w.resolution[1] // 2)   # window scale x2
grid = mcrfpy.Grid(grid_size=(16, 12), texture=mcrfpy.default_texture,
                   pos=(0, 0), size=(512, 384))
grid.zoom = 2                  # 16-px sprites -> 32 game pixels -> 64 window pixels
```

A non-integer factor anywhere (a `zoom` of 1.5, a window that is 2.56 times the game resolution)
is legal: cells come out a pixel wider or taller here and there (20 and 21 pixels for 8-pixel
cells at 2.56), and still no colour is blended.

## Changing the cell size of a live grid

Allowed, not guarded: assigning a texture with a different sprite size (when `cell_size` was never
assigned), or a new `cell_size`, moves the camera and resizes a view that is still at its default
size, so the same cells stay in view. A change that would put the camera out of range raises
`ValueError` and changes nothing (#558). The usual path is one cell size per grid; a view that
needs another draws with `view_cell_size`.
