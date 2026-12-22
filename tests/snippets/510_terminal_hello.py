# mcrf: objects=[Color,Grid,Scene,TerminalLayer] verified=0.7.0-preview.1 status=ok
# Hello, terminal - a TerminalLayer on a Grid, with the default font atlas
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

# region: hello
# 40 columns by 12 rows. With no texture= the layer uses a shared atlas of
# mcrfpy.default_font at 16 px.
term = mcrfpy.TerminalLayer(grid_size=(40, 12))
term.background = mcrfpy.Color(16, 16, 24)

# A Grid of the same size shows the layer. Give it the layer's texture, so that
# one grid cell is one character cell.
grid = mcrfpy.Grid(grid_size=(40, 12), texture=term.texture, pos=(32, 32), layers=[term])
scene.children.append(grid)

# Program output goes in through write(): text and control sequences.
term.write("Hello, \x1b[1;32mterminal\x1b[0m!\r\n")
term.write(b"\x1b[38;5;208morange\x1b[0m \x1b[4munderlined\x1b[0m \x1b[7minverse\x1b[0m\r\n")

# Game code draws with print(): colours and attributes are arguments.
term.print("HP 12/20", pos=(0, 11), fg="green", bold=True)
term.print("Depth 3", pos=(33, 11), fg=(200, 200, 80))
# endregion
