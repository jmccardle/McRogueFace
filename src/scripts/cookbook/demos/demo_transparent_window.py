#!/usr/bin/env python3
"""Transparent Window Demo - a borderless window the desktop shows through

The window loses its border and its background: what the scene leaves clear is the desktop,
and what it draws translucent (the panel, the ghost, its shadow) is blended over it by the
compositor. Drag anywhere to move the window.

Interactive controls:
    Drag: move the window (it has no title bar)
    T: transparency on/off          B: border on/off
    R: ask the platform again (when it could not: start a compositing manager, then R)
    ESC: Exit demo (run by the cookbook launcher, Esc is its own: back to the menu, which
         puts the border and the background back)

Clicks on the clear parts still land on this window, not on the one behind it: a transparent
window takes every click in its rectangle (passing them through is #784).

When the platform cannot do it (headless, the web, X11 without a compositing manager), the
demo says why, in mcrfpy.capabilities.why()'s words, and leaves the window as it is.
"""
import math
import sys
import textwrap

import mcrfpy

from cookbook_widgets.button import Button

SIZE = (640, 440)              # the window while it floats
FULL = (1024, 768)             # the cookbook's window, for the "cannot" page
GHOST = 121                    # kenney_tinydungeon.png: the ghost
GHOST_SCALE = 8
TEXT = (235, 235, 245)
DIM = (170, 175, 200)
ACCENT = (255, 214, 120)
WARN = (255, 140, 120)
NEEDED = ("window_transparent", "window_borderless")
SHADOW_RINGS = 12             # faint circles, one on another: a soft shadow
SHADOW_ALPHA = 14


