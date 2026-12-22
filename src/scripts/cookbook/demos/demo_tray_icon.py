#!/usr/bin/env python3
"""Tray Icon Demo - an icon in the system tray, with a menu that drives the window

A slime from the engine's own tile sheet goes into the system tray (the notification area on
Windows, AppIndicator on Linux). Its menu has plain entries, checkboxes, a submenu, an entry
that starts disabled, and one that removes the icon; every click is logged in the window, and
most of them change something you can see there.

Where to look: the tray area of your panel or taskbar. On GNOME, tray icons show only with an
AppIndicator extension installed and enabled. AppIndicator shows no tooltips.

Interactive controls:
    (the tray icon's menu)
    N: put the icon back after "Remove the tray icon"
    ESC: Exit demo (run by the cookbook launcher, Esc is its own: back to the menu, and the
         launcher removes the icon)

When there can be no tray (headless, the web, Linux without the GTK 3 and AppIndicator
libraries), the window says why, in mcrfpy.capabilities.why("tray")'s words.
"""
import sys
import textwrap

import mcrfpy

SLIME = 108                    # kenney_tinydungeon.png: the green slime
TEXT = (230, 230, 240)
DIM = (150, 155, 175)
ACCENT = (140, 230, 150)
WARN = (255, 140, 120)
COLOURS = [("Moss", (34, 70, 46)), ("Ember", (88, 36, 30)), ("Night", (26, 32, 70)),
           ("Gold", (96, 78, 24))]
LOG_LINES = 13


