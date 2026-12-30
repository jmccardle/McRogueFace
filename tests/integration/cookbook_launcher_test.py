"""#720: the default game is the cookbook launcher, and every entry of its menu works.

Starts the launcher as scripts/game.py does, then for EVERY entry of the shipped manifest,
through the menu's own key handler (select, Enter):

* the entry runs, puts a scene of its own on screen and stays up for 30 frames;
* the frame it draws is not blank and is not the menu;
* Esc (injected, whatever on_key the entry installed) brings the menu back;
* nothing of the entry is left: no timer, no animation, no playing audio, no registered
  scene, and every engine setting the launcher tracks is what it was.

A handful of entries are run a second time (snippets create scenes by fixed names), the
mouse path is exercised (click a category, click an entry, click the bar), and entries that
misbehave are injected: raise at start, raise in a callback, never show a scene, call
sys.exit(). Each must be reported, on screen and on stderr, and leave the menu running.

MCRF_COOKBOOK_SHOTS=<dir> also saves the menu and every entry as PNG files there.
"""
import io
import os
import sys
import tempfile

import mcrfpy
from mcrfpy import automation

from cookbook import launcher as cookbook

FRAMES = 30
MAX_WAIT = 150     # frames an entry may take to put its scene up (2.4 s: a 1 s fade and more)
DT = 0.016
SHOTS = os.environ.get("MCRF_COOKBOOK_SHOTS")
if SHOTS:
    SHOTS = os.path.abspath(SHOTS)
    os.makedirs(SHOTS, exist_ok=True)

failures = []


def check(ok, message):
    if not ok:
        failures.append(message)
        print("FAIL: " + message)
    return ok


def steps(n):
    for _ in range(n):
        mcrfpy.step(DT)


def key(name):
    automation.keyDown(name)
    automation.keyUp(name)


def shot(name=None):
    """The frame as drawn now, without the launcher's bar: RGBA bytes."""
    if SHOTS and name:
        automation.screenshot(os.path.join(SHOTS, name + ".png"))   # with the bar, to look at
    shown = app.running is not None and app.bar.visible
    if shown:
        key("f1")
        check(not app.bar.visible, "F1 did not hide the launcher's bar")
    data = mcrfpy.window.screenshot()
    if shown:
        key("f1")
        check(app.bar.visible, "F1 did not show the launcher's bar again")
    width, height = mcrfpy.window.resolution
    check(len(data) == width * height * 4, "screenshot is %d bytes, expected %dx%d RGBA"
          % (len(data), width, height))
    return data


