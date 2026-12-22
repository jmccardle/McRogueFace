# mcrf: objects=[Caption,Color,Grid,InputState,Key,MouseButton,Scene,TerminalLayer] verified=0.7.0-preview.1 status=ok
# Mouse - wheel scrolling, forwarding to the program, and selecting text
import mcrfpy

scene = mcrfpy.Scene("demo")
mcrfpy.current_scene = scene

term = mcrfpy.TerminalLayer(grid_size=(48, 10), on_output=lambda data: None)
term.background = mcrfpy.Color(16, 16, 24)
grid = mcrfpy.Grid(grid_size=(48, 10), texture=term.texture, pos=(32, 32), layers=[term])
scene.children.append(grid)
status = mcrfpy.Caption(text="drag to select, wheel to scroll", pos=(32, 260))
scene.children.append(status)

for i in range(40):
    term.write(f"\r\nline {i}: the quick brown fox")

# region: mouse
def to_cell(pos):
    """Pixel position from a Grid mouse callback -> terminal cell, with fractions.
    Follows the grid's position (also inside a Frame), its zoom and its camera."""
    origin = grid.global_position
    x = (pos.x - origin.x - grid.w / 2) / grid.zoom + grid.center.x
    y = (pos.y - origin.y - grid.h / 2) / grid.zoom + grid.center.y
    return (x / term.texture.sprite_width, y / term.texture.sprite_height)


def on_scroll(pos, delta):
    if term.mouse_tracking:                        # the program asked for the mouse
        term.scroll(to_cell(pos), delta)
    elif delta.y and term.alt_screen and term.alternate_scroll:
        term.key(mcrfpy.Key.UP if delta.y > 0 else mcrfpy.Key.DOWN)
    elif delta.y:                                  # scroll the history
        term.scroll_history(3 if delta.y > 0 else -3)
    return True   # handled: the wheel goes no further


def on_click(pos, button, state):
    # Buttons: reported to the program if it asked, otherwise a left drag selects.
    term.mouse(to_cell(pos), button, state)
    return True   # handled: the press captures the mouse, so the drag's release comes here


def on_move(pos):
    term.mouse(to_cell(pos))


grid.on_scroll = on_scroll
grid.on_click = on_click
grid.on_move = on_move
# endregion

# region: select
def on_select(text):
    # The engine does not write the system clipboard: hand the text to your own code.
    status.text = f"selected: {text!r}"


term.on_select = on_select
# endregion

# What a player's wheel and drag do, sent by hand so that the scene shows something:
term.scroll_history(5)
term.mouse((0, 2), mcrfpy.MouseButton.LEFT, mcrfpy.InputState.PRESSED, mods="")
term.mouse((14, 2), mods="")
term.mouse((14, 2), mcrfpy.MouseButton.LEFT, mcrfpy.InputState.RELEASED, mods="")
