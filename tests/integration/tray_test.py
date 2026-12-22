"""mcrfpy.Tray (#732 S4a): a tray icon and its menu, on a real X display.

Windowed children on a private Xvfb (no tray host: a tray that SDL made is not one anyone shows,
but its menu is real GTK, and SDL_ClickTrayEntry -- the test hook tray_click -- clicks it as a
user's click does). Each child gets its own XDG_CACHE_HOME, where SDL writes the icon file.

  1. entries: add / add_separator / add_submenu, label / enabled / checked read and write,
     entries in order (separators not listed), mcrfpy.trays; the C locale is the one the
     script had (GTK's initialisation would otherwise reset it); SDL's icon directory exists
     while the tray is open;
  2. clicks: on_click(entry) runs after the frame's input, in click order, with the object add()
     returned (identity kept by the pin, the script holding no reference); a checkbox is toggled
     before its on_click; a submenu's entry; a click on a closed tray's entry is not delivered;
     close() releases the callbacks; every property of a closed tray raises RuntimeError;
  3. a raising on_click fails the run (exit 1, the exception and its note on stderr, #569);
  4. exit with a tray open, through sys.exit() in a callback (atexit) and through
     mcrfpy.exit() (the loop's cleanup, then _Exit): exit 0, and SDL's icon directory removed;
  5. --headless (this process): Tray() raises RuntimeError naming --headless, capabilities.tray
     is False saying so, and neither loaded GTK; windowed, capabilities.tray is True and the
     report notes the missing Linux tooltip;
  6. the cookbook launcher's back() closes the trays an entry left open, and no others;
  7. an X error nothing traps is still fatal after a tray was made (GDK's handler, installed by
     the first tray, ignores errors on displays GDK did not open; the engine chains past it).
Needs Xvfb, the AppIndicator and GTK 3 libraries, and a hooks build (SKIP otherwise). Under ASan
the children also get sanitizers/asan_tray.supp (Mesa allocations held at exit once GTK is loaded).
"""
import glob
import os
import re
import subprocess
import sys
import tempfile

import mcrfpy
import _mcrf_testhooks  # noqa: F401 -- marks this a hooks test for run_tests.py
import _x11_input as x

check = x.Checks()
ROOT = os.path.dirname(os.path.dirname(os.path.dirname(os.path.abspath(__file__))))
ICON = os.path.join(os.path.dirname(os.path.abspath(sys.executable)), "assets", "kenney_tinydungeon.png")

# 5. Headless: here (an icon file, so that no display is needed to make the argument).
try:
    mcrfpy.Tray(icon=ICON)
    check(False, "Tray() under --headless raises")
except RuntimeError as e:
    check("--headless" in str(e), "Tray() under --headless raises RuntimeError naming it: %s" % e)
check(mcrfpy.capabilities.tray is False and "headless" in mcrfpy.capabilities.why("tray"),
      "capabilities.tray is False headless: %r" % mcrfpy.capabilities.why("tray"))
with open("/proc/self/maps") as maps:
    check("libgtk-3" not in maps.read(), "neither Tray() nor the capability loaded GTK headless")

if not os.path.exists("/usr/bin/Xvfb") and not __import__("shutil").which("Xvfb"):
    x.skip("needs Xvfb")


PRELUDE = r'''
import mcrfpy, sys, locale, glob, os
from _mcrf_testhooks import tray_click
mcrfpy.set_dev_console(False)
def log(*parts):
    print("EV " + " ".join(str(p) for p in parts), flush=True)
def icondirs():
    return len(glob.glob(os.path.join(os.environ["XDG_CACHE_HOME"], "SDL", "tray-*")))
mcrfpy.current_scene = mcrfpy.Scene("tray")
ICON = ICON_PATH
'''

