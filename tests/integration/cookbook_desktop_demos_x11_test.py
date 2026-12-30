"""#732: the cookbook's Desktop demos on a real X display, through the launcher.

cookbook_demos_test.py drives them headless, where neither can do its thing (both say why).
Here each runs in a windowed child engine on a private Xvfb, started from the launcher menu
as a player starts it, and is driven as a player would:

  1. demo_transparent_window (picom running, no window manager): the window becomes
     borderless, transparent and 640x440; a real X pointer drag (xdotool: press, move,
     release on a clear spot) moves the window by the pointer's travel; T turns
     transparency off and on again; Esc (the launcher's) brings back the border, the
     background and the launcher's size. MCRF_COOKBOOK_SHOTS=<dir> saves the floating
     window there (straight alpha: the desktop is what is clear).
  2. demo_tray_icon: the demo's tray is made; its menu is clicked (the test hook tray_click,
     as a user's click): Wave hello, a submenu entry, the checkboxes (one enables "Shout!",
     disabled until then), Shout!, and Remove; each lands in the window's log and changes
     what it says it changes; N puts the icon back; Esc removes it (the launcher closes an
     entry's trays).
Needs the hooks build (tray_click), Xvfb and xdotool; part 1 SKIPs without picom, part 2 on a
host without the tray libraries (GTK 3, AppIndicator).
"""
import os
import re
import shutil
import sys

sys.path.insert(0, os.path.dirname(os.path.abspath(__file__)))
import _mcrf_testhooks  # noqa: F401 -- marks this a hooks test for run_tests.py
import _x11_input as x
import _x11_style as st

x.need_tools("xprop", "xwininfo")

# The child's driver: a generator stepped by a Timer the launcher does not own (made before
# the entry starts, so back() leaves it). It yields to let frames run. Its own failures are
# printed and end the child at once: while an entry runs the launcher owns sys.exit.
DRIVER = r'''
import traceback
from mcrfpy import automation
from cookbook import launcher as cookbook

mcrfpy.window.profiler_key = None
app = cookbook.main()
caps = mcrfpy.capabilities
SHOTS = os.environ.get("MCRF_COOKBOOK_SHOTS")

def entry(name):
    return next(e for e in app.entries if e.name == name)

def frames(n=1):
    """Until n more frames are done. A Timer tick is not one: a slow frame catches several up."""
    end = mcrfpy.get_metrics()["current_frame"] + n
    while mcrfpy.get_metrics()["current_frame"] < end:
        yield

def until(cond, what):
    give_up = time.monotonic() + 300   # ends a hang, never a slow run (tests/README.md)
    while not cond() and time.monotonic() < give_up:
        yield
    check(cond(), what)

def key(name):
    automation.keyDown(name)
    automation.keyUp(name)

def end():
    print("DONE", flush=True)
    os._exit(0)

def tick(timer, runtime):
    try:
        next(GEN)
    except StopIteration:
        end()
    except BaseException:
        print("FAIL: the driver raised:\n" + traceback.format_exc(), flush=True)
        os._exit(1)
'''

TRANSPARENT = r'''
def script():
    w = mcrfpy.window
    yield from until(lambda: caps.window_transparent, "picom makes window_transparent True")
    before = (tuple(w.resolution), w.transparent, w.borderless)
    check(before == ((1024, 768), False, False), "the launcher's window: %r" % (before,))
    check(app.launch(entry("demo_transparent_window")), "the demo starts: %s" % app.last_error)
    yield from frames(10)
    d = app.session.namespace["demo"]
    check(d.floating, "the demo floats")
    check((w.transparent, w.borderless, tuple(w.resolution), tuple(w.game_resolution))
          == (True, True, (640, 440), (640, 440)),
          "the window is transparent, borderless, 640x440: %r"
          % ((w.transparent, w.borderless, tuple(w.resolution), tuple(w.game_resolution)),))
    if SHOTS:
        os.makedirs(SHOTS, exist_ok=True)
        automation.screenshot(os.path.join(SHOTS, "demo_transparent_window_floating.png"))

    # A drag with the real pointer, from a clear spot: the window follows it.
    w.pos = (200, 150)
    yield from frames(5)
    start = (int(w.pos.x), int(w.pos.y))
    check(start == (200, 150), "the window is placed at (200, 150): %r" % (start,))
    sh("xdotool", "mousemove", start[0] + 40, start[1] + 40)
    yield from frames(3)
    sh("xdotool", "mousedown", "1")
    yield from frames(3)
    for step in range(1, 5):
        sh("xdotool", "mousemove", start[0] + 40 + 25 * step, start[1] + 40 + 15 * step)
        yield from frames(3)
    sh("xdotool", "mouseup", "1")
    yield from frames(5)
    moved = (int(w.pos.x), int(w.pos.y))
    check(moved == (start[0] + 100, start[1] + 60),
          "dragging (100, 60) moves the window by that much: %r -> %r" % (start, moved))
    check(app.running is not None and app.last_error is None,
          "the demo still runs after the drag: %s" % app.last_error)

    # T: opaque, then transparent again; the button says which.
    key("t")
    yield from frames(2)
    check(not w.transparent and d.transparent_button.text == "Transparent: off",
          "T makes the window opaque: %r %r" % (w.transparent, d.transparent_button.text))
    key("t")
    yield from frames(2)
    check(w.transparent and d.transparent_button.text == "Transparent: on",
          "T again makes it transparent: %r" % w.transparent)

    # Esc is the launcher's: back to the menu, with the window as it was.
    key("escape")
    yield from frames(5)
    check(app.running is None and mcrfpy.current_scene is app.menu, "Esc returns to the menu")
    after = (tuple(w.resolution), w.transparent, w.borderless)
    check(after == before, "the launcher puts the window back: %r (was %r)" % (after, before))
    check(app.last_error is None, "nothing raised: %s" % app.last_error)

GEN = script()
mcrfpy.Timer("drive", tick, 30)
'''

