"""#730 (native console): the developer tools' native state, read through _mcrf_testhooks.

console_state() reports plain data (never a wrapper): the log's text and the bytes of the last
run (SGR included), the input line, the block, the prompt, the history, the font size, the
title-bar buttons' rects and how many live Python wrappers the tools' parts have (always 0).
Runs headless with set_dev_console(True); input through automation inside a Timer callback.
"""
import sys

import _mcrf_testhooks as hooks
import mcrfpy
from mcrfpy import automation

errors = []


def check(cond, msg):
    print(("  ok: " if cond else "  FAIL: ") + msg)
    if not cond:
        errors.append(msg)


def st():
    return hooks.console_state()


def con():
    return hooks.console_state()["console"]


def tap(name):
    automation.keyDown(name)
    automation.keyUp(name)


def grave():
    tap("`")


def click_rect(rect, dx=0.5, dy=0.5):
    x, y, w, h = rect
    automation.click((x + w * dx, y + h * dy))


scene = mcrfpy.Scene("t730_native")
keys = []
scene.on_key = lambda k, s: keys.append(k.name)
mcrfpy.current_scene = scene
mcrfpy.set_dev_console(True)
check(st()["console"] is None, "nothing is built before the console is first opened")
timers_before = len(mcrfpy.timers)
results = {}


import os
import tempfile

shot_dir = tempfile.mkdtemp(prefix="native730_", dir=os.getcwd())


def png(name):
    with open(os.path.join(shot_dir, name), "rb") as fh:
        return fh.read()


