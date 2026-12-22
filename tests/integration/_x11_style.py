"""Helpers for the #732 window-style tests on a private Xvfb: a windowed child engine whose
startup script inspects its own X window (xprop, xwininfo, Xlib through ctypes) before its first
frame and in timers after it. Unlike _x11_input's prelude, nothing here shows the window: these
tests check that it is created hidden and shown at its first present (plan-732 Q3).

CHILD_PRELUDE gives the child:
  sh(*args)        run a program on the test's display, its stdout
  WIN              the engine's X window (found by _NET_WM_PID, the GL carrier excluded)
  find_window()    search again (a re-created window has a new id)
  info(win)        xwininfo's fields as a dict ("Map State", "Depth", "Absolute upper-left X", ...)
  prop(win, name)  xprop's value text for one property ("" when unset)
  pixel(win, x, y) the window's pixel (a, r, g, b), read with XGetImage (depth-32 aware)
  check(cond, msg) print "ok:"/"FAIL:" lines the parent counts
  finish()         print DONE and exit 0
"""
import ctypes
import os
import shutil
import subprocess
import sys
import tempfile

import _x11_input as x

CHILD_PRELUDE = r'''
import ctypes, mcrfpy, os, subprocess, sys, time

def sh(*args):
    return subprocess.run([str(a) for a in args], capture_output=True, text=True, timeout=30).stdout

def find_window():
    deadline = time.monotonic() + 10
    while time.monotonic() < deadline:
        for wid in sh("xdotool", "search", "--pid", os.getpid()).split():
            if sh("xdotool", "getwindowname", wid).strip() != "McRogueFace GL":
                return wid
        time.sleep(0.05)
    raise RuntimeError("the engine's X window was not found")

def info(win):
    out = {}
    for line in sh("xwininfo", "-id", win).splitlines():
        if ":" in line:
            k, v = line.split(":", 1)
            out[k.strip()] = v.strip()
    return out

def prop(win, name):
    out = sh("xprop", "-id", win, name)
    if not out.strip() or "not found" in out or "no such atom" in out:
        return ""
    sep = "=" if "=" in out.splitlines()[0] else ":"
    return out.partition(sep)[2].strip()

_x = ctypes.CDLL("libX11.so.6")
_x.XOpenDisplay.restype = ctypes.c_void_p
_x.XOpenDisplay.argtypes = [ctypes.c_char_p]
_x.XGetImage.restype = ctypes.c_void_p
_x.XGetImage.argtypes = [ctypes.c_void_p, ctypes.c_ulong, ctypes.c_int, ctypes.c_int,
                         ctypes.c_uint, ctypes.c_uint, ctypes.c_ulong, ctypes.c_int]
_x.XGetPixel.restype = ctypes.c_ulong
_x.XGetPixel.argtypes = [ctypes.c_void_p, ctypes.c_int, ctypes.c_int]
_x.XDestroyImage.argtypes = [ctypes.c_void_p]
_x.XSync.argtypes = [ctypes.c_void_p, ctypes.c_int]
_dpy = _x.XOpenDisplay(None)

def pixel(win, px, py):
    _x.XSync(_dpy, 0)
    img = _x.XGetImage(_dpy, int(win), px, py, 1, 1, 0xFFFFFFFF, 2)   # ZPixmap
    if not img:
        raise RuntimeError("XGetImage failed")
    v = _x.XGetPixel(img, 0, 0)
    _x.XDestroyImage(img)
    return ((v >> 24) & 255, (v >> 16) & 255, (v >> 8) & 255, v & 255)

def check(cond, msg):
    print(("ok: " if cond else "FAIL: ") + msg, flush=True)
    return cond

def finish():
    print("DONE", flush=True)
    sys.exit(0)

mcrfpy.set_dev_console(False)
WIN = find_window()
'''


def intern_atoms(display, names):
    """Create atoms on the server (they outlive this connection under -noreset): SDL sets
    _MOTIF_WM_HINTS only when the atom exists, which with no window manager it does not."""
    lib = ctypes.CDLL("libX11.so.6")
    lib.XOpenDisplay.restype = ctypes.c_void_p
    lib.XOpenDisplay.argtypes = [ctypes.c_char_p]
    lib.XInternAtom.argtypes = [ctypes.c_void_p, ctypes.c_char_p, ctypes.c_int]
    lib.XCloseDisplay.argtypes = [ctypes.c_void_p]
    d = lib.XOpenDisplay(display.encode())
    if not d:
        raise RuntimeError("could not open " + display)
    for n in names:
        lib.XInternAtom(d, n.encode(), 0)
    lib.XCloseDisplay(d)


def run_child(env, body, timeout=60, extra_env=None):
    """CHILD_PRELUDE + body in a windowed engine. Returns (rc, stdout lines, stderr)."""
    tmp = tempfile.mkdtemp(prefix="mcrf_style_", dir=os.getcwd())
    try:
        path = os.path.join(tmp, "child.py")
        with open(path, "w", encoding="utf-8") as fh:
            fh.write(CHILD_PRELUDE + body)
        e = dict(env, **(extra_env or {}))
        try:
            r = subprocess.run([sys.executable, "--exec", path], env=e, stdin=subprocess.DEVNULL,
                               capture_output=True, text=True, timeout=timeout)
            rc, out, err = r.returncode, r.stdout, r.stderr
        except subprocess.TimeoutExpired as ex:
            rc = None
            out = ex.stdout.decode() if isinstance(ex.stdout, bytes) else (ex.stdout or "")
            err = ex.stderr.decode() if isinstance(ex.stderr, bytes) else (ex.stderr or "")
        return rc, out.splitlines(), err
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def collect(check, label, rc, lines, err):
    """Carry the child's ok/FAIL lines into the parent's checks; it must reach DONE."""
    for l in lines:
        if l.startswith("ok: "):
            check(True, label + ": " + l[4:])
        elif l.startswith("FAIL: "):
            check(False, label + ": " + l[6:])
    if not check(rc == 0 and "DONE" in lines, "%s: the child finished (rc=%r)" % (label, rc)):
        print("  stdout tail: %r" % (lines[-10:],))
        print("  stderr tail: %r" % (err[-2000:],))
