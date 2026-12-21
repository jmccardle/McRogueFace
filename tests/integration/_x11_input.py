"""Helpers for the real-X11 platform tests (#731 B3): a private Xvfb, and a windowed child engine
that does its X work in its startup script, before its first frame.

Why before the first frame: these tests are the platform layer's (window, events, clipboard), and
must run on a build whose render device cannot draw yet (the SDL3 backend before #731 B4). A
windowed engine runs its startup script with the window open and draws nothing until the frame
loop starts. So the child finds its own window, drives it with xdotool (XTEST, through the X
server, as a real keyboard and mouse would), and returns; the first frame's input pass then reads
every queued event, before any drawing, and the child's handlers print what they got. The last
expected event's handler calls sys.exit(0), which stops that frame before it draws (#557).

A child that never sees its last event prints TIMEOUT from a timer (only reachable on a build
that draws) or dies at its first draw; either way the test reports the events that did arrive.

CHILD_PRELUDE is prepended to every child script. It gives the child:
  WIN            its X window id (the only mapped window on the private display)
  xdo(*args)     run xdotool on the test's display
  xkey(name, down) / tap(name)   a key by its keysym, by keycode through XTEST
  find_window()  search again (a backend may re-create the window on resolution changes)
  log(*parts)    print one "EV ..." line, flushed
  done()         print DONE and exit 0
  handlers_run_next()  the script's last call when its handlers are to finish the test
"""
import os
import shutil
import subprocess
import sys
import tempfile

SCREEN = (1280, 800)

CHILD_PRELUDE = r'''
import mcrfpy, os, subprocess, sys, time
TITLE = "mcrf-x11-%d" % os.getpid()
mcrfpy.window.title = TITLE
# The engine's own hotkeys (the developer tools' and the profiler's) would take
# keys these tests press.
mcrfpy.set_dev_console(False)
mcrfpy.window.profiler_key = None
# #732 S1 (Q3): a window is shown at its first frame; these children work before it.
mcrfpy.window.show()

def xdo(*args, check=True):
    r = subprocess.run(["xdotool"] + [str(a) for a in args], capture_output=True, text=True,
                       timeout=30)
    if check and r.returncode != 0:
        raise RuntimeError("xdotool %r failed: %s" % (args, r.stderr))
    return r.stdout

def find_window():
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        # The test's X server is private: the engine's is its only mapped window. (Not by
        # title: a title set by the engine may reach the server only at a later event poll.)
        ids = xdo("search", "--onlyvisible", "--name", "", check=False).split()
        if ids:
            return ids[-1]
        time.sleep(0.05)
    raise RuntimeError("the engine's window never became visible")

# XTEST by keycode, through libXtst: what a keyboard does. (xdotool presses Control_L as well
# when asked for Control_R, and the like: it adds the modifier it thinks the keysym needs.)
import ctypes
_x11 = ctypes.CDLL("libX11.so.6")
_xtst = ctypes.CDLL("libXtst.so.6")
_x11.XOpenDisplay.restype = ctypes.c_void_p
_x11.XOpenDisplay.argtypes = [ctypes.c_char_p]
_x11.XStringToKeysym.restype = ctypes.c_ulong
_x11.XStringToKeysym.argtypes = [ctypes.c_char_p]
_x11.XKeysymToKeycode.restype = ctypes.c_ubyte
_x11.XKeysymToKeycode.argtypes = [ctypes.c_void_p, ctypes.c_ulong]
_x11.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
_xtst.XTestFakeKeyEvent.argtypes = [ctypes.c_void_p, ctypes.c_uint, ctypes.c_int, ctypes.c_ulong]
_dpy = _x11.XOpenDisplay(None)

def keycode(name):
    code = _x11.XKeysymToKeycode(_dpy, _x11.XStringToKeysym(name.encode()))
    if not code:
        raise RuntimeError("the X keyboard map has no key for keysym " + name)
    return code

def xkey(name, down):
    _xtst.XTestFakeKeyEvent(_dpy, keycode(name), 1 if down else 0, 0)
    _x11.XSync(_dpy, 0)

def tap(name):
    xkey(name, True)
    time.sleep(0.01)
    xkey(name, False)
    time.sleep(0.01)

def log(*parts):
    print("EV " + " ".join(str(p) for p in parts), flush=True)

def done():
    print("DONE", flush=True)
    sys.exit(0)

def _timeout(timer, runtime):
    print("TIMEOUT", flush=True)
    sys.exit(2)

def handlers_run_next():
    """Call last: the first frame now reads the queued events. A child that misses its last
    event ends after 3 s (on a build that runs frames). Armed here, not earlier, because the
    timer counts from its creation and the script's own X work can take longer than that."""
    mcrfpy.Timer("_x11_timeout", _timeout, 3000)

WIN = find_window()
xdo("windowfocus", "--sync", WIN)
'''