def scenario(timer, runtime):
    timer.stop()
    hooks.window_image(os.path.join(shot_dir, "win_closed.png"))
    automation.screenshot(os.path.join(shot_dir, "shot_closed.png"))
    grave()
    hooks.window_image(os.path.join(shot_dir, "win_open.png"))
    automation.screenshot(os.path.join(shot_dir, "shot_open.png"))
    check(png("win_closed.png") == png("shot_closed.png"), "window_image is the screenshot while no tool is open")
    check(png("shot_open.png") == png("shot_closed.png"), "the screenshot does not have the console")
    check(png("win_open.png") != png("win_closed.png"), "the window does (window_image differs with the console open)")
    c = con()
    check(c["visible"] and c["focused"] and c["focus"] == "input", f"the hotkey opens it, input focused: {c['focus']}")
    check(c["log"].startswith("McRogueFace ") and "Python 3." in c["log"].splitlines()[0],
          f"one banner line: {c['log'].splitlines()[:1]}")
    check(c["title"] == f"Console {st()['font_size']}px", f"the size is in the title: {c['title']}")
    check(st()["wrappers"] == 0, "no part has a Python wrapper")
    # ---- echo, coloured traceback ----------------------------------------------------------
    automation.typewrite("1/0\n")
    c = con()
    check(">>> 1/0" in c["log"], "the line is echoed after the prompt")
    check("\x1b[33m>>> 1/0" in c["last_run"], "the echo is ANSI yellow")
    check("\x1b[" in c["last_run"].split("1/0", 1)[1], "the traceback carries SGR (coloured)")
    lines = c["log"].splitlines()
    tb = lines.index("Traceback (most recent call last):")
    check('File "<console>"' in lines[tb + 1], f"the first frame is the user's code: {lines[tb + 1]!r}")
    # ---- stderr red -----------------------------------------------------------------------------
    automation.typewrite("import sys; _ = sys.stderr.write('oops\\n')\n")
    check("\x1b[31moops\n" in con()["last_run"], f"stderr without its own colours is red: {con()['last_run']!r}")
    # ---- the block ---------------------------------------------------------------------------
    automation.typewrite("if True:\n")
    c = con()
    check(c["prompt"] == "... " and c["block"] == ["if True:"], f"an incomplete statement: {c['prompt']!r} {c['block']}")
    automation.typewrite("    zz = 3\n")
    automation.typewrite("\n")
    c = con()
    check(c["prompt"] == ">>> " and c["block"] == [], "an empty line ends the block")
    check("... " in c["log"], "block lines are echoed after '... '")
    # ---- Tab, Ctrl+C --------------------------------------------------------------------------
    tap("tab")
    check(con()["input"] == "    ", f"Tab inserts four spaces: {con()['input']!r}")
    automation.typewrite("abc")
    automation.hotkey("ctrl", "c")
    c = con()
    check(c["input"] == "" and "    abc^C" in c["log"], f"Ctrl+C with nothing selected clears the line: {c['input']!r}")
    automation.typewrite("if True:\n")
    automation.hotkey("ctrl", "c")
    check(con()["block"] == [] and con()["prompt"] == ">>> ", "and the block")
    # ---- history -----------------------------------------------------------------------------
    hist = con()["history"]
    check(hist[-1] == "if True:" and "1/0" in hist and "" not in hist, f"history: {hist}")
    # ---- PageUp / PageDown scroll the log; running a command jumps to the bottom -------------
    automation.typewrite("for i in range(200): print(i)\n")
    automation.typewrite("\n")
    tap("pageup")
    check(con()["log_scroll"] > 0, f"PageUp scrolls the log back: {con()['log_scroll']}")
    automation.typewrite("1\n")
    check(con()["log_scroll"] == 0, "running a command jumps to the bottom")
    # ---- a click on the log focuses it; typing goes to the input line -------------------------
    click_rect(con()["log_rect"], 0.5, 0.3)
    check(con()["focus"] == "log", f"a click on the log focuses it: {con()['focus']}")
    automation.typewrite("k")
    c = con()
    check(c["input"] == "k" and c["focus"] == "input", f"text typed at the log goes to the input: {c['input']!r} {c['focus']}")
    automation.hotkey("ctrl", "c")
    # ---- font size buttons --------------------------------------------------------------------
    size0 = st()["font_size"]
    b = st()["buttons"]
    click_rect(b["console:\u2295"])
    check(st()["font_size"] == size0 + 2 and con()["title"] == f"Console {size0 + 2}px",
          f"the larger button: {st()['font_size']} {con()['title']}")
    check(con()["focus"] == "input", "a title-bar button leaves the focus in the input")
    click_rect(st()["buttons"]["console:\u2296"])
    click_rect(st()["buttons"]["console:\u2296"])
    check(st()["font_size"] == size0 - 2, "the smaller button")
    for _ in range(20):
        click_rect(st()["buttons"]["console:\u2296"])
    check(st()["font_size"] == 8, f"clamped at 8: {st()['font_size']}")
    for _ in range(20):
        click_rect(st()["buttons"]["console:\u2295"])
    check(st()["font_size"] == 32, f"clamped at 32: {st()['font_size']}")
    # ---- colour toggle -------------------------------------------------------------------------
    click_rect(st()["buttons"]["console:\u25d0"])
    check(con()["colour"] is False, "the colour button turns the display plain")
    click_rect(st()["buttons"]["console:\u25d0"])
    check(con()["colour"] is True, "and back")
    # ---- the code editor ------------------------------------------------------------------------
    click_rect(st()["buttons"]["console:\u270e"])
    e = st()["editor"]
    res = mcrfpy.window.resolution
    W, H = res[0], res[1]
    check(e["visible"] and e["focused"] and e["syntax"] == "python", f"the console's edit button opens the editor, focused, Python colours on: {e}")
    check(e["pos"] == (round(W * 0.2), round(H * 0.45)) and e["size"] == (round(W * 0.6), round(H * 0.4)),
          f"first geometry 20%/45%, 60% x 40%: {e['pos']} {e['size']}")
    keys.clear()
    tap("f5")
    check(keys == [], f"the focused editor swallows F5: {keys}")
    import __main__
    automation.typewrite("w = 0\nw += 2")
    automation.hotkey("ctrl", "enter")
    log = con()["log"]
    check(getattr(__main__, "w", None) == 2, f"Ctrl+Enter runs the text once: w == {getattr(__main__, 'w', None)}")
    check(st()["editor"]["text"] == "w = 0\nw += 2", f"the text stays after a run: {st()['editor']['text']!r}")
    check(">>> w = 0" in log and "... w += 2" in log, "the run is echoed line by line in the console")
    check(con()["history"][-1] != "w += 2", "an editor run is not added to the input line's history")
    click_rect(st()["buttons"]["editor:\u25b6"])
    check(__main__.w == 2, "the run button runs it again (w = 0; w += 2)")
    click_rect(st()["buttons"]["editor:\u00b6"])
    check(st()["editor"]["syntax"] == "", "the syntax button turns colours off")
    click_rect(st()["buttons"]["editor:\u00b6"])
    check(st()["editor"]["syntax"] == "python", "and on")
    before = st()["editor"]["text"]
    click_rect(st()["buttons"]["editor:\u232b"])
    check(st()["editor"]["text"] == "", "the clear button empties the editor")
    automation.hotkey("ctrl", "z")
    check(st()["editor"]["text"] == before, f"and Ctrl+Z brings the text back: {st()['editor']['text']!r}")
    click_rect(st()["buttons"]["console:\u270e\u2192"])
    e = st()["editor"]
    check(e["text"] == con()["log"] and "w += 2" in e["text"] and e["focused"],
          "the send button puts all of the log in the editor and focuses it")
    automation.hotkey("ctrl", "z")
    check(st()["editor"]["text"] == before, "the send is one undoable edit")
    tap("escape")
    check(not st()["owns_focus"] and st()["editor"]["visible"], "Esc in the editor releases the focus; it stays open")
    grave()                          # focus the console
    grave()                          # hide it: the editor goes too, still open
    e = st()["editor"]
    check(not e["visible"] and e["open"], f"hiding the console hides the editor (still open): {e['visible']} {e['open']}")
    grave()
    check(st()["editor"]["visible"] and con()["focus"] == "input", "showing the console brings the editor back")
    click_rect(st()["buttons"]["editor:\u2715"])
    e = st()["editor"]
    check(not e["visible"] and not e["open"] and con()["visible"], "the editor's close button closes it alone")
    W1 = st()["wrappers"]
    check(W1 == 0, f"no editor part has a wrapper: {W1}")
    # ---- clear ---------------------------------------------------------------------------------
    click_rect(st()["buttons"]["console:\u232b"])
    check(con()["log"].strip() == "", f"the clear button empties the log: {con()['log'][:60]!r}")
    # ---- N3: a widget fault goes to the log and stderr, never fails the run --------------------
    hooks.console_fault("input")
    check("forced fault" in con()["log"], "a fault of the input widget is shown in the log")
    hooks.console_fault("log")      # the log failing: stderr only
    # ---- Esc releases the focus; the close button hides, state kept --------------------------
    tap("escape")
    check(not con()["focused"] and con()["visible"] and not st()["owns_focus"], "Esc: unfocused, still open")
    automation.typewrite("1\n")     # reaches the game, not the console
    click_rect(st()["buttons"]["console:\u2715"])
    c = con()
    check(not c["visible"] and "forced fault" in c["log"], "the close button hides it; the log is kept")
    check(st()["ticking"] is False, "nothing ticks while every tool is hidden")
    grave()
    c = con()
    check(c["visible"] and c["focus"] == "input" and c["history"][-1] == "1", "reopened with its history")
    check(st()["wrappers"] == 0, "still no wrapper for any part")
    # ---- output another thread writes later reaches the log -----------------------------------
    automation.typewrite("import sys, threading as _th; _s = sys.stdout\n")
    automation.typewrite("_bg = _th.Thread(target=lambda: [_s.write('bg%d\\n' % i) for i in range(300)]); _bg.start()\n")
    grave()
    results["done"] = True