ENTRIES = r'''
before = locale.setlocale(locale.LC_ALL)
t = mcrfpy.Tray(icon=mcrfpy.default_texture, tooltip="Pet")
log("locale", locale.setlocale(locale.LC_ALL) == before)
log("trays", mcrfpy.trays == (t,), t.closed)
log("icondirs", icondirs())
show = t.add("Show")
mute = t.add("Mute", checked=False)
t.add_separator()
sub = t.add_submenu("More")
deep = sub.add("Deep", checked=True, enabled=False)
sub.add_separator()
subsub = sub.add_submenu("Deeper")
log("entries", t.entries == (show, mute, sub), sub.entries == (deep, subsub), subsub.entries == ())
log("types", type(show).__name__, type(sub).__name__)
log("read", show.label, show.enabled, show.checked, mute.checked, deep.checked, deep.enabled, sub.label)
show.label = "Show pet"; show.enabled = False; mute.checked = True; sub.label = "Other"
log("write", show.label, show.enabled, mute.checked, sub.label)
for bad, exc in ((lambda: setattr(show, "checked", True), ValueError),
                 (lambda: setattr(show, "label", 3), TypeError),
                 (lambda: t.add("x", on_click=5), TypeError),
                 (lambda: t.add("x", checked=1), TypeError),
                 (lambda: mcrfpy.TrayEntry(), TypeError),
                 (lambda: mcrfpy.Tray(icon=5), TypeError),
                 (lambda: mcrfpy.Tray(icon="/nonexistent.png"), OSError)):
    try:
        bad(); log("noraise")
    except exc:
        log("raised", exc.__name__)
t.icon = ICON
log("icon", t.icon)
t.tooltip = "Pet 2"
log("tooltip", t.tooltip)
t.close(); t.close()
log("closed", t.closed, mcrfpy.trays)
for get in (lambda: show.label, lambda: t.tooltip, lambda: t.add("x"), lambda: sub.add("x")):
    try:
        get(); log("noraise")
    except RuntimeError as e:
        log("closed-raises", e)
print("DONE", flush=True)
sys.exit(0)
'''

CLICKS = r'''
t = mcrfpy.Tray(icon=mcrfpy.default_texture)
t.add("A", on_click=lambda e: log("click", e.label, e is t.entries[0]))
t.add("Box", checked=False, on_click=lambda e: log("click", e.label, e.checked))
sub = t.add_submenu("More")
sub.add("Deep", on_click=lambda e: log("click", e.label))
t2 = mcrfpy.Tray(icon=mcrfpy.default_texture)
gone = t2.add("Gone", on_click=lambda e: log("click", "Gone"))
step = 0
def tick(timer, runtime):
    global step
    step += 1
    if step == 1:
        a, box, more = t.entries
        tray_click(a); tray_click(box); tray_click(more.entries[0]); tray_click(a)
        tray_click(gone)
        log("queued", box.checked)
        t2.close()
    elif step == 2:
        a = t.entries[0]
        a.on_click = None
        tray_click(a)
    elif step == 3:
        log("trays", len(mcrfpy.trays))
        t.close()
        print("DONE", flush=True)
        sys.exit(0)
mcrfpy.Timer("tick", tick, 50)
'''

RAISES = r'''
t = mcrfpy.Tray(icon=mcrfpy.default_texture)
def boom(entry):
    raise ValueError("tray boom")
e = t.add("Boom", on_click=boom)
def tick(timer, runtime):
    log("icondirs", icondirs())
    tray_click(e)
    timer.stop()
mcrfpy.Timer("tick", tick, 50)
mcrfpy.Timer("late", lambda *a: (log("still running"), sys.exit(3)), 2000)
'''

EXIT_IN_CALLBACK = r'''
t = mcrfpy.Tray(icon=mcrfpy.default_texture)
t.add("Quit", on_click=lambda e: sys.exit(0))
def tick(timer, runtime):
    log("icondirs", icondirs())
    tray_click(t.entries[0])
    timer.stop()
mcrfpy.Timer("tick", tick, 50)
'''

EXIT_LOOP = r'''
t = mcrfpy.Tray(icon=mcrfpy.default_texture)
t.add("Quit", on_click=lambda e: mcrfpy.exit())
def tick(timer, runtime):
    log("icondirs", icondirs())
    tray_click(t.entries[0])
    timer.stop()
mcrfpy.Timer("tick", tick, 50)
'''