def blank(body):
    return body == body[:4] * (len(body) // 4)


def engine_state():
    state = cookbook.EngineState()
    theme = {n: getattr(state.theme, n) for n in cookbook.EngineState.THEME}
    return (state.window, state.module, state.mouse, theme, state.exit_on_exception,
            state.excepthook, state.path, state.cwd, state.seed)


def clean(what):
    """The menu is current and nothing but the launcher is left in the engine."""
    ok = check(app.running is None, "%s: the launcher still reports %r running" % (what, app.running))
    ok &= check(mcrfpy.current_scene is app.menu,
                "%s: the current scene is %r, not the menu" % (what, mcrfpy.current_scene))
    names = sorted(t.name for t in mcrfpy.timers)
    ok &= check(names == [cookbook.WATCHDOG], "%s: timers left: %s" % (what, names))
    ok &= check(app.watchdog.active, "%s: the launcher's own timer is not running" % what)
    ok &= check(len(mcrfpy.animations) == 0,
                "%s: %d animation(s) left" % (what, len(mcrfpy.animations)))
    ok &= check(len(mcrfpy.animation_sequences) == 0,   # #797
                "%s: %d animation chain(s)/group(s) left" % (what, len(mcrfpy.animation_sequences)))
    scenes = sorted(s.name for s in mcrfpy.scenes)
    ok &= check(scenes == [cookbook.MENU_SCENE], "%s: scenes left registered: %s" % (what, scenes))
    # (audio is checked by cookbook_audio_test.py: this suite runs with audio off, where
    # nothing ever plays.)
    now = engine_state()
    ok &= check(sys.exit is cookbook.SYS_EXIT and mcrfpy.exit is cookbook.ENGINE_EXIT,
                "%s: sys.exit / mcrfpy.exit are still the launcher's" % what)
    for before, after in zip(baseline, now):
        ok &= check(before == after, "%s: engine state changed: %r -> %r" % (what, before, after))
    ok &= check(mcrfpy.mouse.capture is None,
                "%s: the mouse is still captured by %r" % (what, mcrfpy.mouse.capture))
    ok &= check(app.bar.parent is None, "%s: the launcher's bar is still in a scene" % what)
    return ok


def run_entry(entry, tag):
    """Select `entry` in the menu, press Enter, look at it, press Esc."""
    what = "%s %s (%s)" % (entry.kind, entry.name, tag)
    items = app.items(entry.category)
    app.select(entry.category, items.index(entry))
    check(app.selected is entry, "%s: select() chose %r" % (what, app.selected))
    key("enter")
    if not check(app.running is entry, "%s: Enter did not start it: %s" % (what, app.last_error)):
        return
    # A scene change with a transition shows in current_scene only when it ends.
    waited = 0
    while mcrfpy.current_scene is app.menu and app.running is entry and waited < MAX_WAIT:
        steps(1)
        waited += 1
    steps(FRAMES)
    if not check(app.running is entry and app.last_error is None,
                 "%s: stopped within %d frames: %s" % (what, waited + FRAMES, app.last_error)):
        return
    scene = mcrfpy.current_scene
    check(scene is not app.menu, "%s: the menu is still the current scene" % what)
    check(app.bar.parent is not None and app.bar.visible, "%s: the launcher's bar is not shown" % what)
    check(entry.title in app.bar_text.text and entry.source in app.bar_text.text,
          "%s: the bar says %r" % (what, app.bar_text.text))
    body = shot("%s_%s" % (entry.kind, entry.name) if tag == "first run" else None)
    check(not blank(body), "%s: draws a blank frame" % what)
    check(body != menu_body, "%s: draws the menu's frame" % what)
    key("escape")
    steps(2)
    clean(what + " after Esc")


# ---- start, as scripts/game.py does ----------------------------------------------------
app = cookbook.main()
check(cookbook.launcher is app, "main() did not set cookbook.launcher.launcher")
check(mcrfpy.current_scene is app.menu, "main() did not make the menu the current scene")
steps(2)
baseline = engine_state()
menu_body = shot("menu")
check(not blank(menu_body), "the menu draws a blank frame")
clean("at start")

entries = app.entries
check([(e.kind, e.name) for e in entries] == [(e.kind, e.name) for e in cookbook.load_manifest()],
      "the launcher's entries are not the manifest's")
check(len(entries) >= 30, "the manifest lists only %d entries" % len(entries))
check(os.path.isfile(app.selected.path), "the selected entry has no file")

# ---- the menu's keys ---------------------------------------------------------------------
first = app.categories[0]
key("down")
check(app.selected is app.items(first)[1], "Down did not select the second entry")
key("up"); key("up")
check(app.selected is app.items(first)[-1], "Up from the first entry did not wrap to the last")
key("right")
check(app.selected.category == app.categories[1], "Right did not select the second category")
key("left"); key("left")
check(app.selected.category == app.categories[-1], "Left from the first category did not wrap")
key("tab")
check(app.selected.category == first, "Tab did not select the next category")
check(shot() != menu_body, "moving the selection did not change the menu's frame")
app.select(0, 0)
check(shot() == menu_body, "the menu does not draw the same frame for the same selection")
if SHOTS:
    app.select(len(app.categories) // 2, 2)
    shot("menu_other")
    app.select(0, 0)

# ---- every entry ---------------------------------------------------------------------------
for entry in entries:
    run_entry(entry, "first run")

# ---- again: fixed scene names, timer names, module state -----------------------------------
again = {}
for entry in entries:
    again.setdefault(entry.kind, entry)                 # the first recipe, the first demo
    again.setdefault(entry.category, entry)             # and one of every category
for entry in again.values():
    run_entry(entry, "second run")

# ---- the mouse ---------------------------------------------------------------------------------
def center(drawable):
    origin = drawable.global_position
    return (int(origin.x + drawable.w / 2), int(origin.y + drawable.h / 2))

last = len(app.categories) - 1
automation.click(center(app.category_rows[last][0]))
check(app.selected_category == last, "a click on a category row did not select it")
steps(1)
row = app.entry_rows[last][1][0]
automation.click(center(row))
target = app.items(app.categories[last])[1]
if check(app.running is target, "a click on an entry row did not run it: %r" % app.running):
    steps(5)
    automation.click(center(app.bar))
    steps(2)
    clean("after a click on the bar")

# A press on a row released elsewhere selects, and does not run.
automation.mouseDown(center(app.entry_rows[last][0][0]))
automation.moveTo((5, 5))
automation.mouseUp((5, 5))
check(app.running is None, "a press released off the row ran the entry")
check(app.selected is app.items(app.categories[last])[0], "a press on a row did not select it")
steps(1)

# F1 hides and shows the bar; the entry never sees Esc or F1.
app.select(0, 0)
key("enter")
steps(2)
check(app.bar.visible, "the bar is hidden at start")
key("f1")
check(not app.bar.visible, "F1 did not hide the bar")
key("f1")
check(app.bar.visible, "F1 did not show the bar again")
key("escape")
steps(2)
clean("after F1")

# ---- entries that misbehave ----------------------------------------------------------------
BAD = {
    "raises at start": (
        "import mcrfpy\n"
        "scene = mcrfpy.Scene('bad720')\n"
        "mcrfpy.current_scene = scene\n"
        "timer = mcrfpy.Timer('bad720', lambda t, r: None, 10)\n"
        "raise RuntimeError('bad720 at start')\n",
        "RuntimeError: bad720 at start"),
    "raises in a timer": (
        "import mcrfpy\n"
        "scene = mcrfpy.Scene('bad720')\n"
        "scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(50, 50)))\n"
        "mcrfpy.current_scene = scene\n"
        "def tick(timer, runtime):\n"
        "    raise ValueError('bad720 in a timer')\n"
        "timer = mcrfpy.Timer('bad720', tick, 30)\n",
        "ValueError: bad720 in a timer"),
    "raises in its key handler": (
        "import mcrfpy\n"
        "scene = mcrfpy.Scene('bad720')\n"
        "scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(50, 50)))\n"
        "mcrfpy.current_scene = scene\n"
        "def on_key(key, action):\n"
        "    raise KeyError('bad720 in on_key')\n"
        "scene.on_key = on_key\n",
        "KeyError: 'bad720 in on_key'"),
    "shows no scene": (
        "import mcrfpy\n"
        "frame = mcrfpy.Frame(pos=(0, 0), size=(50, 50))\n",
        "did not make a scene current"),
    "exits at start": (
        "import sys\n"
        "sys.exit(3)\n",
        "called sys.exit(3)"),
}

with tempfile.TemporaryDirectory() as tmp:
    for name, (source, expect) in BAD.items():
        what = "an entry that " + name
        path = os.path.join(tmp, "bad720.py")
        with open(path, "w") as f:
            f.write(source)
        entry = cookbook.Entry("recipe", "Bad", "Bad720", "bad720", path=path)
        captured = io.StringIO()
        stderr, sys.stderr = sys.stderr, captured
        try:
            started = app.launch(entry)
            if name == "raises in its key handler":
                key("space")
            steps(4)    # reported on the launcher's next tick
        finally:
            sys.stderr = stderr
        printed = captured.getvalue()
        check(started == (name in ("raises in a timer", "raises in its key handler", "shows no scene")),
              "%s: launch() returned %r" % (what, started))
        if check(app.last_error is not None, "%s was not reported" % what):
            check(expect in app.last_error, "%s: reported as %r" % (what, app.last_error))
            check("Bad720" in app.last_error, "%s: the report does not name it" % what)
            on_screen = "\n".join(c.text for c in app.info_lines)
            check(expect.split(": ")[0] in on_screen and "Bad720" in on_screen,
                  "%s: the menu shows %r" % (what, on_screen))
        if name != "exits at start":
            check(expect in printed, "%s: stderr has %r" % (what, printed[-300:]))
        clean(what)
        # ...and the menu still works: the next launch clears the report.
        run_entry(entries[0], "after " + what)
        check(app.last_error is None, "%s: its report outlived the next launch" % what)
        check("Make your own game" in app.info_lines[0].text,
              "%s: the menu's hints did not come back" % what)

    # An entry's own "quit" is the way back to the menu, not the end of the launcher:
    # sys.exit() or mcrfpy.exit(), from a key handler or from a timer.
    QUIT = (
        "import sys\nimport mcrfpy\n"
        "scene = mcrfpy.Scene('quit720')\n"
        "scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(50, 50)))\n"
        "mcrfpy.current_scene = scene\n"
        "def on_key(key, action):\n"
        "    if key == mcrfpy.Key.Q:\n"
        "        %s\n"
        "scene.on_key = on_key\n"
        "def later(timer, runtime):\n"
        "    if armed:\n"
        "        %s\n"
        "armed = []\n"
        "timer = mcrfpy.Timer('quit720', later, 20)\n")
    for call in ("sys.exit(0)", "mcrfpy.exit()"):
        for where in ("key handler", "timer"):
            what = "an entry that calls %s from its %s" % (call, where)
            path = os.path.join(tmp, "quit720.py")
            with open(path, "w") as f:
                f.write(QUIT % (call, call))
            check(app.launch(cookbook.Entry("recipe", "Bad", "Quit720", "quit720", path=path)),
                  what + " did not start")
            steps(3)
            check(app.running is not None, what + " stopped by itself")
            check(sys.exit is not cookbook.SYS_EXIT and mcrfpy.exit is not cookbook.ENGINE_EXIT,
                  "exit calls are not the launcher's while an entry runs")
            if where == "key handler":
                key("q")
            else:
                app.session.namespace["armed"].append(1)
            steps(4)
            clean(what)
            check(app.last_error is None, "%s: reported as an error: %r" % (what, app.last_error))

    # #797: chains and groups the entry left running -- a loop it holds, one it forgot --
    # are stopped by Esc, and the loop's callback is never called.
    path = os.path.join(tmp, "chain797.py")
    with open(path, "w") as f:
        f.write("import mcrfpy\n"
                "scene = mcrfpy.Scene('chain797')\n"
                "box = mcrfpy.Frame(pos=(0, 0), size=(50, 50))\n"
                "scene.children.append(box)\n"
                "mcrfpy.current_scene = scene\n"
                "ended = []\n"
                "breathe = mcrfpy.AnimationChain((box, 'w', 80, 0.5), (box, 'w', 50, 0.5),\n"
                "                                loop=True, callback=lambda: ended.append(1)).start()\n"
                "mcrfpy.AnimationGroup((box, 'y', 300, 30.0), mcrfpy.delay(60)).start()\n")
    check(app.launch(cookbook.Entry("recipe", "Bad", "Chain797", "chain797", path=path)),
          "an entry with animation chains did not start")
    steps(10)
    check(len(mcrfpy.animation_sequences) == 2,
          "the entry's chains are not running: %r" % (mcrfpy.animation_sequences,))
    namespace = app.session.namespace
    key("escape")
    steps(2)
    clean("an entry that leaves animation chains running")
    check(not namespace["breathe"].running, "Esc left the entry's looping chain running")
    check(namespace["ended"] == [], "the stopped chain called back")
    del namespace

    # Esc while the entry holds the mouse (a drag in progress), and in the middle of the
    # entry's own scene transition.
    path = os.path.join(tmp, "held720.py")
    with open(path, "w") as f:
        f.write("import mcrfpy\n"
                "one = mcrfpy.Scene('held720')\n"
                "two = mcrfpy.Scene('held720b')\n"
                "box = mcrfpy.Frame(pos=(100, 100), size=(200, 200))\n"
                "clicks = []\n"
                "box.on_click = lambda pos, button, action: clicks.append(action) or True\n"
                "one.children.append(box)\n"
                "mcrfpy.current_scene = one\n"
                "def on_key(key, action):\n"
                "    if key == mcrfpy.Key.T and action == mcrfpy.InputState.PRESSED:\n"
                "        two.activate(mcrfpy.Transition.FADE, 2.0)\n"
                "one.on_key = on_key\n")
    held = cookbook.Entry("recipe", "Bad", "Held720", "held720", path=path)
    check(app.launch(held), "the mouse-holding entry did not start")
    steps(2)
    automation.mouseDown((200, 200))
    box = app.session.namespace["box"]
    check(mcrfpy.mouse.capture is box, "the entry's press did not capture the mouse")
    key("escape")
    steps(2)
    automation.mouseUp((200, 200))
    steps(1)
    clean("after Esc with the mouse held by the entry")

    check(app.launch(held), "the mouse-holding entry did not start again")
    steps(2)
    key("t")
    steps(10)
    check(mcrfpy.current_scene is app.session.namespace["one"], "the entry's fade is not in progress")
    key("escape")
    steps(2)
    clean("after Esc during the entry's scene transition")
    steps(200)                      # past the end of that fade: it must not come back
    clean("after the cancelled transition would have ended")

# ---- leaving: the entry's scene on_exit, and what it starts -----------------------------
ON_EXIT = (
    "import sys\nimport mcrfpy\n"
    "class Scene720(mcrfpy.Scene):\n"
    "    def on_exit(self, *args):\n"
    "        %s\n"
    "scene = Scene720('exit720')\n"
    "scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(50, 50)))\n"
    "mcrfpy.current_scene = scene\n")
with tempfile.TemporaryDirectory() as tmp:
    for action, expect in (("raise RuntimeError('exit720 in on_exit')", "RuntimeError: exit720 in on_exit"),
                           ("sys.exit(0)", None),
                           ("self.t = mcrfpy.Timer('exit720', lambda t, r: None, 10)", None),
                           ("self.t = mcrfpy.Timer('exit720', lambda t, r: None, 10); mcrfpy.default_fov = 2", None),
                           ("mcrfpy.window.on_focus = lambda *a: 1 / 0; mcrfpy.set_random_seed(7)", None),
                           # #730: the global theme is put back as a whole
                           ("mcrfpy.theme.panel_bg = (1, 2, 3, 4); mcrfpy.theme.font_size = 30; "
                            "mcrfpy.theme.ansi = [(9, 9, 9)] * 16", None)):
        what = "an entry whose scene's on_exit does %s" % action
        path = os.path.join(tmp, "exit720.py")
        with open(path, "w") as f:
            f.write(ON_EXIT % action)
        captured = io.StringIO()
        stderr, sys.stderr = sys.stderr, captured
        try:
            check(app.launch(cookbook.Entry("recipe", "Bad", "Exit720", "exit720", path=path)),
                  what + " did not start")
            steps(3)
            key("escape")                   # the scene's on_exit runs inside this
            steps(40)                       # a leaked timer / on_focus would show by now
            mcrfpy.window.on_focus
        finally:
            sys.stderr = stderr
        clean(what)
        if expect:
            check(expect in captured.getvalue(), "%s: stderr has %r" % (what, captured.getvalue()[-200:]))
            check(app.last_error is not None and expect in app.last_error,
                  "%s: reported as %r" % (what, app.last_error))
        else:
            check(app.last_error is None, "%s: reported as %r" % (what, app.last_error))
        check(app.watchdog.active, "%s: the launcher's own timer stopped" % what)
    run_entry(entries[0], "after the on_exit entries")

    # An entry's transition longer than any default: the launcher waits for it.
    path = os.path.join(tmp, "slow720.py")
    with open(path, "w") as f:
        f.write("import mcrfpy\n"
                "menu = mcrfpy.current_scene\n"
                "scene = mcrfpy.Scene('slow720')\n"
                "scene.children.append(mcrfpy.Frame(pos=(0, 0), size=(50, 50)))\n"
                "scene.activate(mcrfpy.Transition.FADE, 3.0)\n")
    check(app.launch(cookbook.Entry("recipe", "Bad", "Slow720", "slow720", path=path)),
          "the slow-transition entry did not start")
    steps(130)                          # 2.1 s: inside the 3 s fade
    check(app.running is not None and app.last_error is None,
          "a 3 s transition was reported as broken: %r" % app.last_error)
    check(mcrfpy.transition is not None and mcrfpy.transition.target.name == "slow720",
          "the entry's transition is not under way: %r" % (mcrfpy.transition,))
    steps(100)
    check(app.running is not None and app.last_error is None and mcrfpy.current_scene is not app.menu,
          "the 3 s transition did not end in the entry's scene: %r" % app.last_error)
    key("escape")
    steps(2)
    clean("after the slow transition")

    # A scene that is registered but not made current, by an entry that left nothing running that
    # could still do it, is broken: reported at once, like an entry that made no scene.
    path = os.path.join(tmp, "never720.py")
    with open(path, "w") as f:
        f.write("import mcrfpy\nscene = mcrfpy.Scene('never720')\n")
    check(app.launch(cookbook.Entry("recipe", "Bad", "Never720", "never720", path=path)), "never720 did not start")
    steps(4)
    check(app.running is None and "Never720 did not make a scene current" in (app.last_error or ""),
          "an entry that never activates its scene: %r %r" % (app.running, app.last_error))
    clean("after an entry that never activated its scene")

    # An entry may take as long as it likes to show its scene while something it started could
    # still do it: here 5 s, by each means. The menu says it is starting, and Esc cancels it.
    LATE = {
        "a timer": "keep = mcrfpy.Timer('late720', lambda t, r: show(), 5000, once=True)\n",
        "an animation": "box = mcrfpy.Frame(size=(9, 9))\nbox.animate('x', 9.0, 5.0, callback=lambda *a: show())\n",
        "a chain": "box = mcrfpy.Frame(size=(9, 9))\nmcrfpy.AnimationChain((box, 'x', 9.0, 5.0), callback=lambda *a: show()).start()\n",
        "a thread": ("import threading\ngo = threading.Event()\ncancelled = False\n"
                     "def work():\n    go.wait()\n    if cancelled:\n        return\n"
                     "    with mcrfpy.lock():\n        show()\n"
                     "worker = threading.Thread(target=work, daemon=True)\nworker.start()\n"),
    }
    for means, source in LATE.items():
        path = os.path.join(tmp, "late720.py")
        with open(path, "w") as f:
            f.write("import mcrfpy\nscene = mcrfpy.Scene('late720')\n"
                    "def show():\n    mcrfpy.current_scene = scene\n" + source)
        for cancel in (True, False):
            what = "an entry that shows its scene later, by %s" % means
            check(app.launch(cookbook.Entry("recipe", "Bad", "Late720", "late720", path=path)), what + ": did not start")
            steps(200)                      # 3.2 s
            check(app.running is not None and app.last_error is None,
                  "%s: reported as broken: %r" % (what, app.last_error))
            check("Starting Late720" in app.info_lines[0].text, "%s: the menu says %r" % (what, app.info_lines[0].text))
            go = app.session.namespace.get("go") if app.session else None
            entry_globals = app.session.namespace if app.session else {}
            worker = entry_globals.get("worker")
            if cancel:
                key("escape")
                steps(2)
                clean(what + ", cancelled")
                if worker:
                    # The launcher cannot stop a thread: let this one end, or it is still
                    # waiting at exit and all it refers to is never freed.
                    entry_globals["cancelled"] = True
                    go.set()
                    worker.join()
                continue
            if go:
                go.set()
                while mcrfpy.current_scene is app.menu:
                    steps(1)
                steps(2)            # the launcher's next tick puts its Esc on the scene
            else:
                steps(130)
            check(app.running is not None and mcrfpy.current_scene.name == "late720",
                  "%s: its scene is not up: %r" % (what, app.last_error))
            key("escape")
            steps(2)
            clean(what)

# ---- every engine setting is tracked or explicitly not --------------------------------------
def writable(owner):
    for name, descriptor in sorted(vars(type(owner)).items()):
        if not name.startswith("_") and hasattr(descriptor, "__set__") \
                and "read-only" not in (descriptor.__doc__ or ""):
            yield name

tracked = {("window", n) for n in cookbook.EngineState.WINDOW}
tracked |= {("mcrfpy", n) for n in cookbook.EngineState.MODULE}
tracked |= {("mouse", n) for n in cookbook.EngineState.MOUSE}
tracked |= {("theme", n) for n in cookbook.EngineState.THEME}
untracked = set(cookbook.EngineState.UNTRACKED)
for label, owner in (("window", mcrfpy.window), ("mcrfpy", mcrfpy), ("mouse", mcrfpy.mouse),
                     ("theme", mcrfpy.theme)):
    for name in writable(owner):
        check((label, name) in tracked or ("mcrfpy" if label == "mcrfpy" else label, name) in untracked,
              "mcrfpy.%s is writable but neither tracked by EngineState nor in "
              "EngineState.UNTRACKED with a reason: decide" % (name if label == "mcrfpy" else label + "." + name))
for pair in tracked | untracked:
    owner = {"window": mcrfpy.window, "mcrfpy": mcrfpy, "mouse": mcrfpy.mouse,
             "theme": mcrfpy.theme}[pair[0]]
    check(pair[1] in set(writable(owner)), "EngineState lists %s.%s, which is not writable" % pair)
for name in cookbook.EngineState.MUTATORS:
    check(callable(getattr(mcrfpy, name, None)), "EngineState.MUTATORS lists mcrfpy.%s: not a function" % name)

# launch() refuses a second entry while one runs.
app.launch(entries[0])
try:
    app.launch(entries[1])
    check(False, "launch() started a second entry while one was running")
except RuntimeError:
    pass
key("escape")
steps(2)
clean("at the end")

# The menu's front screen: the hints the welcome screen had, and the version.
texts = []
def collect(children):
    for child in children:
        if isinstance(child, mcrfpy.Caption):
            texts.append(child.text)
        elif isinstance(child, mcrfpy.Frame):
            collect(child.children)
collect(app.menu.children)
front = "\n".join(texts)
for needed in ("mcrogueface path/to/game.py", "mcrogueface -m mcrf_project init my-game",
               "https://mcrogueface.github.io/", mcrfpy.__version__):
    check(needed in front, "the menu's front screen does not show %r" % needed)
check(("Esc: quit" in front) == (sys.platform != "emscripten"),
      "the Esc-to-quit hint is for desktop builds only")
for forbidden in ("TODO", "todo"):
    check(forbidden not in front, "the menu shows %r" % forbidden)

if failures:
    print("%d failure(s)" % len(failures))
    sys.exit(1)
print("PASS: %d entries launched and returned from, %d run twice" % (len(entries), len(again)))
sys.exit(0)
