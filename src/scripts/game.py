"""McRogueFace's default scripts/game.py: a welcome screen.

The engine runs scripts/game.py when it is started with no script. This one only says
hello and where to go next. Replace it with your own game, or run yours directly:

    mcrogueface path/to/my_game.py

It uses only the assets that ship with the engine (the default font and texture).
"""
import sys

import mcrfpy

WIDTH, HEIGHT = 1024, 768
SCALE = 4
TEXT = (230, 230, 230)
DIM = (150, 150, 170)
ACCENT = (240, 190, 90)

font = mcrfpy.Font("assets/McRogueFaceMono-Regular.ttf")
texture = mcrfpy.Texture("assets/kenney_tinydungeon.png", 16, 16)

scene = mcrfpy.Scene("welcome")
ui = scene.children
ui.append(mcrfpy.Frame(pos=(0, 0), size=(WIDTH, HEIGHT), fill_color=(24, 22, 34)))


def text(s, y, size, color):
    caption = mcrfpy.Caption(text=s, font=font, font_size=size, fill_color=color)
    caption.pos = ((WIDTH - caption.w) / 2, y)
    ui.append(caption)


text("McRogueFace", 90, 64, ACCENT)
text("version %s" % mcrfpy.__version__, 175, 20, DIM)

# A small cast from the default texture (Kenney Tiny Dungeon).
cast = (84, 85, 86, 87, 88, 108, 109, 110, 111)
step = 16 * SCALE + 12
left = (WIDTH - (len(cast) * step - 12)) / 2
for i, index in enumerate(cast):
    ui.append(mcrfpy.Sprite(pos=(left + i * step, 250), texture=texture,
                            sprite_index=index, scale=SCALE))

lines = (
    ("This is the engine's default scripts/game.py.", TEXT),
    ("", TEXT),
    ("Run your own game:", ACCENT),
    ("mcrogueface path/to/game.py", TEXT),
    ("", TEXT),
    ("Start a game project (scripts, assets, packaging):", ACCENT),
    ("mcrogueface -m mcrf_project init my-game", TEXT),
    ("", TEXT),
    ("Tutorials and API reference:", ACCENT),
    ("https://mcrogueface.github.io/", TEXT),
)
for i, (line, color) in enumerate(lines):
    if line:
        text(line, 370 + i * 30, 20, color)

# A web page has no window to close: the hint and the key are for desktop builds.
if sys.platform != "emscripten":
    text("Press Esc to quit", HEIGHT - 60, 16, DIM)

    def on_key(key, state):
        if key == mcrfpy.Key.ESCAPE and state == mcrfpy.InputState.PRESSED:
            mcrfpy.exit()

    scene.on_key = on_key

mcrfpy.current_scene = scene