TRAY = r'''
from _mcrf_testhooks import tray_click

def script():
    if not caps.tray:
        print("SKIPPART " + caps.why("tray"), flush=True)
        end()
    check(app.launch(entry("demo_tray_icon")), "the demo starts: %s" % app.last_error)
    yield from frames(5)
    d = app.session.namespace["demo"]
    check(len(mcrfpy.trays) == 1 and d.tray is mcrfpy.trays[0], "the demo made one tray")
    tray = d.tray
    wave, colours, show, allow, shout, remove = tray.entries
    check([e.label for e in tray.entries] == ["Wave hello", "Backdrop colour", "Show the slime",
                                              "Allow shouting", "Shout!", "Remove the tray icon"],
          "the menu: %r" % [e.label for e in tray.entries])
    check(not shout.enabled and show.checked is True and allow.checked is False,
          "Shout! starts disabled, the checkboxes as labelled")

    def last():
        return [line for line in d.lines][-1] if d.lines else ""

    tray_click(wave)
    yield from frames(3)
    check(last().endswith("Wave hello: the slime hops") and d.slime.y < d.slime_home[1],
          "Wave hello is logged and the slime hops: %r, y=%r" % (last(), d.slime.y))

    ember = colours.entries[1]
    tray_click(ember)
    yield from frames(2)
    fill = d.stage.fill_color
    check((fill.r, fill.g, fill.b) == (88, 36, 30) and d.stage_label.text == "Backdrop: Ember"
          and last().endswith("Backdrop colour > Ember"),
          "the submenu's Ember colours the stage: %r %r" % ((fill.r, fill.g, fill.b), last()))

    tray_click(show)
    yield from frames(2)
    check(show.checked is False and not d.slime.visible and last().endswith("unchecked"),
          "unchecking Show the slime hides it: %r" % last())
    tray_click(show)
    yield from frames(2)
    check(show.checked is True and d.slime.visible, "checking it again shows it")

    tray_click(allow)
    yield from frames(2)
    check(allow.checked is True and shout.enabled and last().endswith("Shout! is enabled"),
          "Allow shouting enables Shout!: %r" % last())
    tray_click(shout)
    yield from frames(2)
    check(d.bubble.visible and last().endswith("Shout!: BLORP!"),
          "Shout! shows the bubble and is logged: %r" % last())
    if SHOTS:
        os.makedirs(SHOTS, exist_ok=True)
        automation.screenshot(os.path.join(SHOTS, "demo_tray_icon_clicked.png"))

    tray_click(remove)
    yield from frames(2)
    check(mcrfpy.trays == () and d.tray is None and tray.closed, "Remove closes the tray")
    key("n")
    yield from frames(2)
    check(len(mcrfpy.trays) == 1 and d.tray is mcrfpy.trays[0] and last().endswith("the icon is back"),
          "N makes it again: %r" % last())
    check(app.last_error is None, "nothing raised: %s" % app.last_error)

    key("escape")
    yield from frames(3)
    check(app.running is None and mcrfpy.trays == (), "Esc returns to the menu and removes the icon: %r"
          % (mcrfpy.trays,))

GEN = script()
mcrfpy.Timer("drive", tick, 30)
'''


def run(display, body, extra_env=None):
    cache = os.path.join(os.getcwd(), "mcrf_desktop_demo_cache_%d" % os.getpid())
    os.makedirs(cache, exist_ok=True)
    env = dict(display.env, XDG_CACHE_HOME=cache)
    try:
        return st.run_child(env, DRIVER + body, extra_env=extra_env)
    finally:
        shutil.rmtree(cache, ignore_errors=True)


check = x.Checks()
with x.Display() as d:
    st.intern_atoms(d.name, ["_MOTIF_WM_HINTS"])

    # 1. The transparent window, over picom.
    if shutil.which("picom"):
        import subprocess
        picom = subprocess.Popen(["picom", "--config", "/dev/null", "--backend", "xrender",
                                  "--no-vsync", "--no-frame-pacing", "--no-fading-openclose"],
                                 env=d.env, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        try:
            st.collect(check, "transparent", *run(d, TRANSPARENT))
        finally:
            picom.kill()
            picom.wait()
    else:
        print("SKIP part 1: needs picom")

    # 2. The tray.
    rc, lines, err = run(d, TRAY)
    skipped = [l for l in lines if l.startswith("SKIPPART ")]
    if skipped and re.search(r"not installed", skipped[0]):
        print("SKIP part 2: " + skipped[0][9:])
    else:
        st.collect(check, "tray", rc, lines, err)
check.finish()