XERROR = r'''
import ctypes
t = mcrfpy.Tray(icon=mcrfpy.default_texture)
t.add("Hi")
x11 = ctypes.CDLL("libX11.so.6")
x11.XOpenDisplay.restype = ctypes.c_void_p
x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
x11.XMapWindow.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
x11.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
dpy = x11.XOpenDisplay(None)
log("display", bool(dpy))
x11.XMapWindow(dpy, 0x7ffffff)   # BadWindow
x11.XSync(dpy, 0)
log("survived")
sys.exit(0)
'''


LAUNCHER = r'''
import os, tempfile
from cookbook import launcher as cookbook
mine = mcrfpy.Tray(icon=ICON)
app = cookbook.main()
path = os.path.join(tempfile.mkdtemp(dir=os.getcwd()), "tray732.py")
with open(path, "w") as f:
    f.write("import mcrfpy\n"
            "t = mcrfpy.Tray(icon=%r)\n"
            "t.add('Hi', on_click=print)\n"
            "mcrfpy.current_scene = mcrfpy.Scene('tray732')\n" % ICON)
check_started = app.launch(cookbook.Entry("recipe", "Test", "Tray732", "tray732", path=path))
left = [t for t in mcrfpy.trays if t is not mine]
log("launched", check_started, len(left), left[0].closed if left else None)
app.back()
log("back", mcrfpy.trays == (mine,), left[0].closed if left else None, mine.closed)
print("DONE", flush=True)
sys.exit(0)
'''


def run_child(display, body, timeout=60):
    """A windowed engine running PRELUDE + body. (rc, EV lines + DONE, stderr, cache dir)."""
    work = tempfile.mkdtemp(prefix="mcrf_tray_", dir=os.getcwd())
    cache = os.path.join(work, "cache")
    os.makedirs(cache)
    path = os.path.join(work, "child.py")
    with open(path, "w", encoding="utf-8") as fh:
        fh.write(PRELUDE.replace("ICON_PATH", repr(ICON)) + body)
    env = dict(display.env, XDG_CACHE_HOME=cache, LANG="en_US.UTF-8")
    env.pop("LC_ALL", None)
    # Under LeakSanitizer (make asan-test): the suite's suppressions plus sanitizers/asan_tray.supp,
    # for these children only (Mesa allocations held at exit in a process that loaded GTK).
    lsan = env.get("LSAN_OPTIONS", "")
    m = re.search(r"suppressions=([^:]+)", lsan)
    if m:
        combined = os.path.join(work, "lsan.supp")
        with open(combined, "w") as out:
            for part in (m.group(1), os.path.join(ROOT, "sanitizers", "asan_tray.supp")):
                with open(part) as f:
                    out.write(f.read() + "\n")
        env["LSAN_OPTIONS"] = lsan.replace(m.group(0), "suppressions=" + combined)
    try:
        r = subprocess.run([sys.executable, "--exec", path], env=env, stdin=subprocess.DEVNULL,
                           capture_output=True, text=True, timeout=timeout)
        rc, out, err = r.returncode, r.stdout, r.stderr
    except subprocess.TimeoutExpired as e:
        rc, out, err = None, str(e.stdout or ""), str(e.stderr or "")
    lines = [l for l in out.splitlines() if l.startswith("EV ") or l == "DONE"]
    return rc, lines, err, cache


def icon_dirs(cache):
    return glob.glob(os.path.join(cache, "SDL", "tray-*"))