mcrfpy.Timer("t730_native_go", scenario, 10)
for _ in range(10):
    mcrfpy.step(0.02)
    if results.get("done"):
        break
check(results.get("done"), "the scenario ran to the end")
import __main__ as _m
_m._bg.join(10)
grave()                                # reopening drains what the thread wrote while it was closed
check(not _m._bg.is_alive() and "bg299" in con()["log"] and "bg0" in con()["log"],
      "everything a background thread wrote to the console's stdout reached the log")
_m._bg2 = _th2 = __import__("threading").Thread(target=lambda: [_m._s.write("late%d\n" % i) for i in range(100)])
_th2.start()
_th2.join(10)
for _ in range(3):
    mcrfpy.step(0.02)                  # open: the DevTools clock drains it
check("late99" in con()["log"], "while the console is open, the clock drains another thread's output")
grave()

# ---- the explorer ----------------------------------------------------------------------------
class Grumpy(mcrfpy.Frame):
    def __repr__(self):
        raise ValueError("no repr for you")


xs = mcrfpy.Scene("x730_scene")
grumpy = Grumpy(pos=(5, 5), size=(20, 20), name="grumpy")
xs.children.append(grumpy)
xs.children.append(mcrfpy.Panel(pos=(100, 100), size=(200, 120), title="userpanel"))
mcrfpy.current_scene = xs
xr = {}


def rows():
    """The model's rows through the view's expansion (live; the view shows them after a refresh)."""
    return st()["explorer"]["rows"]


def row_index(label):
    return next(i for i, r in enumerate(rows()) if r[1] == label)


def click_row(i, button="left", on_check=False):
    x, y, w, h = st()["explorer"]["tree_rect"]
    cw, rh = st()["explorer"]["cell"]
    depth = rows()[i][0]
    px = x + (depth * 2 + 2.5) * cw if on_check else x + w * 0.7   # the check box: after indent + expander
    automation.click((px, y + rh * (i + 0.5)), button=button)


