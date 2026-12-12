"""McRogueFace's default scripts/game.py: the cookbook launcher.

The engine runs scripts/game.py when it is started with no script. This one opens a menu of
recipes and demos (scripts/cookbook/); each is a script you can read, run and change.
Replace this file with your own game, or run yours directly:

    mcrogueface path/to/my_game.py

It uses only the assets that ship with the engine.
"""
from cookbook import launcher

launcher.main()
