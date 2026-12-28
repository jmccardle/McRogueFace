"""#720: every interactive demo of the cookbook launcher responds to input.

cookbook_launcher_test.py proves that every entry of the menu starts and stops. This one
proves the demos (manifest kind `demo`, scripts/cookbook/demos/, built on cookbook_widgets)
do what their on-screen text says: each is started through the launcher, driven with
injected keys and mouse events (mcrfpy.automation), and the state those reach is checked:
a caption's text, a bar's value, an entity's cell, a counter.

A handler that raises fails the test: the launcher reports a callback's exception in
`last_error` and returns to the menu, and that is checked after every group of inputs.
Every demo in the manifest must have a driver here (and every driver a demo).

The demo's objects are reached through the launcher session: `app.session.namespace` is
the demo module's globals, and each demo keeps its object in a module global, `demo`.

MCRF_COOKBOOK_SHOTS=<dir> also saves each demo, after its interactions, as a PNG there.
"""
import math
import os
import sys
import traceback

import mcrfpy
from mcrfpy import automation

from cookbook import launcher as cookbook

DT = 0.016
SHOTS = os.environ.get("MCRF_COOKBOOK_SHOTS")
if SHOTS:
    SHOTS = os.path.abspath(SHOTS)
    os.makedirs(SHOTS, exist_ok=True)

PRESSED = mcrfpy.InputState.PRESSED
failures = []
context = "start"      # the demo being driven, for failure messages


def check(ok, message):
    if not ok:
        failures.append("%s: %s" % (context, message))
        print("FAIL: %s: %s" % (context, message))
    return bool(ok)


def equal(got, expected, what):
    return check(got == expected, "%s is %r, expected %r" % (what, got, expected))


def steps(n=1):
    for _ in range(n):
        mcrfpy.step(DT)


def wait(seconds):
    """Advance the clock; a timer fires at most once per step, so in small steps."""
    steps(int(seconds / DT) + 1)


def until(condition, seconds, what):
    """Step until condition() holds; a failure if it does not within `seconds`."""
    for _ in range(int(seconds / DT) + 1):
        if condition():
            return True
        mcrfpy.step(DT)
    return check(condition(), "%s (waited %g s)" % (what, seconds))


def key(name):
    automation.keyDown(name)
    automation.keyUp(name)


def point(x, y):
    return (int(round(x)), int(round(y)))


def center(drawable):
    """The middle of a Frame (or anything with w and h), in screen pixels."""
    origin = drawable.global_position
    return point(origin.x + drawable.w / 2, origin.y + drawable.h / 2)


def click(pos, button="left"):
    automation.moveTo(pos)
    automation.click(pos, button=button)


def rgb(color):
    return (color.r, color.g, color.b)


def healthy(when):
    """The demo is still running and none of its callbacks has raised."""
    steps(3)   # a callback's exception is handled on the launcher's next tick
    return check(app.running is current and app.last_error is None,
                 "%s: the launcher reports %r running and this error: %s"
                 % (when, app.running, app.last_error))


DRIVERS = {}


def driver(function):
    DRIVERS[function.__name__] = function
    return function


# ---- Desktop (#732) ------------------------------------------------------------------------
# This test runs headless, where no window style and no tray is available: both demos must say
# why, in capabilities.why()'s words, and leave the window alone. Their windowed behaviour (a
# real transparent window over picom, a real tray menu clicked) is
# cookbook_desktop_demos_x11_test.py's.

@driver
def demo_transparent_window(d):
    caps = mcrfpy.capabilities
    check(not caps.window_transparent and not caps.window_borderless,
          "headless, the window styles are available?")
    check(not d.floating, "the demo floats with no capability for it")
    window = mcrfpy.window
    equal((window.transparent, window.borderless), (False, False), "the window's styles")
    equal(tuple(window.resolution), (1024, 768), "the window's size")
    for name in ("window_transparent", "window_borderless"):
        check(caps.why(name) in d.reasons.text.replace("\n", " "),
              "the page gives why(%r): %r" % (name, d.reasons.text))
    # T, B and R answer in the status line, and change nothing.
    key("t")
    check(d.status.text.startswith("T: ") and "window_transparent" in d.status.text,
          "T says why: %r" % d.status.text)
    key("b")
    check(d.status.text.startswith("B: ") and "window_borderless" in d.status.text,
          "B says why: %r" % d.status.text)
    key("r")
    equal(d.status.text, "Asked again: still not available (see above).", "the status after R")
    check(not d.floating and d.cannot_root is not None, "R floated the window")
    equal((window.transparent, window.borderless), (False, False), "the window's styles after T, B, R")