with x.Display() as d:
    # Is a tray possible here at all? (the libraries are optional host packages)
    rc, lines, err, cache = run_child(d, "caps = mcrfpy.capabilities\n"
                                         "log('cap', caps.tray, repr(caps.why('tray')))\n"
                                         "log('report', [l.split(None, 1)[1] for l in caps.report().splitlines() if l.split()[0] == 'tray'])\n"
                                         "log('made', mcrfpy.Tray(icon=mcrfpy.default_texture).closed)\nsys.exit(0)\n")
    # Skip only for trayAvailable()'s "not installed" reason; any other failure is a failure.
    missing = re.search(r"RuntimeError: tray is not available: (the AppIndicator library|GTK 3) is not installed \(install [^\n]*\)", err)
    if rc != 0 and missing:
        x.skip("this host has no tray libraries: " + missing.group(0))
    check(rc == 0 and lines == ["EV cap True ''", "EV report ['yes (AppIndicator, the Linux tray, shows no tooltip)']",
                                "EV made False"],
          "a tray can be made here, and capabilities.tray says so (rc=%r, %r)" % (rc, lines)) or print(err[-2000:])

    # 1. Entries.
    rc, lines, err, cache = run_child(d, ENTRIES)
    check(rc == 0 and "DONE" in lines, "entries child finished (rc=%r)" % rc) or print(lines, err[-2000:])
    ev = [l[3:] for l in lines if l.startswith("EV ")]
    expect = [
        "locale True",
        "trays True False",
        "icondirs 1",
        "entries True True True",
        "types TrayEntry TrayMenu",
        "read Show True None False True False More",
        "write Show pet False True Other",
        "raised ValueError", "raised TypeError", "raised TypeError", "raised TypeError",
        "raised TypeError", "raised TypeError", "raised OSError",
        "icon " + ICON,
        "tooltip Pet 2",
        "closed True ()",
    ] + ["closed-raises the tray is closed"] * 4
    check(ev == expect, "entries: %s" % ("as expected" if ev == expect else "\n   got %r\n  want %r" % (ev, expect)))
    check("tray tooltips" in err, "a tooltip on Linux warns once that AppIndicator shows none")
    check(not icon_dirs(cache), "close() removed SDL's icon directory")

    # 2. Clicks.
    rc, lines, err, cache = run_child(d, CLICKS)
    check(rc == 0 and "DONE" in lines, "clicks child finished (rc=%r)" % rc) or print(lines, err[-2000:])
    ev = [l[3:] for l in lines if l.startswith("EV ")]
    expect = ["queued True", "click A True", "click Box True", "click Deep", "click A True", "trays 1"]
    check(ev == expect, "clicks in order, after the frame's input, checkbox toggled first, none "
          "for a closed tray or a cleared on_click: %s" % ("ok" if ev == expect else "\n   got %r\n  want %r" % (ev, expect)))

    # 3. A raising callback fails the run.
    rc, lines, err, cache = run_child(d, RAISES)
    check(rc == 1, "a raising on_click exits 1 (rc=%r)" % rc)
    check(lines == ["EV icondirs 1"], "the icon directory existed while the tray was open: %r" % lines)
    check("ValueError: tray boom" in err and "TrayEntry.on_click" in err,
          "the exception and its note are printed") or print(err[-2000:])
    check(not icon_dirs(cache), "the run's end removed SDL's icon directory (raise)")

    # 4. Exit with a tray open.
    for name, body in (("sys.exit() in on_click", EXIT_IN_CALLBACK), ("mcrfpy.exit()", EXIT_LOOP)):
        rc, lines, err, cache = run_child(d, body)
        check(rc == 0, "%s with a tray open exits 0 (rc=%r)" % (name, rc)) or print(err[-2000:])
        check(lines == ["EV icondirs 1"], "%s: the icon directory existed while the tray was open: %r" % (name, lines))
        check(not icon_dirs(cache), "%s removed SDL's icon directory" % name)

    # 6. The cookbook launcher closes the trays an entry leaves, and only those.
    rc, lines, err, cache = run_child(d, LAUNCHER)
    check(rc == 0 and "DONE" in lines, "launcher child finished (rc=%r)" % rc) or print(lines, err[-2000:])
    ev = [l[3:] for l in lines if l.startswith("EV ")]
    expect = ["launched True 1 False", "back True True False"]
    check(ev == expect, "the launcher's back() closes the entry's tray and keeps its own: %s"
          % ("ok" if ev == expect else "\n   got %r\n  want %r" % (ev, expect)))

    # 7. X errors stay fatal after a tray (Xlib's default handler: printed, exit 1).
    rc, lines, err, cache = run_child(d, XERROR)
    check(rc == 1 and lines == ["EV display True"] and "BadWindow" in err,
          "an untrapped X error after a tray is printed and exits 1 (rc=%r, %r)" % (rc, lines)) or print(err[-2000:])

check.finish()
