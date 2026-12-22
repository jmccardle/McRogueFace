# mcrf: objects=[Color,Grid,Scene,TerminalLayer,Texture] verified=0.7.0-preview.1 status=ok
# Font atlas - Texture.from_font builds the tiles a TerminalLayer draws
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

# region: atlas
# Rasterise the glyphs once. Ranges are inclusive (first, last) pairs inside a
# list; single characters are given one by one.
atlas = mcrfpy.Texture.from_font(
    mcrfpy.default_font, 24,
    codepoints=[(0x20, 0x7E), (0xA0, 0xFF), (0x2500, 0x259F), *"←↑→↓♥"])

# The cell comes from the font: every character is one tile of this size.
cell = (atlas.sprite_width, atlas.sprite_height)

# Check coverage before you ship. missing: requested codepoints the font does not
# have (this font lacks U+00AD, the soft hyphen). clipped: glyphs cut off by the cell.
missing = [f"U+{cp:04X}" for cp in atlas.missing]
clipped = [f"U+{cp:04X}" for cp in atlas.clipped]
# endregion

# region: use
term = mcrfpy.TerminalLayer(texture=atlas, grid_size=(32, 8))
term.background = mcrfpy.Color(16, 16, 24)
# The grid takes its cell size from the same atlas.
grid = mcrfpy.Grid(grid_size=(32, 8), texture=atlas, pos=(32, 32), layers=[term])
scene.children.append(grid)

term.write("┌──────────────┐\r\n│ café ← ↑ → ↓ │\r\n└──────────────┘\r\n")
term.print(f"cell {cell[0]}x{cell[1]} px", pos=(0, 4))
term.print(f"missing {missing}", pos=(0, 5))
term.print(f"clipped {clipped}", pos=(0, 6))
# A codepoint the atlas does not hold draws the box tile:
term.print("no tile for these: Ω ∑", pos=(0, 7))
# endregion