@driver
def demo_tray_icon(d):
    caps = mcrfpy.capabilities
    check(not caps.tray, "headless, a tray is available?")
    check(d.tray is None and mcrfpy.trays == (), "the demo made a tray: %r" % (mcrfpy.trays,))
    check(caps.why("tray") in d.why_caption.text.replace("\n", " "),
          "the log panel gives why('tray'): %r" % d.why_caption.text)
    # The icon is made from the engine's sprite sheet, in code.
    equal((d.icon.sprite_width, d.icon.sprite_height), (32, 32), "the icon's size")
    sheet = mcrfpy.default_texture
    px, ipx = sheet.pixels(), d.icon.pixels()
    slime = app.session.namespace["SLIME"]
    sx, sy = (slime % sheet.sheet_width) * 16, (slime // sheet.sheet_width) * 16
    width = sheet.sheet_width * 16
    same = all(ipx[((y * 2) * 32 + x * 2) * 4:((y * 2) * 32 + x * 2) * 4 + 4]
               == px[((sy + y) * width + sx + x) * 4:((sy + y) * width + sx + x) * 4 + 4]
               for y in range(16) for x in range(16))
    check(same, "the icon is the slime sprite, doubled")
    # N asks again, and says so.
    key("n")
    equal(d.status.text, "Asked again: still no tray here.", "the status after N")
    check(mcrfpy.trays == (), "N made a tray headless")


# ---- Widget Library ----------------------------------------------------------------------

@driver
def demo_button(d):
    default, custom, success, danger = d.buttons

    # A click on a button: its callback runs once, on release.
    automation.moveTo(center(default.frame))
    check(default.is_hovered, "moving over a button does not hover it")
    equal(rgb(default.frame.fill_color), rgb(default.hover_color), "a hovered button's colour")
    automation.mouseDown(center(default.frame))
    check(default.is_pressed, "a press does not mark the button pressed")
    equal(rgb(default.frame.fill_color), rgb(default.press_color), "a pressed button's colour")
    equal(d.click_count, 0, "the click count while the button is held")
    automation.mouseUp(center(default.frame))
    equal(d.click_count, 1, "the click count after a click")
    equal(d.counter_caption.text, "Clicks: 1", "the counter")
    equal(d.action_caption.text, "Last action: Clicked 'Default'", "the last action")
    origin = (default.frame.x, default.frame.y)

    # A press released off the button is not a click, and the button does not creep.
    automation.mouseDown(center(custom.frame))
    automation.moveTo((900, 650))
    automation.mouseUp((900, 650))
    equal(d.click_count, 1, "the click count after a press released elsewhere")
    check(not custom.is_pressed, "the button is still pressed after the release")
    equal(rgb(custom.frame.fill_color), rgb(custom.fill_color), "the colour of a button the mouse left")
    for _ in range(3):
        click(center(default.frame))
    steps(10)
    equal((default.frame.x, default.frame.y), origin, "the button's position after four clicks")
    equal(d.click_count, 4, "the click count after four clicks")

    # 1-4 trigger the four basic buttons.
    for name, label in (("1", "Default"), ("2", "Custom"), ("3", "Success"), ("4", "Danger")):
        before = d.click_count
        key(name)
        equal(d.click_count, before + 1, "the click count after key " + name)
        equal(d.action_caption.text, "Last action: Clicked '%s'" % label, "the action after key " + name)

    # The disabled button ignores clicks until D enables it.
    before = d.click_count
    click(center(d.disabled_btn.frame))
    equal(d.click_count, before, "the click count after a click on the disabled button")
    equal(d.toggle_info.text, "Currently: Disabled", "the toggle text")
    key("d")
    check(d.disabled_btn.enabled, "D did not enable the button")
    equal(d.toggle_info.text, "Currently: Enabled", "the toggle text after D")
    click(center(d.disabled_btn.frame))
    equal(d.click_count, before + 1, "the click count after a click on the enabled button")
    equal(d.action_caption.text, "Last action: Clicked 'Disabled (now enabled)'", "the action of the enabled button")
    key("d")
    check(not d.disabled_btn.enabled, "a second D did not disable the button")

    # The label is centred in its frame.
    label = default.label
    middle = label.x + label.w / 2
    check(abs(middle - default.frame.w / 2) <= 1.5, "a button's label is centred at x=%r of %r"
          % (middle, default.frame.w))


@driver
def demo_stat_bar(d):
    hp = d.bars["hp"]
    equal(hp.current, 75, "HP at start")
    key("1")
    equal(hp.current, 65, "HP after 1")
    equal(hp.text.text, "HP: 65/100", "the HP bar's text")
    equal(d.status.text, "Status: Decreased HP", "the status after 1")
    steps(30)   # the fill animates to its new width
    check(abs(hp.bar.w - 0.65 * hp.frame.w) < 0.5, "the HP fill is %r px wide of %r" % (hp.bar.w, hp.frame.w))
    automation.hotkey("shift", "1")
    equal(hp.current, 75, "HP after Shift+1")
    equal(d.status.text, "Status: Increased HP", "the status after Shift+1")
    for name, bar, expected in (("2", "mp", 42), ("3", "stamina", 80), ("4", "xp", 150)):
        key(name)
        equal(d.bars[bar].current, expected, "%s after %s" % (bar, name))
    # A bar stops at its ends.
    for _ in range(12):
        key("1")
    equal(hp.current, 0, "HP after twelve more decreases")
    check(hp.is_empty(), "the HP bar is not empty")

    # R resets all four.
    key("r")
    equal([d.bars[n].current for n in ("hp", "mp", "stamina", "xp")], [75, 50, 90, 250], "the bars after R")
    equal(d.status.text, "Status: All bars reset", "the status after R")

    # F flashes the bar white, and a timer restores its colour.
    flash = d.flash_bar
    key("f")
    equal(rgb(flash.bar.fill_color), (255, 255, 255), "the flashed bar's colour")
    equal(d.status.text, "Status: Flash effect triggered!", "the status after F")
    wait(0.3)
    equal(rgb(flash.bar.fill_color), rgb(flash.fill_color), "the bar's colour after the flash")

    # The animated bar moves by itself, every two seconds.
    before = d.anim_bar.current
    wait(2.1)
    check(d.anim_bar.current != before, "the animated bar did not change in two seconds")

    # Text is centred in its bar.
    middle = hp.text.x + hp.text.w / 2
    check(abs(middle - hp.frame.w / 2) <= 1.5, "the HP text is centred at x=%r of %r" % (middle, hp.frame.w))


@driver
def demo_choice_list(d):
    # Up/Down move the selection of the active list, Enter confirms it.
    equal(d.main_list.selected_index, 0, "the main list's selection at start")
    key("down")
    equal(d.main_list.selected_value, "Continue", "the selection after Down")
    equal(d.main_selection.text, "Selected: New Game", "the confirmed choice before Enter")
    key("enter")
    equal(d.main_selection.text, "Selected: Continue", "the confirmed choice after Enter")
    key("up")
    key("up")
    equal(d.main_list.selected_value, "Quit", "the selection after wrapping upwards")

    # Tab makes the next list the one the keys drive.
    key("tab")
    equal(d.active_indicator.text, "Active list: Difficulty (Tab to switch)", "the active list")
    key("down")
    key("down")
    key("enter")
    equal(d.diff_selection.text, "Difficulty: Hard", "the difficulty")
    equal(d.main_list.selected_value, "Quit", "the main list after keys for another list")

    # A click selects and confirms an item, in any list.
    rows = d.titled_list._item_frames
    click(center(rows[2]))
    equal(d.titled_list.selected_value, "Magic", "the combat menu's selection after a click")
    equal(d.combat_selection.text, "Action: Magic", "the combat action")
    click(center(d.long_list._item_frames[7]))
    equal(d.long_selection.text, "Long list: Option 8", "the long list's choice")

    # Hover highlights an item that is not selected.
    automation.moveTo(center(rows[4]))
    equal(rgb(rows[4].fill_color), rgb(d.titled_list.hover_color), "a hovered item's colour")
    automation.moveTo(center(rows[3]))
    equal(rgb(rows[4].fill_color), rgb(d.titled_list.normal_color), "an item's colour after the mouse left")

    # A adds to the dynamic list (until it is full), R removes its selected item.
    key("a")
    equal(d.dynamic_list.choices, ["Item 1", "Item 2", "Item 3", "New Item 1"], "the dynamic list after A")
    equal(d.dynamic_info.text, "Items: 4", "the dynamic list's count")
    click(center(d.dynamic_list._item_frames[3]))
    equal(d.dynamic_info.text, "Selected: New Item 1 (Items: 4)", "the dynamic list's choice")
    key("r")
    equal(d.dynamic_list.choices, ["Item 1", "Item 2", "Item 3"], "the dynamic list after R")
    equal(d.dynamic_list.selected_value, "Item 3", "the selection after removing the last item")
    for _ in range(8):
        key("a")
    equal(len(d.dynamic_list.choices), d.DYNAMIC_MAX, "the dynamic list's length when full")
    check("full" in d.dynamic_info.text, "a full list is reported as %r" % d.dynamic_info.text)
    frame = d.dynamic_list.frame
    check(len(d.dynamic_list.choices) * d.dynamic_list.item_height <= frame.h,
          "the dynamic list's items do not fit its frame")


@driver
def demo_text_box(d):
    box = d.typewriter_box

    # 1 types the sample text, a character per tick.
    key("1")
    equal(d.completion_label.text, "Status: Playing...", "the status after 1")
    wait(0.5)
    shown = box._caption.text
    check(0 < len(shown) < len(d.sample_text), "after half a second %d characters are shown" % len(shown))
    check(d.sample_text.startswith(shown.replace("\n", " ")), "the typed text %r is not a prefix" % shown)
    check(not box.is_complete, "the typewriter reports complete while typing")

    # 3 skips to the end.
    key("3")
    check(box.is_complete, "3 did not complete the typewriter")
    equal(box._caption.text.replace("\n", " "), d.sample_text, "the skipped-to text")
    equal(d.completion_label.text, "Status: Skipped", "the status after 3")
    width = max(len(line) for line in box._caption.text.split("\n"))
    check(box._caption.w <= box.frame.w - 2 * box.padding, "the wrapped text is %r px wide in a %r px box"
          % (box._caption.w, box.frame.w))
    check(width > 20, "the text is wrapped to %d characters" % width)
    wait(0.2)
    equal(box._caption.text.replace("\n", " "), d.sample_text, "the text a moment after the skip")

    # Left alone, it types to the end and says so.
    key("1")
    wait(len(d.sample_text) / box.chars_per_second + 2.5)
    check(box.is_complete, "the typewriter did not finish by itself")
    equal(d.completion_label.text, "Status: Animation complete!", "the status when typing ends")
    equal(box._caption.text.replace("\n", " "), d.sample_text, "the typed text")

    # 4 clears, also in the middle of typing.
    key("1")
    wait(0.2)
    key("4")
    equal(box._caption.text, "", "the cleared text")
    equal(d.completion_label.text, "Status: Cleared", "the status after 4")
    wait(0.3)
    equal(box._caption.text, "", "the text a moment after clearing")

    # 2 swaps the instant box's text.
    before = d.instant_box._caption.text
    key("2")
    check(d.instant_box._caption.text != before, "2 did not change the instant text")
    check(d.instant_box.is_complete, "the instant box animates")

    # D shows the next line of dialogue, with its speaker; 3 skips its animation too.
    equal(d.dialogue_box.speaker, "Elder Sage", "the first speaker")
    key("d")
    equal(d.dialogue_box.speaker, "Hero", "the speaker after D")
    equal(d.dialogue_box._speaker_caption.text, "Hero", "the speaker caption")
    check(not d.dialogue_box.is_complete, "the dialogue is not typed out")
    key("3")
    equal(d.dialogue_box._caption.text.replace("\n", " "), d.dialogues[1][1], "the dialogue after 3")


@driver
def demo_toast(d):
    manager = d.toasts
    children = len(d.scene.children)

    # 1-5 show a toast each, sliding in at the top right.
    key("1")
    equal(len(manager.toasts), 1, "the number of toasts after 1")
    equal(d.stats_label.text, "Toasts shown: 1 | Active: 1", "the stats after 1")
    toast = manager.toasts[0]
    equal(toast.caption.text, "Default notification #1", "the toast's text")
    check(toast.frame.x >= 1024, "a new toast starts at x=%r, on screen" % toast.frame.x)
    wait(0.4)
    equal(toast.frame.x, 1024 - manager.toast_width - manager.margin, "the toast's x after sliding in")
    for name in "2345":
        key(name)
    equal(len(manager.toasts), 5, "the number of toasts after 1-5")
    equal([t.caption.text for t in manager.toasts[1:]],
          ["Operation completed successfully!", "An error occurred!", "Warning: Low health!",
           "New quest available"], "the typed toasts' texts")
    ys = [t.frame.y for t in manager.toasts]
    check(ys == sorted(ys) and len(set(ys)) == 5, "the toasts are stacked at y=%r" % ys)
    equal(d.stats_label.text, "Toasts shown: 5 | Active: 5", "the stats after 1-5")

    # C dismisses them all: they slide out and leave the scene.
    key("c")
    check(all(t.is_dismissed for t in manager.toasts), "C did not dismiss every toast")
    wait(0.5)
    equal(manager.toasts, [], "the toasts left after C")
    equal(len(d.scene.children), children, "the scene's children after C")
    equal(d.stats_label.text, "Toasts shown: 5 | Active: 0", "the stats after C")

    # S shows five at once; a sixth pushes the oldest out.
    key("s")
    equal(len(manager.toasts), 5, "the number of toasts after S")
    first = manager.toasts[0]
    key("1")
    check(first.is_dismissed, "a sixth toast did not dismiss the oldest")
    wait(0.7)   # it slides out, then the others move up
    equal(len(manager.toasts), 5, "the number of toasts after the oldest left")
    equal(manager.toasts[0].frame.y, manager.margin, "the y the next toast moved up to")

    # A toast dismisses itself when its time is up (3 s).
    wait(3.2)
    equal(manager.toasts, [], "the toasts left after their duration")
    equal(len(d.scene.children), children, "the scene's children at the end")
    equal(d.stats_label.text, "Toasts shown: 11 | Active: 0", "the stats at the end")


def drag(start, end, via=()):
    """Press at `start`, move (through `via`) to `end`, release there."""
    automation.moveTo(start)
    automation.mouseDown(start)
    for pos in tuple(via) + (end,):
        automation.moveTo(pos)
    automation.mouseUp(end)


@driver
def demo_drag_drop_frame(d):
    equal(d.score_caption.text, "Sorted: 0 / 8", "the score at start")
    reds = [f for f in d.draggables if f.color_type == "red"]
    blues = [f for f in d.draggables if f.color_type == "blue"]
    equal((len(reds), len(blues)), (4, 4), "the red and blue frames")

    # While it is dragged, a frame follows the mouse, keeping the offset of the press.
    frame = reds[0]
    start = center(frame)
    automation.moveTo(start)
    automation.mouseDown(start)
    check(frame.dragging, "a press did not start a drag")
    check(mcrfpy.mouse.capture is frame, "the press did not capture the mouse for the frame")
    automation.moveTo((start[0] + 37, start[1] + 21))
    equal(center(frame), (start[0] + 37, start[1] + 21), "the dragged frame's centre")
    # ...also when the mouse outruns it and leaves its bounds (the press captured the mouse).
    target = center(d.red_bin)
    automation.moveTo(target)
    equal(center(frame), target, "the frame's centre after a jump to the bin")
    automation.mouseUp(target)
    check(not frame.dragging, "the release did not end the drag")
    equal(d.score_caption.text, "Sorted: 1 / 8", "the score after one red frame in the red bin")
    check(frame.z_index > d.red_bin.z_index, "the dropped frame is drawn under the bin (z_index %r)"
          % frame.z_index)
    equal(rgb(frame.outline_color), (0, 255, 0), "a sorted frame's outline")
    automation.moveTo((target[0] + 150, target[1]))
    equal(center(frame), target, "the frame's centre after the mouse moved on without a button")

    # A frame in the wrong bin does not count.
    wrong = blues[0]
    drag(center(wrong), (target[0] + 120, target[1] + 40))
    equal(d.score_caption.text, "Sorted: 1 / 8", "the score after a blue frame in the red bin")
    equal(rgb(wrong.outline_color), (255, 255, 255), "a wrongly sorted frame's outline")

    # Sort them all.
    for i, f in enumerate(reds):
        drag(center(f), (d.red_bin.x + 70 + i * 110, d.red_bin.y + 60))
    for i, f in enumerate(blues):
        drag(center(f), (d.blue_bin.x + 70 + i * 110, d.blue_bin.y + 60))
    equal(d.score_caption.text, "All Sorted! Well done!", "the score with every frame sorted")
    equal(rgb(d.score_caption.fill_color), (100, 255, 100), "the score's colour when sorted")
    # ...and take one out again.
    drag(center(blues[3]), (512, 300))
    equal(d.score_caption.text, "Sorted: 7 / 8", "the score after taking a frame out")
    middle = d.score_caption.x + d.score_caption.w / 2
    check(abs(middle - 512) <= 1, "the score is centred at x=%r" % middle)


def cell_center(grid, x, y, cell):
    origin = grid.global_position
    return point(origin.x + (x + 0.5) * cell, origin.y + (y + 0.5) * cell)


def rgba(color):
    return (color.r, color.g, color.b, color.a)


@driver
def demo_drag_drop_grid(d):
    grid = d.grid
    at = lambda x, y: cell_center(grid, x, y, 48)
    cells = lambda: sorted((int(e.grid_pos.x), int(e.grid_pos.y)) for e in grid.entities)
    highlighted = lambda: [(x, y) for y in range(8) for x in range(10)
                           if rgba(d.color_layer.at(x, y)) != (0, 0, 0, 0)]
    start_cells = cells()
    equal(len(start_cells), 10, "the number of items")
    sword = grid.at(1, 1).entities[0]

    # Press on an item, move: the item follows cell by cell and the cells are coloured.
    automation.moveTo(at(1, 1))
    automation.mouseDown(at(1, 1))
    check(d.dragging_entity is sword, "a press on an item did not start a drag")
    equal(d.status.text, "Dragging Shortsword from (1, 1)", "the status while dragging")
    equal(rgba(d.color_layer.at(1, 1)), d.START_COLOR, "the start cell's colour")
    automation.moveTo(at(2, 2))
    equal(rgba(d.color_layer.at(2, 2)), d.FREE_COLOR, "a free cell's colour under the drag")
    equal((sword.grid_pos.x, sword.grid_pos.y), (2, 2), "the dragged item's cell over a free cell")
    automation.moveTo(at(3, 1))   # the Longsword's cell
    equal(rgba(d.color_layer.at(3, 1)), d.TAKEN_COLOR, "an occupied cell's colour under the drag")
    equal(highlighted(), [(1, 1), (3, 1)], "the highlighted cells")
    equal((sword.grid_pos.x, sword.grid_pos.y), (2, 2), "the dragged item's cell over an occupied cell")
    # Released on an occupied cell: back where it came from.
    automation.mouseUp(at(3, 1))
    equal(cells(), start_cells, "the items after a drop on an occupied cell")
    equal(d.status.text, "Can't drop on occupied cell (3, 1)", "the status after that drop")
    equal(highlighted(), [], "the highlighted cells after the drop")
    check(d.dragging_entity is None, "the drag did not end")

    # Released on a free cell: moved.
    drag(at(1, 1), at(0, 7), via=(at(0, 3),))
    equal((sword.grid_pos.x, sword.grid_pos.y), (0, 7), "the item's cell after a drop on a free cell")
    equal(d.status.text, "Moved to (0, 7)", "the status after the move")
    equal(grid.at(1, 1).entities, [], "the entities left on the old cell")
    equal(highlighted(), [], "the highlighted cells after the move")
    moved_cells = cells()

    # Cancelled: a right click during the drag, a release outside the grid, the same cell.
    automation.moveTo(at(0, 7))
    automation.mouseDown(at(0, 7))
    automation.moveTo(at(5, 5))
    automation.mouseDown(at(5, 5), button="right")
    automation.mouseUp(at(5, 5), button="right")
    check(d.dragging_entity is None, "a right click did not cancel the drag")
    equal(d.status.text, "Drag cancelled", "the status after a right click")
    automation.mouseUp(at(5, 5))
    equal(cells(), moved_cells, "the items after a cancelled drag")

    drag(at(0, 7), (60, 700), via=(at(4, 4),))
    check(d.dragging_entity is None, "a release outside the grid did not end the drag")
    equal(d.status.text, "Drag cancelled - released outside the grid", "the status after a release outside")
    equal(cells(), moved_cells, "the items after a release outside the grid")
    equal(highlighted(), [], "the highlighted cells after a release outside the grid")

    drag(at(0, 7), at(0, 7))
    equal(d.status.text, "Cancelled - same cell", "the status after a drop on the same cell")
    # A press on an empty cell drags nothing.
    drag(at(9, 0), at(9, 3))
    check(d.dragging_entity is None, "a press on an empty cell started a drag")
    equal(cells(), moved_cells, "the items after dragging an empty cell")


@driver
def demo_click_pickup(d):
    grid = d.grid
    at = lambda x, y: cell_center(grid, x, y, 64)
    sword = d.occupied_cells[(0, 0)]

    # Hovering an item names it.
    automation.moveTo(at(2, 0))
    equal(d.item_name.text, "Longsword", "the hovered item's name")
    automation.moveTo(at(1, 0))
    equal(d.item_name.text, "", "the name shown over an empty cell")

    # A click picks an item up: it leaves its cell and follows the mouse.
    click(at(0, 0))
    check(d.held_entity is sword, "a click did not pick the item up")
    equal(d.status.text, "Holding: Shortsword", "the status while holding")
    check(d.cursor_sprite.visible and not sword.visible, "the held item is not shown at the cursor")
    equal(d.cursor_sprite.sprite_index, sword.sprite_index, "the cursor's sprite")
    equal(rgba(d.color_layer.at(0, 0)), d.SOURCE_COLOR, "the source cell's colour")
    automation.moveTo(at(3, 3))
    equal(center(d.cursor_frame), at(3, 3), "the cursor sprite's centre")
    equal(rgba(d.color_layer.at(3, 3)), d.FREE_COLOR, "a free cell's colour while holding")
    automation.moveTo(at(3, 2))
    equal(rgba(d.color_layer.at(3, 2)), d.TAKEN_COLOR, "an occupied cell's colour while holding")
    equal(rgba(d.color_layer.at(3, 3)), d.SLOT_COLOR, "the colour of the cell the mouse left")

    # A click on an occupied cell places nothing; on a free one it places the item.
    click(at(3, 2))
    check(d.held_entity is sword, "a click on an occupied cell dropped the item")
    click(at(3, 3))
    check(d.held_entity is None, "a click on a free cell did not place the item")
    equal((sword.grid_pos.x, sword.grid_pos.y), (3, 3), "the placed item's cell")
    check(sword.visible and not d.cursor_sprite.visible, "the placed item is not shown in its cell")
    equal(d.status.text, "Placed at (3, 3)", "the status after placing")
    check((0, 0) not in d.occupied_cells and d.occupied_cells[(3, 3)] is sword, "the occupied cells")
    tinted = [(x, y) for y in range(6) for x in range(8) if rgba(d.color_layer.at(x, y)) != d.SLOT_COLOR]
    equal(tinted, [], "the cells still highlighted after placing")

    # A right click cancels; so does a click on the cell the item came from.
    click(at(3, 3))
    check(d.held_entity is sword, "the item could not be picked up again")
    automation.moveTo(at(5, 4))
    click(at(5, 4), button="right")
    check(d.held_entity is None, "a right click did not cancel")
    equal(d.status.text, "Cancelled", "the status after a right click")
    equal((sword.grid_pos.x, sword.grid_pos.y), (3, 3), "the item's cell after cancelling")
    check(sword.visible and not d.cursor_sprite.visible, "the cancelled item is not back in its cell")
    click(at(3, 3))
    click(at(3, 3))
    check(d.held_entity is None, "a click on the source cell did not cancel")
    tinted = [(x, y) for y in range(6) for x in range(8) if rgba(d.color_layer.at(x, y)) != d.SLOT_COLOR]
    equal(tinted, [], "the cells still highlighted after cancelling")
    middle = d.status.x + d.status.w / 2
    check(abs(middle - 512) <= 1, "the status is centred at x=%r" % middle)


def near(got, expected, what, tolerance=0.01):
    return check(abs(got - expected) <= tolerance, "%s is %r, expected %r" % (what, got, expected))


@driver
def demo_animation_chain(d):
    xy = lambda frame: (round(frame.x, 2), round(frame.y, 2))

    # 1: a chain runs its steps one after the other, then calls back.
    key("1")
    equal(d.status.text, "Running: Sequential Chain", "the status after 1")
    wait(0.65)   # the first step (0.5 s) is over, the delay (0.3 s) is not
    equal(xy(d.chain_frame), (200, 130), "the chain's frame after its first step")
    wait(0.8)    # in the second move
    check(130 < d.chain_frame.y <= 200 and d.chain_frame.x == 200,
          "the chain's frame in its second move is at %r" % (xy(d.chain_frame),))
    wait(1.0)
    equal(xy(d.chain_frame), (50, 200), "the chain's frame at the end")
    equal(d.status.text, "Chain complete!", "the status when the chain ends")
    check(not d.running["chain"].running, "the finished chain reports running")

    # Started again while it runs, it starts over (one chain, not two).
    key("1")
    wait(0.3)
    key("1")
    wait(0.65)
    equal(xy(d.chain_frame), (200, 130), "the restarted chain's frame after its first step")
    wait(1.9)
    equal(xy(d.chain_frame), (50, 200), "the restarted chain's frame at the end")

    # 2: a group runs its animations together.
    key("2")
    wait(0.5)
    frame = d.group_frame
    check(350 < frame.x < 500 and 60 < frame.w < 100 and 60 < frame.h < 100,
          "half way, the group's frame is at x=%r, %rx%r" % (frame.x, frame.w, frame.h))
    check(d.status.text == "Running: Parallel Group", "the group called back early: %r" % d.status.text)
    wait(0.6)
    equal((xy(frame), frame.w, frame.h), ((500, 130), 100, 100), "the group's frame at the end")
    equal(rgb(frame.fill_color), d.GROUP_END_COLOR, "the group's frame's colour at the end")
    equal(d.status.text, "Group complete!", "the status when the group ends")

    # 3: callback steps run between the animations.
    key("3")
    equal(d.callback_counter.text, "Callbacks: 1", "the counter right after 3")
    wait(0.4)
    equal(d.callback_counter.text, "Callbacks: 2", "the counter after the first move")
    wait(1.0)
    equal(d.callback_counter.text, "Callbacks: 5", "the counter at the end")
    equal(d.status.text, "Callback demo complete! (5 callbacks)", "the status when the callbacks end")
    equal(xy(d.callback_frame), (650, 200), "the callback demo's frame at the end")

    # 4: a looping chain goes on until R.
    key("4")
    # The engine carries a step's leftover time into the next (#797), so no frame sits
    # exactly on a turning point: look for "nearly there".
    until(lambda: d.loop_frame.x > 245, 1.2, "the looping frame did not reach x=250")
    until(lambda: d.loop_frame.x < 150, 0.8, "the looping frame did not turn back")
    until(lambda: d.loop_frame.x < 55, 1.0, "the looping frame did not come back to x=50")
    until(lambda: d.loop_frame.x > 150, 0.8, "the loop did not start over")
    check(d.running["loop"].running, "the loop does not report running")

    # 5: a chain of groups.
    key("5")
    wait(0.55)
    equal([f.y for f in d.combined_frames], [450, 450, 450], "the combined frames' y after the first group")
    wait(0.7)
    equal([f.x for f in d.combined_frames], [320, 420, 520], "the combined frames' x after the second group")
    wait(1.1)
    equal([xy(f) for f in d.combined_frames], [(350, 330), (420, 330), (490, 330)],
          "the combined frames at the end")
    equal(d.status.text, "Combined demo complete!", "the status when the combined demo ends")

    # 6: the helpers: shake, pulse, fade out, then fade in while sliding in.
    key("6")
    frame = d.helpers_frame
    until(lambda: frame.x < 752, 0.2, "shake() did not move the frame left")
    until(lambda: frame.x > 768, 0.3, "shake() did not move the frame right")
    centred = lambda: abs(frame.x + frame.w / 2 - 790) < 0.5 and abs(frame.y + frame.h / 2 - 370) < 0.5
    until(lambda: frame.w > 88 and frame.h > 88 and centred(), 1.0,
          "pulse() did not grow the frame around its centre")
    until(lambda: 0 < frame.opacity < 0.9, 1.2, "fade_out() did not start fading the frame out")
    equal((xy(frame), frame.w, frame.h), ((760, 340), 60, 60), "the frame after shake() and pulse()")
    # fade_in() starts from 0 and slide_in_from_left() from 60 px to the left, together.
    until(lambda: frame.x < 712 and frame.opacity < 0.2, 0.6, "fade_in() + slide_in_from_left() did not start")
    until(lambda: 0.2 < frame.opacity < 1 and 710 < frame.x < 760, 0.4,
          "fade_in() and slide_in_from_left() do not run together")
    wait(0.6)
    equal((xy(frame), frame.opacity), ((760, 340), 1.0), "the frame at the end of the helpers demo")
    equal(d.status.text, "Helpers demo complete!", "the status when the helpers end")

    # R stops what is running (the loop, and a chain started just now) and puts everything back.
    key("1")
    wait(0.2)
    key("r")
    equal(d.status.text, "All animations reset", "the status after R")
    home = [(name, xy(frame)) for name, frame, origin in d.demo_frames if xy(frame) != origin]
    equal(home, [], "the frames not back at their origin after R")
    equal((d.group_frame.w, d.group_frame.h, rgb(d.group_frame.fill_color)), (60, 60, d.GROUP_START_COLOR),
          "the group's frame after R")
    equal(d.callback_counter.text, "Callbacks: 0", "the counter after R")
    wait(1.5)
    home = [(name, xy(frame)) for name, frame, origin in d.demo_frames if xy(frame) != origin]
    equal(home, [], "the frames that moved after R")
    equal(d.status.text, "All animations reset", "the status a while after R")


@driver
def demo_rotation(d):
    names = [name for name, element in d.elements]
    equal(names, ["Frame", "Sprite", "Caption", "Origin Demo"], "the rotatable elements")
    angles = lambda: [round(element.rotation, 3) for name, element in d.elements]
    labels = lambda: [label.text for label, x in d.angle_labels]
    equal(angles(), [0, 0, 0, 0], "the angles at start")
    wait(0.2)
    equal(angles(), [0, 0, 0, 0], "the angles a moment later, with auto-rotation off")

    # Left/Right turn the selected element by 15 degrees; 1-4 select.
    key("right")
    key("right")
    equal(angles(), [30, 0, 0, 0], "the angles after two Rights")
    equal(labels()[0], "30.0\u00b0", "the frame's angle label")
    key("left")
    key("left")
    key("left")
    equal(angles(), [345, 0, 0, 0], "the angles after three Lefts")

    # The frame's children turn with it (#812); its upright sibling follows its top edge unturned.
    frame1, tag, inner = d.rotating_frame, d.upright_tag, d.rotating_frame.children[0]
    key("left")
    key("left")
    key("left")
    equal(angles()[0], 300, "the frame turned to 300")
    c = inner.to_global((50, 50))
    check(abs(c.x - frame1.x) < 0.01 and abs(c.y - frame1.y) < 0.01,
          "the centred child turns about the frame's centre: %r" % (tuple(c),))
    corner = inner.to_global((0, 0))
    check(abs(corner.y - (frame1.y - 50 * (math.cos(math.radians(300)) + math.sin(math.radians(300))))) < 0.01,
          "the child's corner turned with the frame: %r" % (tuple(corner),))
    top = frame1.to_global((100, -20))
    equal((round(tag.x, 3), round(tag.y, 3)), (round(top.x, 3), round(top.y, 3)), "the upright tag follows the top edge")
    equal(tag.rotation, 0, "the tag stays upright")
    for _ in range(3):
        key("right")
    for number, name in enumerate(names, 1):
        key(str(number))
        equal(d.selected_label.text, "Selected: " + name, "the selection after %d" % number)
        key("right")
    equal(angles(), [0, 15, 15, 15], "the angles after turning each element")
    equal(labels(), ["0.0\u00b0", "15.0\u00b0", "15.0\u00b0", "15.0\u00b0"], "the angle labels")

    # O gives the fourth frame its next origin, without moving it.
    frame = d.origin_frame
    equal(d.origin_name_label.text, "Origin: Top-Left", "the origin at start")
    for expected, origin in (("Top-Center", (200, 0)), ("Top-Right", (400, 0)), ("Center-Left", (0, 100)),
                             ("Center", (200, 100))):
        key("o")
        equal(d.origin_name_label.text, "Origin: " + expected, "the origin's name after O")
        equal((frame.origin.x, frame.origin.y), origin, "the frame's origin")
        equal((frame.x - frame.origin.x, frame.y - frame.origin.y), d.origin_home,
              "where the unrotated frame lies with origin " + expected)

    # A turns everything, at the speed Up/Down set (45 degrees a second to start with).
    key("r")
    equal(angles(), [0, 0, 0, 0], "the angles after R")
    equal(d.origin_name_label.text, "Origin: Top-Left", "the origin after R")
    key("a")
    equal(d.auto_label.text, "Auto-rotate: On", "the auto-rotation label after A")
    wait(1.0)
    turned = angles()
    check(all(35 < a < 55 for a in turned) and len(set(turned)) == 1, "after a second at 45/s: %r" % turned)
    equal(labels()[1], "%.1f\u00b0" % d.elements[1][1].rotation, "the sprite's angle label while turning")
    key("up")
    key("up")
    equal(d.speed_label.text, "Speed: 75\u00b0/sec", "the speed after two Ups")
    wait(1.0)
    faster = angles()[0] - turned[0]
    check(65 < faster < 85, "a second at 75/s turned %r degrees" % faster)
    key("down")
    equal(d.speed_label.text, "Speed: 60\u00b0/sec", "the speed after Down")
    key("a")
    equal(d.auto_label.text, "Auto-rotate: Off", "the auto-rotation label after a second A")
    stopped = angles()
    wait(0.3)
    equal(angles(), stopped, "the angles after auto-rotation was turned off")


# ---- Small Apps ---------------------------------------------------------------------------

@driver
def demo_responsive(d):
    window = mcrfpy.window
    equal(tuple(window.game_resolution), (1280, 720), "the game resolution at start (preset 1)")
    # 2-4 change the game resolution and rebuild the layout in a new scene.
    for name, size in (("2", (1024, 768)), ("4", (720, 1280)), ("3", (1260, 540))):
        key(name)
        steps(2)
        equal(tuple(window.game_resolution), size, "the game resolution after %s" % name)
        check(mcrfpy.current_scene is d.scene, "%s did not make the rebuilt scene current" % name)
        equal(app.bar.y, size[1] - cookbook.BAR_HEIGHT, "the launcher's bar after %s (bottom edge)" % name)
        equal(app.bar.w, size[0], "the launcher's bar width after %s" % name)
    # S cycles the scaling mode.
    equal(window.scaling_mode, "fit", "the scaling mode at start")
    key("s")
    steps(2)
    equal(window.scaling_mode, "stretch", "the scaling mode after S")
    labels = [c.text for c in d.ui if isinstance(c, mcrfpy.Caption)]
    check(any("(1260x540)  scaling: stretch" in t for t in labels), "the label does not name the mode: %r" % labels)


@driver
def demo_native_widgets(d):
    scene = mcrfpy.current_scene
    # The command line has the focus: typing and Enter run a command into the log.
    check(scene.focused is d.command, "the command line is not focused at start: %r" % scene.focused)
    automation.typeText("roll")
    key("enter")
    check("> roll" in d.log.text and "You roll a " in d.log.text, "roll did not reach the log: %r" % d.log.text)
    equal(d.command.text, "", "the command line after an accepted command")
    key("up")
    equal(d.command.text, "roll", "Up recalls the last command")
    d.command.text = ""
    key("enter")
    check(d.log.text.count("> ") == 1, "an empty line was run")

    # Inventory: a click selects, a right click uses, the box equips, the chest opens.
    tree = d.tree
    pad = mcrfpy.theme.padding
    cw, ch = tree.cell_size.x, tree.cell_size.y

    def row(r, col=14):
        p = tree.to_global((pad + (col + 0.5) * cw, pad + (r + 0.5) * ch))
        return point(p.x, p.y)

    click(row(2))
    check(tree.selected is d.potion and scene.focused is tree, "a click on Potion: %r" % tree.selected)
    click(row(2), button="right")
    check("You use the Potion." in d.log.text, "a right click did not use the Potion")
    click(row(2, col=4))
    check(d.potion.checked is True and "Potion equipped." in d.log.text, "the check box did not equip")
    click(row(3, col=0))
    check(tree.expanded(d.chest) and [n.text for n in d.chest.children] == ["Gold", "Key"],
          "the chest's arrow did not open it")
    healthy("after the inventory")

    # Script: a click focuses the editor, Ctrl+Enter checks it.
    click(center(d.editor))
    check(scene.focused is d.editor, "a click on the editor did not focus it")
    automation.keyDown("ctrl"); key("enter"); automation.keyUp("ctrl")
    check("Script OK: 4 lines." in d.log.text, "Ctrl+Enter did not check the script: %r" % d.log.text[-200:])
    d.editor.text = "def broken(:\n"
    automation.keyDown("ctrl"); key("enter"); automation.keyUp("ctrl")
    check("SyntaxError" in d.log.text, "a broken script was not reported")

    # Toolbar: a press keeps the focus where it is; toggles flip the log colour and the theme.
    click(center(d.colour))
    check(d.colour.toggled and d.log.color is False, "the colour toggle")
    check(scene.focused is d.editor, "a toolbar press moved the focus to %r" % scene.focused)
    accent = mcrfpy.theme.accent
    click(center(d.warm))
    check(mcrfpy.theme.accent != accent, "the warm toggle did not change mcrfpy.theme")
    automation.moveTo(center(d.clear))
    wait(0.6)
    check(d.clear.tooltip_shown, "no tooltip after hovering the clear button")
    click(center(d.clear))
    check(d.log.text.strip() == "", "the clear button did not clear the log")

    # Panels: a right click on a title bar folds it, a title-bar drag moves it.
    bar = point(d.inventory.x + 120, d.inventory.y + d.inventory.title_height / 2)
    click(bar, button="right")
    check(d.inventory.minimized, "a right click on the title bar did not fold the panel")
    click(bar, button="right")
    x0 = d.inventory.x
    automation.mouseDown(bar)
    automation.moveTo((bar[0] - 40, bar[1] + 10))
    automation.mouseUp((bar[0] - 40, bar[1] + 10))
    equal(d.inventory.x, x0 - 40, "the panel's x after a title-bar drag")


@driver
def demo_calculator(d):
    game = app.session.namespace["game_scene"]
    check(mcrfpy.current_scene is game.scene, "the demo does not start on its game scene")
    # Tab is the boss key: to the calculator, and back.
    key("tab")
    steps(2)
    check(mcrfpy.current_scene is d.scene, "Tab did not switch to the calculator")
    check(app.bar.parent is not None, "the launcher's bar did not follow to the calculator scene")
    # Keys type an expression; Enter evaluates it.
    for name in ("1", "2", "add", "3"):
        key(name)
    equal(d.expr_display.text, "12+3", "the expression typed on the keyboard")
    key("enter")
    equal(d.result_display.text, "15", "the result after Enter")
    key("backspace")
    equal(d.expr_display.text, "12+", "the expression after Backspace")
    key("c")
    equal((d.expr_display.text, d.result_display.text), ("", "0"), "the display after C")
    # The buttons do the same with the mouse.
    by_label = {b.text: b for b in d.buttons}
    for label in ("7", "*", "6", "="):
        click(center(by_label[label].frame))
    equal(d.result_display.text, "42", "the result of 7 * 6 clicked on the buttons")
    key("tab")
    steps(2)
    check(mcrfpy.current_scene is game.scene, "Tab did not switch back to the game scene")


@driver
def demo_dialogue(d):
    box = d.dialogue_box
    greeting = d.dialogue_tree["greeting"]
    equal(d.choice_list.choices, [c[0] for c in greeting["choices"]], "the choices at start")
    # The text is typed out; Space shows all of it at once.
    check(not box.is_complete, "the greeting is complete at once: no typewriter")
    key("space")
    check(box.is_complete, "Space did not finish the typewriter")
    # 3 picks the rude answer: the NPC's mood and trust change, the dialogue moves on.
    trust = d.npc.trust
    key("3")
    steps(2)
    rude = d.dialogue_tree["rude_response"]
    equal(d.npc.dialogue_state, "rude_response", "the dialogue state after choice 3")
    equal(d.npc.mood, rude["mood"], "the NPC's mood")
    equal(d.npc.trust, max(0, min(100, trust + rude["trust_change"])), "the NPC's trust")
    equal(d.trust_value.text, str(d.npc.trust), "the trust shown")
    equal(d.mood_display.text, rude["mood"].capitalize(), "the mood shown")
    equal(d.choice_list.choices, [c[0] for c in rude["choices"]], "the choices after choice 3")
    # Down and Enter take the second choice; the typewriter finishes on its own.
    key("down")
    key("enter")
    steps(2)
    equal(d.npc.dialogue_state, rude["choices"][1][1], "the dialogue state after Down, Enter")
    until(lambda: box.is_complete, 15, "the typewriter never finished")
    # R starts over.
    key("r")
    steps(2)
    equal((d.npc.dialogue_state, d.npc.mood, d.npc.trust), ("greeting", "neutral", 50), "the NPC after R")


# ---- run them ------------------------------------------------------------------------------

app = cookbook.main()
steps(2)
demos = [entry for entry in app.entries if entry.kind == "demo"]
only = os.environ.get("MCRF_COOKBOOK_ONLY")   # one demo by name, while working on it
if only:
    demos = [entry for entry in demos if entry.name == only]
    DRIVERS = {only: DRIVERS[only]}
names = [entry.name for entry in demos]

context = "manifest"
equal(sorted(DRIVERS), sorted(names), "the demos with a driver in this test (the manifest's are expected)")
check(len(names) == len(set(names)) and names, "the manifest's demos are %r" % names)

for current in demos:
    context = current.name
    if current.name not in DRIVERS:
        continue
    if not check(app.launch(current), "did not start: %s" % app.last_error):
        continue
    steps(5)
    if healthy("after starting"):
        namespace = app.session.namespace
        demo = namespace.get("demo")
        if check(demo is not None, "the demo's module has no `demo` global"):
            check(mcrfpy.current_scene is not app.menu, "the menu is still the current scene")
            try:
                DRIVERS[current.name](demo)
            except Exception:
                check(False, "the driver raised:\n" + traceback.format_exc())
            if healthy("after its interactions") and SHOTS:
                automation.screenshot(os.path.join(SHOTS, current.name + ".png"))
            del demo, namespace
    automation.moveTo((2, 2))
    key("escape")
    steps(2)
    check(app.running is None, "Esc left %r running" % app.running)
    check(app.last_error is None, "after Esc the launcher reports: %s" % app.last_error)
    check(mcrfpy.current_scene is app.menu, "after Esc the current scene is %r" % mcrfpy.current_scene)
    check(mcrfpy.mouse.capture is None, "after Esc the mouse is captured by %r" % mcrfpy.mouse.capture)

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("PASS: %d demos driven through the launcher" % len(demos))
sys.exit(0)
