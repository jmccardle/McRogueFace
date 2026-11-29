# mcrf: objects=[Color,Grid,Scene,TerminalLayer] verified=0.3.7-dev status=ok
# Drawing from Python - a HUD over a program's output
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

term = mcrfpy.TerminalLayer(grid_size=(40, 12))
term.background = mcrfpy.Color(16, 16, 24)
grid = mcrfpy.Grid(grid_size=(40, 12), texture=term.texture, pos=(32, 32), layers=[term])
scene.children.append(grid)

# The program's output: it leaves its cursor after the prompt.
term.write("$ make\r\ncompiling...\r\n$ ")

# region: hud
# Placed drawing: print(pos=), set(), fill_rect() and clear_line() write at
# absolute cells and leave the program's cursor, colours and modes as they were.
term.fill_rect((0, 11), (40, 1), term.texture.index("─"))
term.print(" HP 12/20 ", pos=(2, 11), fg="black", bg="green")
term.print(" Depth 3 ", pos=(28, 11), inverse=True)
term.set((39, 0), term.texture.index("#"))
term[38, 0] = term.texture.index("#")          # the same, as an item assignment

# The program carries on where it was:
term.write("ls\r\n")
# endregion

# region: read
row0 = term.screen_text().split("\n")[0]       # the text of the top row
tile = term.at(39, 0)                           # the tile a cell shows
codepoint, bold, italic = term.texture.glyph(tile)
cursor = term.cursor                            # (x, y); None while scrolled out of view
# endregion
term.print(f"cursor at {cursor}, top-right is {chr(codepoint)!r}", pos=(0, 6), faint=True)
