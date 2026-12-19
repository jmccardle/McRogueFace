#!/usr/bin/env python3
"""Native Widgets Demo - the engine's own Panel, TextInput, TextArea, TreeView and Button

Interactive controls:
    Console: type a command (help, roll, clear) and press Enter
    Inventory: click a row to select it, Enter or right click to use it, the box to equip
    Script: edit Python, Ctrl+Enter checks it
    Panels: drag a title bar to move, right click it to fold, the toolbar buttons have tooltips
    ESC: Exit demo (run by the cookbook launcher, Esc is its own: back to the menu)

Unlike the other Widget Library demos, nothing here is built from Frames in Python: these are
the engine's widgets (docs/widgets.md). Their colours come from mcrfpy.theme.
"""
import random
import sys

import mcrfpy

SCRIPT = '''def heal(hero, amount):
    """Restore hit points, up to the maximum."""
    hero.hp = min(hero.hp + amount, hero.max_hp)
    return hero.hp
'''

WARM = {"title_bg_focused": (120, 70, 30, 235), "panel_outline_focused": (230, 160, 80, 255),
        "accent": (230, 160, 80, 255), "selection_bg": (120, 80, 40, 255)}


class NativeWidgetsDemo:
    def __init__(self):
        self.scene = mcrfpy.Scene("native_widgets_demo")
        self.ui = self.scene.children
        self.rolls = random.Random(7)
        self.saved_theme = None
        self.setup()

    def setup(self):
        self.ui.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=(18, 20, 28)))
        title = mcrfpy.Caption(text="Native Widgets", pos=(20, 14), font_size=24,
                               fill_color=(235, 235, 235))
        self.ui.append(title)

        # Console: a log and a command line; a click on the panel types into the command line.
        self.console = mcrfpy.Panel(pos=(20, 60), size=(600, 320), title="Console",
                                    closable=False)
        body = self.console.content
        self.log = mcrfpy.TextArea(log=True, pos=(4, 4), size=(590, body.h - 44), parent=body)
        self.command = mcrfpy.TextInput(pos=(4, body.h - 36), size=(590, 30), parent=body,
                                        placeholder="type help and press Enter", history=20,
                                        on_submit=self.run_command)
        self.console.focus_target = self.command
        self.ui.append(self.console)

        # Inventory: a tree with a lazy chest and check boxes.
        self.inventory = mcrfpy.Panel(pos=(640, 60), size=(364, 320), title="Inventory",
                                      closable=False)
        self.sword = mcrfpy.TreeNode("Sword", detail="1d8", checked=True)
        self.potion = mcrfpy.TreeNode("Potion", detail="x3", checked=False)
        self.chest = mcrfpy.TreeNode("Chest", detail="locked", lazy=True)
        self.bag = mcrfpy.TreeNode("Bag", children=[self.sword, self.potion])
        self.tree = mcrfpy.TreeView(pos=(4, 4), size=(354, self.inventory.content.h - 8),
                                    root=mcrfpy.TreeNode(children=[self.bag, self.chest]),
                                    on_activate=self.use, on_expand=self.open_chest,
                                    on_check=self.equip, parent=self.inventory.content)
        self.tree.expand(self.bag)
        self.inventory.focus_target = self.tree
        self.ui.append(self.inventory)

        # Script: a Python editor; Ctrl+Enter compiles it.
        self.script = mcrfpy.Panel(pos=(20, 400), size=(600, 300), title="Script (Ctrl+Enter checks)",
                                   closable=False)
        self.editor = mcrfpy.TextArea(pos=(4, 4), size=(590, self.script.content.h - 8),
                                      syntax="python", text=SCRIPT, on_submit=self.check_script,
                                      parent=self.script.content)
        self.script.focus_target = self.editor
        self.ui.append(self.script)

        # Toolbar: toggle buttons with tooltips.
        self.tools = mcrfpy.Panel(pos=(640, 400), size=(364, 120), title="Toolbar",
                                  closable=False)
        self.colour = mcrfpy.Button(pos=(8, 8), icon="\u25d0", toggled_icon="\u25cb", toggle=True,
                                    tooltip="Log colours on/off", on_toggle=self.toggle_colour,
                                    parent=self.tools.content)
        self.warm = mcrfpy.Button(pos=(48, 8), icon="\u2600", toggle=True,
                                  tooltip="Warm theme (mcrfpy.theme)", on_toggle=self.toggle_theme,
                                  parent=self.tools.content)
        self.clear = mcrfpy.Button(pos=(88, 8), icon="\u232b", tooltip="Clear the log",
                                   on_press=self.log.clear, parent=self.tools.content)
        self.ui.append(self.tools)

        self.ui.append(mcrfpy.Caption(
            text="Drag a title bar to move a panel, right click it to fold. Hover the toolbar for tooltips.",
            pos=(20, 720), font_size=14, fill_color=(130, 130, 140)))
        self.say("Welcome. Type \x1b[1mhelp\x1b[0m below, or click around.")

    # ---- results ---------------------------------------------------------------------------

    def say(self, text):
        self.log.write(text + "\n")

    def run_command(self, line):
        line = line.strip()
        if not line:
            return False                       # refused: the empty line stays
        self.say("\x1b[36m> " + line + "\x1b[0m")
        if line == "help":
            self.say("commands: help, roll, clear")
        elif line == "roll":
            self.say("You roll a \x1b[33m%d\x1b[0m." % self.rolls.randint(1, 20))
        elif line == "clear":
            self.log.clear()
        else:
            self.say("\x1b[31mUnknown command:\x1b[0m " + line)
        return True

    def use(self, node):
        self.say("You use the %s." % node.text)
        return True

    def open_chest(self, node):
        if node is self.chest and len(node.children) == 0:
            node.detail = "open"
            node.children.extend([mcrfpy.TreeNode("Gold", detail="12"), mcrfpy.TreeNode("Key")])
            self.say("The chest creaks open.")

    def equip(self, node, on):
        self.say("%s %s." % (node.text, "equipped" if on else "put away"))

    def check_script(self, source):
        try:
            compile(source, "<script>", "exec")
        except SyntaxError as e:
            self.say("\x1b[31mSyntaxError\x1b[0m line %s: %s" % (e.lineno, e.msg))
            return False
        self.say("Script OK: %d lines." % len(source.splitlines()))
        return True

    def toggle_colour(self, on):
        self.log.color = not on

    def toggle_theme(self, on):
        if on:
            self.saved_theme = mcrfpy.theme.copy()
            for name, value in WARM.items():
                setattr(mcrfpy.theme, name, value)
        elif self.saved_theme is not None:
            mcrfpy.theme.update(self.saved_theme)

    # ---- keys ------------------------------------------------------------------------------

    def on_key(self, key, state):
        if key == mcrfpy.Key.ESCAPE and state == mcrfpy.InputState.PRESSED:
            sys.exit(0)
        return False                           # every other key goes on to the focused widget

    def activate(self):
        self.scene.on_key = self.on_key
        mcrfpy.current_scene = self.scene
        self.command.focus()


demo = None


def main():
    """Run the native widgets demo."""
    global demo
    demo = NativeWidgetsDemo()
    demo.activate()


if __name__ == "__main__":
    main()