def explorer_scenario(timer, runtime):
    timer.stop()
    grave()                                              # the console, for the ≡ button
    click_rect(st()["buttons"]["console:\u2261"])
    x = st()["explorer"]
    check(x["visible"] and not x["focused"] and con()["focus"] == "input",
          f"the console's explorer button opens the explorer, the focus stays: {x['focused']}")
    labels = [r[1] for r in x["rows"]]
    nscenes = len([r for r in x["rows"] if r[0] == 0])
    check(x["title"] == f"Explorer: {nscenes} scenes", f"the scene count is in the title: {x['title']}")
    check(not any(l in ("Console", "Editor") or "Explorer" in l for l in labels) and all("Console" not in l for l in labels),
          "no tool panel is in the tree")
    check('Frame "grumpy"' in labels and any(l.startswith("Panel") for l in labels), f"the scene's drawables are rows: {labels}")
    res = mcrfpy.window.resolution
    check(x["pos"] == (res[0] - 360, 10) and x["size"][0] == 350, f"first geometry: {x['pos']} {x['size']}")
    # selection -> detail
    click_row(row_index('Frame "grumpy"'))
    d = st()["explorer"]["detail"]
    check("repr raised ValueError" in d and "no repr for you" in d, f"a raising __repr__ shows as text: {d!r}")
    check(st()["explorer"]["focused"], "a click on a row focuses the explorer")
    click_row(next(i for i, r in enumerate(rows()) if r[1].startswith("Panel")))
    tap("right")                                         # expand the Panel: its parts
    part = next(i for i, r in enumerate(rows()) if r[0] == 2)   # a Panel part: C++ only
    click_row(part)
    d = st()["explorer"]["detail"]
    check("0x" in d and "pos=(" in d, f"a drawable with no wrapper: the C++ description: {d!r}")
    check(st()["wrappers"] == 0, "selecting rows made no wrapper for a tool part")
    # the check box
    gi = row_index('Frame "grumpy"')
    click_row(gi, on_check=True)
    check(grumpy.visible is False, "a click on the check box hides the drawable")
    click_row(gi, on_check=True)
    check(grumpy.visible is True, "and shows it")
    # right click activates: _x
    click_row(gi, button="right")
    import __main__
    check(getattr(__main__, "_x", None) is grumpy, "a right click on a drawable row binds _x")
    check("_x = <repr raised ValueError" in con()["log"], f"and echoes it in the console: {con()['log'][-200:]!r}")
    # refresh: ↻ shows a new drawable; auto refresh is on
    xs.children.append(mcrfpy.Frame(pos=(0, 0), size=(5, 5), name="late"))
    click_rect(st()["buttons"]["explorer:\u21bb"])
    check('Frame "late"' in [r[1] for r in rows()], "the refresh button re-reads the tree")
    check(st()["explorer"]["auto"] is True, "auto refresh starts on")
    click_rect(st()["buttons"]["explorer:\u2611"])
    check(st()["explorer"]["auto"] is False, "the auto button turns it off")
    xr["view_rows"] = st()["explorer"]["view_rows"]
    xs.children.append(mcrfpy.Frame(pos=(0, 0), size=(5, 5), name="later"))
    xr["phase1"] = True


def explorer_scenario2(timer, runtime):
    timer.stop()
    check(st()["explorer"]["view_rows"] == xr["view_rows"],
          f"with auto refresh off, the tree waits for the button: {st()['explorer']['view_rows']} rows, was {xr['view_rows']}")
    click_rect(st()["buttons"]["explorer:\u2611"])
    check(st()["explorer"]["auto"] is True, "and on again")
    xs.children.append(mcrfpy.Frame(pos=(0, 0), size=(5, 5), name="latest"))
    xr["phase2"] = True


def explorer_scenario3(timer, runtime):
    timer.stop()
    check(st()["explorer"]["view_rows"] == xr["view_rows"] + 2,
          f"with auto refresh on, new drawables appear within a second: {st()['explorer']['view_rows']} rows, was {xr['view_rows']}")
    click_rect(st()["buttons"]["explorer:\u2715"])
    check(not st()["explorer"]["visible"], "the close button hides the explorer")
    check(st()["ticking"] is st()["console"]["visible"], "the clock ticks only while a tool is shown")
    check(st()["wrappers"] == 0, "no tool part has a wrapper")
    xr["done"] = True


mcrfpy.Timer("t730_x1", explorer_scenario, 10)
for _ in range(5):
    mcrfpy.step(0.02)
    if xr.get("phase1"):
        break
mcrfpy.Timer("t730_x2", explorer_scenario2, 700)
for _ in range(60):
    mcrfpy.step(0.05)
    if xr.get("phase2"):
        break
mcrfpy.Timer("t730_x3", explorer_scenario3, 1200)
for _ in range(60):
    mcrfpy.step(0.05)
    if xr.get("done"):
        break
check(xr.get("done"), "the explorer scenario ran to the end")
check(len(mcrfpy.timers) == timers_before, "the tools made no Timer")

if errors:
    print(f"FAIL: {len(errors)} check(s)")
    sys.exit(1)
print("PASS")
sys.exit(0)