def skip(why):
    print("SKIP: " + why)
    print("PASS")
    sys.exit(0)


def need_tools(*tools):
    missing = [t for t in ("Xvfb", "xdotool") + tools if not shutil.which(t)]
    if missing:
        skip("needs " + ", ".join(missing))


class Display:
    """A private Xvfb (never the inherited DISPLAY: these tests move the pointer and focus)."""

    def __enter__(self):
        self.proc = subprocess.Popen(
            ["Xvfb", "-displayfd", "1", "-screen", "0", "%dx%dx24" % SCREEN,
             "-nolisten", "tcp", "-noreset"],
            stdout=subprocess.PIPE, stderr=subprocess.DEVNULL, text=True)
        number = self.proc.stdout.readline().strip()
        if not number.isdigit():
            self.proc.kill()
            skip("could not start a private Xvfb")
        self.name = ":" + number
        self.env = dict(os.environ, DISPLAY=self.name, SDL_AUDIO_DRIVER="dummy")
        self.env.pop("WAYLAND_DISPLAY", None)
        return self

    def __exit__(self, *exc):
        if self.proc.poll() is None:
            self.proc.kill()
            self.proc.wait()

    def run_child(self, body, timeout=60):
        """Run CHILD_PRELUDE + body in a windowed engine. Returns (rc, lines, stderr)."""
        tmp = tempfile.mkdtemp(prefix="mcrf_x11_", dir=os.getcwd())
        try:
            path = os.path.join(tmp, "child.py")
            with open(path, "w", encoding="utf-8") as fh:
                fh.write(CHILD_PRELUDE + body)
            try:
                r = subprocess.run([sys.executable, "--exec", path], env=self.env,
                                   stdin=subprocess.DEVNULL, capture_output=True, text=True,
                                   timeout=timeout)
                rc, out, err = r.returncode, r.stdout, r.stderr
            except subprocess.TimeoutExpired as e:
                rc = None
                out = e.stdout.decode() if isinstance(e.stdout, bytes) else (e.stdout or "")
                err = e.stderr.decode() if isinstance(e.stderr, bytes) else (e.stderr or "")
            return rc, [l.rstrip("\n") for l in out.splitlines()], err
        finally:
            shutil.rmtree(tmp, ignore_errors=True)


class Checks:
    def __init__(self):
        self.failures = []

    def __call__(self, cond, msg):
        print(("  ok: " if cond else "FAIL: ") + msg)
        if not cond:
            self.failures.append(msg)
        return cond

    def finish(self):
        if self.failures:
            print("FAIL: %d check(s) failed" % len(self.failures))
            sys.exit(1)
        print("PASS")
        sys.exit(0)


def events(lines):
    """The child's EV lines, as tuples of their words."""
    return [tuple(l.split()[1:]) for l in lines if l.startswith("EV ")]


def report_child(check, rc, lines, err):
    """The child must have reached its last event (DONE) and exited 0."""
    ok = check(rc == 0 and "DONE" in lines, "child reached its last event (rc=%r)" % (rc,))
    if not ok:
        print("  child stdout tail: %r" % (lines[-8:],))
        print("  child stderr tail: %r" % (err[-1500:],))
    return ok
