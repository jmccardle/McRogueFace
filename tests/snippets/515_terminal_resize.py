# mcrf: objects=[Color,Grid,Scene,TerminalLayer] verified=0.7.0-preview.1 status=ok
# Resizing - detach the layer, resize it, attach it to a Grid of the new size
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

term = mcrfpy.TerminalLayer(grid_size=(40, 6))
term.background = mcrfpy.Color(16, 16, 24)
grid = mcrfpy.Grid(grid_size=(40, 6), texture=term.texture, pos=(32, 32), layers=[term])
scene.children.append(grid)
term.write("A long line of output that will be wrapped when the terminal gets narrower.\r\n$ ")

# region: resize
def resize_terminal(term, old_grid, cols, rows):
    """Give `term` a new size. A grid's size is fixed, so the layer moves to a new Grid."""
    term.grid = None                               # detach: an attached layer is never resized
    term.resize(cols, rows)                        # the screen and the scrollback reflow
    new_grid = mcrfpy.Grid(grid_size=(cols, rows), texture=term.texture,
                           pos=old_grid.pos, layers=[term])
    parent = old_grid.parent                       # a Scene, or a Frame
    parent.children.remove(old_grid)
    parent.children.append(new_grid)
    return new_grid


grid = resize_terminal(term, grid, 24, 10)
# For a hosted program, also tell the PTY (TIOCSWINSZ), so that it redraws.
# endregion