def sprite_icon(texture, index, scale=2):
    """One sprite of a sheet as a Texture of its own, scaled up by whole pixels: an icon made
    from the engine's assets, in code (Texture.pixels() and Texture.from_bytes())."""
    sw, sh = texture.sprite_width, texture.sprite_height
    columns = texture.sheet_width
    width = columns * sw
    x0, y0 = (index % columns) * sw, (index // columns) * sh
    pixels = texture.pixels()
    out = bytearray()
    for y in range(sh * scale):
        row = (y0 + y // scale) * width
        for x in range(sw * scale):
            at = (row + x0 + x // scale) * 4
            out += pixels[at:at + 4]
    size_x, size_y = sw * scale, sh * scale
    return mcrfpy.Texture.from_bytes(bytes(out), size_x, size_y, size_x, size_y, name="slime-icon")


class TrayDemo:
    def __init__(self):
        self.scene = mcrfpy.Scene("tray_demo")
        self.ui = self.scene.children
        self.caps = mcrfpy.capabilities
        self.tray = None
        self.clicks = 0
        self.lines = []
        self.icon = sprite_icon(mcrfpy.default_texture, SLIME)
        self.setup()
        if self.caps.tray:
            self.make_tray()
        else:
            self.show_why()

    # ---- the window ----------------------------------------------------------------------

    def setup(self):
        self.ui.append(mcrfpy.Frame(pos=(0, 0), size=(1024, 768), fill_color=(20, 20, 28)))
        title = mcrfpy.Caption(text="Tray Icon", pos=(0, 24), font_size=28,
                               fill_color=(255, 255, 255))
        title.x = (1024 - title.w) / 2
        self.ui.append(title)

        # Where to look.
        help_panel = mcrfpy.Frame(pos=(40, 80), size=(460, 250), fill_color=(30, 30, 42),
                                  outline=1, outline_color=(60, 60, 84))
        self.ui.append(help_panel)
        self.help_panel = help_panel
        icon = mcrfpy.Sprite(texture=self.icon, sprite_index=0, scale=2, pos=(18, 18))
        help_panel.children.append(icon)
        help_panel.children.append(mcrfpy.Caption(
            text="Look for this slime in your tray", pos=(96, 22), font_size=16, fill_color=ACCENT))
        help_panel.children.append(mcrfpy.Caption(
            text="and open its menu.", pos=(96, 44), font_size=16, fill_color=ACCENT))
        notes = [
            "The tray is the notification area of your",
            "taskbar or panel (Windows: maybe behind the ^",
            "arrow; Linux: AppIndicator, no tooltips).",
            "On GNOME, tray icons show only with an",
            "AppIndicator extension installed and enabled.",
            "",
            "Every click on the menu is logged on the right.",
        ]
        for i, line in enumerate(notes):
            help_panel.children.append(mcrfpy.Caption(text=line, pos=(18, 90 + i * 21),
                                                      font_size=13, fill_color=DIM))

        # The stage: what the menu changes.
        self.stage = mcrfpy.Frame(pos=(40, 350), size=(460, 300), fill_color=COLOURS[0][1],
                                  outline=2, outline_color=(80, 80, 110))
        self.ui.append(self.stage)
        self.stage_label = mcrfpy.Caption(text="Backdrop: " + COLOURS[0][0], pos=(14, 10),
                                          font_size=13, fill_color=TEXT)
        self.stage.children.append(self.stage_label)
        self.slime_home = (166.0, 120.0)
        self.slime = mcrfpy.Sprite(texture=mcrfpy.default_texture, sprite_index=SLIME, scale=8,
                                   pos=self.slime_home)
        self.stage.children.append(self.slime)
        self.bubble = mcrfpy.Frame(pos=(250, 40), size=(170, 56), fill_color=(250, 250, 240),
                                   outline=2, outline_color=(30, 30, 30))
        self.bubble_text = mcrfpy.Caption(text="BLORP!", pos=(0, 0), font_size=26,
                                          fill_color=(30, 30, 30))
        self.bubble_text.align = mcrfpy.Alignment.CENTER
        self.bubble.children.append(self.bubble_text)
        self.bubble.visible = False
        self.stage.children.append(self.bubble)

        # The log.
        log_panel = mcrfpy.Frame(pos=(530, 80), size=(454, 570), fill_color=(30, 30, 42),
                                 outline=1, outline_color=(60, 60, 84))
        self.ui.append(log_panel)
        log_panel.children.append(mcrfpy.Caption(text="Tray clicks", pos=(16, 14), font_size=16,
                                                 fill_color=(200, 200, 210)))
        self.log_captions = []
        for i in range(LOG_LINES):
            c = mcrfpy.Caption(text="", pos=(16, 50 + i * 24), font_size=13, fill_color=TEXT)
            self.log_captions.append(c)
            log_panel.children.append(c)
        menu = [
            "The menu:",
            "  Wave hello            the slime hops",
            "  Backdrop colour  >    submenu: the stage's colour",
            "  [x] Show the slime    a checkbox",
            "  [ ] Allow shouting    a checkbox; it enables...",
            "      Shout!            ...this, disabled at first",
            "  Remove the tray icon  (N here puts it back)",
        ]
        for i, line in enumerate(menu):
            log_panel.children.append(mcrfpy.Caption(text=line, pos=(16, 398 + i * 22),
                                                     font_size=13, fill_color=DIM))
        self.why_caption = mcrfpy.Caption(text="", pos=(16, 50), font_size=13, fill_color=WARN)
        log_panel.children.append(self.why_caption)
        self.log_panel = log_panel

        self.status = mcrfpy.Caption(text="", pos=(40, 670), font_size=14, fill_color=DIM)
        self.ui.append(self.status)

    def log(self, text):
        self.clicks += 1
        self.lines.append("%2d  %s" % (self.clicks, text))
        self.lines = self.lines[-LOG_LINES:]
        for caption, line in zip(self.log_captions, self.lines + [""] * LOG_LINES):
            caption.text = line
        self.log_captions[len(self.lines) - 1].fill_color = ACCENT
        for caption in self.log_captions[:len(self.lines) - 1]:
            caption.fill_color = TEXT

    def show_why(self):
        self.why_caption.text = ("No tray icon here:\n\n"
                                 + textwrap.fill(self.caps.why("tray"), 52))
        self.status.text = "The menu would have been in the tray. N: ask again"
        self.status.fill_color = WARN

    # ---- the tray ------------------------------------------------------------------------

    def make_tray(self):
        tray = mcrfpy.Tray(icon=self.icon, tooltip="McRogueFace tray demo")
        tray.add("Wave hello", on_click=self.on_wave)
        colours = tray.add_submenu("Backdrop colour")
        for name, _ in COLOURS:
            colours.add(name, on_click=self.on_colour)
        tray.add_separator()
        self.show_entry = tray.add("Show the slime", checked=True, on_click=self.on_show)
        self.allow_entry = tray.add("Allow shouting", checked=False, on_click=self.on_allow)
        self.shout_entry = tray.add("Shout!", enabled=False, on_click=self.on_shout)
        tray.add_separator()
        tray.add("Remove the tray icon", on_click=self.on_remove)
        self.tray = tray
        self.why_caption.text = ""
        self.status.text = "The icon is in the tray. Its menu drives this window."
        self.status.fill_color = DIM

    def on_wave(self, entry):
        self.log("Wave hello: the slime hops")
        x, y = self.slime_home
        self.slime.y = y
        self.slime.animate("y", y - 60, 0.18, mcrfpy.Easing.EASE_OUT_QUAD,
                           callback=lambda *a: self.slime.animate(
                               "y", y, 0.32, mcrfpy.Easing.EASE_OUT_BOUNCE))

    def on_colour(self, entry):
        colour = dict(COLOURS)[entry.label]
        self.stage.fill_color = colour
        self.stage_label.text = "Backdrop: " + entry.label
        self.log("Backdrop colour > %s" % entry.label)

    def on_show(self, entry):
        # A checkbox is already toggled when its on_click runs.
        self.slime.visible = entry.checked
        self.log("Show the slime: %s" % ("checked" if entry.checked else "unchecked"))

    def on_allow(self, entry):
        self.shout_entry.enabled = entry.checked
        self.log("Allow shouting: %s, so Shout! is %s"
                 % ("checked" if entry.checked else "unchecked",
                    "enabled" if entry.checked else "disabled"))

    def on_shout(self, entry):
        self.log("Shout!: BLORP!")
        self.bubble.visible = True
        self.bubble_text.realign()
        mcrfpy.Timer("tray_demo.bubble", self.hide_bubble, 1500, once=True)

    def hide_bubble(self, timer, runtime):
        self.bubble.visible = False

    def on_remove(self, entry):
        self.tray.close()
        self.tray = None
        self.log("Remove the tray icon: gone")
        self.status.text = "The icon is gone. N: put it back"

    def on_key(self, key, state):
        if state != mcrfpy.InputState.PRESSED:
            return None
        if key == mcrfpy.Key.ESCAPE:
            sys.exit(0)
        if key == mcrfpy.Key.N:
            if self.tray is not None:
                self.status.text = "The icon is already in the tray."
            elif self.caps.tray:
                self.make_tray()
                self.log("N: the icon is back")
            else:
                self.show_why()
                self.status.text = "Asked again: still no tray here."
            return True
        return None

    def activate(self):
        self.scene.on_key = self.on_key
        mcrfpy.current_scene = self.scene


demo = None


def main():
    """Run the tray icon demo."""
    global demo
    demo = TrayDemo()
    demo.activate()


if __name__ == "__main__":
    main()