class TransparentDemo:
    def __init__(self):
        self.scene = mcrfpy.Scene("transparent_demo")
        self.ui = self.scene.children
        self.caps = mcrfpy.capabilities
        self.grab = None             # pointer offset into the window while dragging
        self.clock = 0.0
        self.status = None
        self.floating = False        # the window is borderless and transparent
        self.missing = [n for n in NEEDED if not getattr(self.caps, n)]
        if self.missing:
            self.build_cannot()
        else:
            self.build_floating()

    # ---- the floating window -------------------------------------------------------------

    def build_floating(self):
        w = mcrfpy.window
        w.resolution = SIZE
        w.game_resolution = SIZE
        w.borderless = True
        w.transparent = True
        self.floating = True
        width, height = SIZE

        # Everywhere: a clear Frame that takes the drag. Clear, so the desktop shows through;
        # it still takes the click, as every pixel of the window does.
        self.drag_area = mcrfpy.Frame(pos=(0, 0), size=SIZE, fill_color=(0, 0, 0, 0))
        self.drag_area.on_click = self.on_drag_click
        self.drag_area.on_move = self.on_drag_move
        self.ui.append(self.drag_area)

        # A soft shadow: faint circles, one on another, darkest in the middle.
        self.shadow_center = (130, 296)
        self.shadow = []
        for i in range(SHADOW_RINGS):
            c = mcrfpy.Circle(radius=self.shadow_radius(i, 0), center=self.shadow_center,
                              fill_color=(0, 0, 0, SHADOW_ALPHA))
            self.shadow.append(c)
            self.ui.append(c)

        # The ghost, a little see-through itself, with sparkles going round it.
        self.ghost = mcrfpy.Sprite(texture=mcrfpy.default_texture, sprite_index=GHOST,
                                   scale=GHOST_SCALE, pos=(66, 120))
        self.ghost.opacity = 0.85
        self.ghost_base = (66.0, 120.0)
        self.ui.append(self.ghost)
        self.sparkles = []
        for i in range(5):
            s = mcrfpy.Circle(radius=5 + (i % 2) * 2, center=(130, 180),
                              fill_color=(255, 230, 150, 200))
            self.sparkles.append(s)
            self.ui.append(s)

        # The card that explains it: translucent, so the desktop shows through it too.
        card = mcrfpy.Frame(pos=(256, 24), size=(368, 372), fill_color=(16, 22, 44, 190),
                            outline=2, outline_color=(120, 160, 255, 230))
        self.card = card
        self.ui.append(card)
        lines = [
            ("A transparent window", 20, ACCENT, 14),
            ("No border, no background: the desktop", 13, TEXT, 52),
            ("shows through what the scene leaves", 13, TEXT, 70),
            ("clear. This card is alpha 190, the", 13, TEXT, 88),
            ("ghost 85%, its shadow faint circles.", 13, TEXT, 106),
            ("Drag anywhere to move the window.", 14, ACCENT, 138),
            ("Clicks on the clear parts still land", 13, DIM, 168),
            ("on this window, not the one behind.", 13, DIM, 186),
            ("T: transparency      B: border", 13, TEXT, 216),
            ("Esc: back to the menu, which brings", 13, TEXT, 234),
            ("the border back (run alone: quit)", 13, TEXT, 252),
        ]
        for text, size, colour, y in lines:
            card.children.append(mcrfpy.Caption(text=text, pos=(18, y), font_size=size,
                                                fill_color=colour))
        self.transparent_button = Button("Transparent: on", pos=(18, 288), size=(160, 34),
                                         callback=self.toggle_transparent, font_size=13)
        self.border_button = Button("Border: off", pos=(190, 288), size=(160, 34),
                                    callback=self.toggle_border, font_size=13)
        for b in (self.transparent_button, self.border_button):
            card.children.append(b.frame)
        self.status = mcrfpy.Caption(text="", pos=(18, 336), font_size=12, fill_color=DIM)
        card.children.append(self.status)
        if not self.caps.desktop_pointer:
            self.say("Dragging is off: " + self.caps.why("desktop_pointer"), WARN)

        self.timer = mcrfpy.Timer("transparent_demo.float", self.tick, 16)

    @staticmethod
    def shadow_radius(ring, rise):
        """The ring's radius: 62 px for the outermost, smaller as the ghost rises."""
        return (62 - ring * 56 / SHADOW_RINGS) * (1.0 - 0.25 * rise)

    def tick(self, timer, runtime):
        self.clock = runtime / 1000.0
        rise = (math.sin(self.clock * 2.0) + 1) / 2          # 0 low .. 1 high
        bx, by = self.ghost_base
        self.ghost.x, self.ghost.y = bx, by - rise * 22
        cx, cy = self.shadow_center
        for i, c in enumerate(self.shadow):
            c.radius = self.shadow_radius(i, rise)
            c.fill_color = (0, 0, 0, int(SHADOW_ALPHA * (1.0 - 0.4 * rise)))
        gx, gy = bx + 64, by - rise * 22 + 64                 # the ghost's middle
        for i, s in enumerate(self.sparkles):
            a = self.clock * 1.4 + i * (2 * math.pi / len(self.sparkles))
            s.center = (gx + math.cos(a) * 92, gy + math.sin(a) * 34)
            glow = (math.sin(self.clock * 3 + i) + 1) / 2
            s.fill_color = (255, 230, 150, int(60 + 180 * glow))

    def on_drag_click(self, pos, button, action):
        if button != mcrfpy.MouseButton.LEFT:
            return False
        if action == mcrfpy.InputState.PRESSED:
            if self.caps.desktop_pointer:
                self.grab = mcrfpy.mouse.desktop_pos - mcrfpy.window.pos
        else:
            self.grab = None
        return True      # consumed: the press captures the mouse, so every move comes here

    def on_drag_move(self, pos):
        if self.grab is not None:
            mcrfpy.window.pos = mcrfpy.mouse.desktop_pos - self.grab

    def toggle_transparent(self):
        if self.floating:
            mcrfpy.window.transparent = not mcrfpy.window.transparent
            on = mcrfpy.window.transparent
            self.transparent_button.set_text("Transparent: " + ("on" if on else "off"))
            self.say("Transparent: the desktop shows through." if on
                     else "Opaque: what was clear is black now.")

    def toggle_border(self):
        if self.floating:
            mcrfpy.window.borderless = not mcrfpy.window.borderless
            off = mcrfpy.window.borderless
            self.border_button.set_text("Border: " + ("off" if off else "on"))
            self.say("No border: drag the window anywhere." if off
                     else "The window manager's border is back.")

    # ---- the platform cannot -------------------------------------------------------------

    def build_cannot(self):
        width, height = mcrfpy.window.game_resolution
        # One root, so that R can take this page away and leave the scene's other children
        # (the cookbook launcher's bar) where they are.
        root = mcrfpy.Frame(pos=(0, 0), size=(width, height), fill_color=(20, 20, 28))
        self.cannot_root = root
        self.ui.append(root)
        title = mcrfpy.Caption(text="Transparent Window", pos=(0, 30), font_size=28,
                               fill_color=(255, 255, 255))
        title.x = (width - title.w) / 2
        root.children.append(title)

        ghost = mcrfpy.Sprite(texture=mcrfpy.default_texture, sprite_index=GHOST, scale=6,
                              pos=(110, 150))
        ghost.opacity = 0.5
        root.children.append(ghost)

        panel = mcrfpy.Frame(pos=(260, 110), size=(700, 400), fill_color=(34, 30, 40),
                             outline=2, outline_color=WARN)
        root.children.append(panel)
        self.panel = panel
        panel.children.append(mcrfpy.Caption(
            text="This window cannot float over the desktop here.", pos=(20, 18),
            font_size=18, fill_color=WARN))
        self.reasons = mcrfpy.Caption(text="", pos=(20, 56), font_size=14, fill_color=TEXT)
        panel.children.append(self.reasons)
        hints = [
            "What it would do: drop the border and the background, so the desktop",
            "shows through everything the scene leaves clear, with a ghost and a",
            "translucent card floating over your other windows.",
            "",
            "On Linux (X11), transparency needs a compositing manager: most desktops",
            "run one; on a bare window manager start one (picom, for example).",
            "The capability is live: start one, then press R to ask again.",
            "The web build has no window of its own to make transparent.",
        ]
        for i, line in enumerate(hints):
            panel.children.append(mcrfpy.Caption(text=line, pos=(20, 190 + i * 22),
                                                 font_size=13, fill_color=DIM))
        self.show_reasons()
        self.status = mcrfpy.Caption(text="R: ask again", pos=(280, 530), font_size=14,
                                     fill_color=DIM)
        root.children.append(self.status)

    def show_reasons(self):
        # why() is one sentence per capability; wrapped to the panel (the font is monospace).
        self.reasons.text = "\n".join(textwrap.fill(self.caps.why(n), 78) for n in self.missing)

    def retry(self):
        if self.floating:
            self.say("Already floating.")
            return
        self.missing = [n for n in NEEDED if not getattr(self.caps, n)]
        if self.missing:
            self.show_reasons()
            self.say("Asked again: still not available (see above).", WARN)
            return
        # The platform can now: start over as the floating window.
        self.ui.remove(self.cannot_root)
        self.cannot_root = None
        self.build_floating()
        self.say("It can now: floating.")

    # ---- shared --------------------------------------------------------------------------

    def say(self, text, colour=DIM):
        if self.status is not None:
            self.status.text = text
            self.status.fill_color = colour

    def on_key(self, key, state):
        if state != mcrfpy.InputState.PRESSED:
            return None
        if key == mcrfpy.Key.ESCAPE:
            sys.exit(0)
        elif key == mcrfpy.Key.T:
            if self.floating:
                self.toggle_transparent()
            else:
                self.say("T: " + self.caps.why("window_transparent"), WARN)
        elif key == mcrfpy.Key.B:
            if self.floating:
                self.toggle_border()
            else:
                self.say("B: " + self.caps.why("window_borderless"), WARN)
        elif key == mcrfpy.Key.R:
            self.retry()
        else:
            return None
        return True

    def activate(self):
        self.scene.on_key = self.on_key
        mcrfpy.current_scene = self.scene


demo = None


def main():
    """Run the transparent window demo."""
    global demo
    demo = TransparentDemo()
    demo.activate()


if __name__ == "__main__":
    main()
